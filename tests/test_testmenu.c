/* The operator test menu's page model. See ../ez2/testmenu.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/testmenu.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_rows(void)
{
    ez2_menu m;
    static const char *const onoff[] = { "OFF", "ON" };

    ez2_menu_init(&m, "TEST MODE");
    check(strcmp(m.title, "TEST MODE") == 0 && m.row_count == 0 &&
          m.index == 0, "a fresh page has a title, no rows and row 0 selected");

    ez2_menu_entry(&m, 0, "LANGUAGE", onoff, 2);
    ez2_menu_entry(&m, 1, "INPUT TEST", 0, 0);
    check(m.row_count == 2, "opening a row bumps the count (setLabel's rule)");
    check(m.rows[0].enabled && m.rows[1].enabled,
          "EVERY row opens enabled, one with no choices too - setLabel "
          "@0x474500 sets `enabled = 1` on the open (S4: this test used to "
          "assert the opposite)");
    check(strcmp(ez2_menu_value(&m, 0), "OFF") == 0,
          "and the value starts on the first choice");

    /* The count follows the HIGHEST index written, not the number of calls -
       the class indexes m_rows directly. */
    ez2_menu_entry(&m, 7, "EXIT", 0, 0);
    check(m.row_count == 8, "a row written out of order still sets the count");

    /* And a choice never touches `enabled` (setChoice @0x474570): a page
       that disabled a read-out and then re-sets its value keeps it off. */
    ez2_menu_set_enabled(&m, 0, 0);
    ez2_menu_choice(&m, 0, 0, "12");
    check(!m.rows[0].enabled && strcmp(ez2_menu_value(&m, 0), "12") == 0,
          "re-setting a disabled row's value leaves it disabled (the port's "
          "bookkeeping read-outs came back on every frame)");
    /* A relabel of an open row changes only the label. */
    ez2_menu_label(&m, 0, "LANG");
    check(!m.rows[0].enabled && m.rows[0].choice_count == 2,
          "and relabelling an open row keeps its state - only an index past "
          "the count opens a row");
}

/* nextRow @0x4744c0: the next ENABLED row, wrapping at the row count. */
static void test_next_row(void)
{
    ez2_menu m;
    static const char *const one[] = { "A", "B", "C" };

    ez2_menu_init(&m, "P");
    ez2_menu_entry(&m, 0, "zero", one, 3);
    ez2_menu_entry(&m, 1, "caption", 0, 0);
    ez2_menu_entry(&m, 2, "two", one, 3);

    check(m.index == 0, "starts at row 0");
    ez2_menu_next_row(&m);
    check(m.index == 1, "a row with no choices is a STOP, as on the cabinet");
    ez2_menu_set_enabled(&m, 1, 0);
    m.index = 0;
    ez2_menu_next_row(&m);
    check(m.index == 2, "and STEPS OVER a row the page disabled");
    ez2_menu_next_row(&m);
    check(m.index == 0, "wrapping at the row count, not at 32");

    /* A page with nothing selectable must not hang - the original's
       do-while has no other exit. */
    ez2_menu_init(&m, "captions only");
    ez2_menu_entry(&m, 0, "a", 0, 0);
    ez2_menu_entry(&m, 1, "b", 0, 0);
    ez2_menu_set_enabled(&m, 0, 0);
    ez2_menu_set_enabled(&m, 1, 0);
    ez2_menu_next_row(&m);
    check(1, "a page with no selectable row returns instead of spinning");
}

/* prevChoice @0x474490: DOWN one, wrapping to the LAST choice. One
   direction, all the way round - there is no "up" in the original. */
static void test_prev_choice(void)
{
    ez2_menu m;
    static const char *const three[] = { "LOW", "MID", "HIGH" };

    ez2_menu_init(&m, "P");
    ez2_menu_entry(&m, 0, "level", three, 3);

    check(strcmp(ez2_menu_value(&m, 0), "LOW") == 0, "starts on the first");
    ez2_menu_prev_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "HIGH") == 0,
          "one step DOWN from the first wraps to the LAST");
    ez2_menu_prev_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "MID") == 0, "then down again");
    ez2_menu_prev_choice(&m);
    ez2_menu_prev_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "HIGH") == 0,
          "and round again - the ring is the choice count");

    /* A caption row has no value to step. */
    ez2_menu_entry(&m, 1, "caption", 0, 0);
    m.index = 1;
    ez2_menu_prev_choice(&m);
    check(strcmp(ez2_menu_value(&m, 1), "") == 0,
          "a caption row has no value and stepping it does nothing");
}

static void test_layout_constants(void)
{
    /* The class's own numbers, so a page drawn from them lines up with the
       cabinet's. */
    check(EZ2_MENU_PITCH == 0x20, "the row pitch is the class's 0x20");
    check(EZ2_MENU_CHOICE_X == 0x118, "and the value column its 0x118");
    check(EZ2_MENU_ROWS == 32, "thirty-two rows, as m_rows[32]");
}

/* update2 @0x474660's other two arms: 1P START walks the cursor UP to the
   previous enabled row (wrapping to the last), and TEST / EFFECT 1 step a
   value UP, wrapping to the first. The director's own hint @0x49f990 says
   so: "1P Start Button to Up, 2P Start Button to Down, Effect 1 Button to
   Enter". */
static void test_up_arms(void)
{
    ez2_menu m;
    static const char *const one[] = { "A", "B", "C" };

    ez2_menu_init(&m, "P");
    ez2_menu_entry(&m, 0, "zero", one, 3);
    ez2_menu_entry(&m, 1, "caption", 0, 0);
    ez2_menu_entry(&m, 2, "two", one, 3);
    ez2_menu_set_enabled(&m, 1, 0);

    ez2_menu_prev_row(&m);
    check(m.index == 2, "UP from row 0 wraps to the last enabled row");
    ez2_menu_prev_row(&m);
    check(m.index == 0, "and steps over the disabled row on the way back up");

    ez2_menu_next_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "B") == 0, "TEST / FX1 step a value UP");
    ez2_menu_next_choice(&m);
    ez2_menu_next_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "A") == 0,
          "and wrap to the first past the last choice");
    ez2_menu_prev_choice(&m);
    check(strcmp(ez2_menu_value(&m, 0), "C") == 0,
          "FX4 is the other way round the same ring");
}

int main(void)
{
    test_rows();
    test_next_row();
    test_prev_choice();
    test_up_arms();
    test_layout_constants();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
