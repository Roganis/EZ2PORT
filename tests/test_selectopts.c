/* The song select's option layer - which FX key steps which counter.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ScratchMix's expectations are read off inputScratchMix @0x43ad10's bytes
 * (the arms at 0x43b45c..0x43b596, the cells from 0x43b69b); the hold-repeat
 * list is every handler carrying `heldFor(8) >= 0x96 && g_37dcea4 != 7`.
 */
#include "../ez2/selectopts.h"
#include "../ez2/selectcode.h"
#include "../ez2/noteorder.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_scratch_keys(void)
{
    const ez2_mode m = EZ2_MODE_SCRATCH;

    check(ez2_select_fx_row(m, 1, 2) == EZ2_OPTROW_FADER,
          "ScratchMix page one: FX2 is the FADER (getState(7) -> g_37dcec8 "
          "at 0x43b466) - not the arrangement, as 5KeyMix's is");
    check(ez2_select_fx_row(m, 1, 3) == EZ2_OPTROW_ORDER,
          "FX3 is the arrangement (getState(8) -> g_37dcecc at 0x43b490) - "
          "there is no note skin on this page");
    check(ez2_select_fx_row(m, 1, 4) == EZ2_OPTROW_SWITCH,
          "FX4 is the SWITCH (getState(9) -> g_1b2e7d0 at 0x43b4ec)");
    check(ez2_select_fx_row(m, 2, 2) == EZ2_OPTROW_DIM &&
          ez2_select_fx_row(m, 2, 3) == EZ2_OPTROW_PANEL &&
          ez2_select_fx_row(m, 2, 4) == EZ2_OPTROW_BGA,
          "page two: 4D/5D (g_1b2ea18), reverse (g_37dcee4), BGA "
          "(g_37dced0)");
    check(ez2_select_cell_row(m, 1, 4) == EZ2_OPTROW_FADER &&
          ez2_select_cell_row(m, 1, 5) == EZ2_OPTROW_ORDER &&
          ez2_select_cell_row(m, 1, 6) == EZ2_OPTROW_SWITCH &&
          ez2_select_cell_row(m, 2, 4) == EZ2_OPTROW_DIM,
          "and the panel's cells show those rows: f_bfed4 / f_bfee8 / "
          "f_bff18 on page one, f_bff20 first on page two");
}

static void test_scratch_rings(void)
{
    const ez2_mode m = EZ2_MODE_SCRATCH;
    int v = 0, seen[4], i;

    for (i = 0; i < 4; i++) {
        v = ez2_select_opt_next(m, EZ2_OPTROW_ORDER, v);
        seen[i] = v;
    }
    check(seen[0] == EZ2_OPT_RANDOM && seen[1] == EZ2_OPT_SRANDOM &&
          seen[2] == EZ2_OPT_MIRROR && seen[3] == EZ2_OPT_NONE,
          "the arrangement is OFF, RANDOM, SRANDOM, MIRROR (3..6 -> 7 at "
          "0x43b4b0, 8.. -> 0 at 0x43b4d0)");
    check(ez2_select_opt_next(m, EZ2_OPTROW_SWITCH, 1) == 0 &&
          ez2_select_opt_next(m, EZ2_OPTROW_SWITCH, 0) == 1,
          "the switch toggles");
    check(ez2_select_opt_next(m, EZ2_OPTROW_DIM, 1) == 0,
          "4D/5D wraps at 2 (0x43b51f): 5D_on is loaded, never reached");
    check(ez2_select_opt_next(m, EZ2_OPTROW_PANEL, 1) == 0,
          "reverse wraps at 2 too (0x43b549)");
    check(ez2_select_opt_next(m, EZ2_OPTROW_FADER, 3) == 0,
          "the fader wraps at 4 (0x43b46e)");
}

/* inputEZ2Catch @0x43a150 - the cabinet showed EZ2CATCH the keys pages
 * (RANDOM / 3S RB / AUTO SP "not available") over its own panel. */
static void test_catch(void)
{
    const ez2_mode m = EZ2_MODE_CATCH;
    int v = 0, seen[4], i;

    check(ez2_select_fx_row(m, 1, 2) == EZ2_OPTROW_ORDER &&
          ez2_select_fx_row(m, 1, 3) == EZ2_OPTROW_CATCHER &&
          ez2_select_fx_row(m, 1, 4) == EZ2_OPTROW_CATCHSKIN,
          "EZ2Catch page one: arrangement, CATCHER (g_37dceb0), NOTE SKIN "
          "(g_37dceac) - no keys-mode note skin, no auto assist");
    check(ez2_select_fx_row(m, 2, 2) == EZ2_OPTROW_FADER &&
          ez2_select_fx_row(m, 2, 3) == EZ2_OPTROW_TURN &&
          ez2_select_fx_row(m, 2, 4) == EZ2_OPTROW_CATCH4D,
          "page two: fader, turntable reverse (g_37dceb4), 4D (g_1b2ef60)");
    check(ez2_select_cell_row(m, 1, 5) == EZ2_OPTROW_CATCHER &&
          ez2_select_cell_row(m, 1, 6) == EZ2_OPTROW_CATCHSKIN &&
          ez2_select_cell_row(m, 2, 5) == EZ2_OPTROW_TURN &&
          ez2_select_cell_row(m, 2, 6) == EZ2_OPTROW_CATCH4D,
          "and the cells show them: f_bfe18 / f_bfdf0, f_bfe34 / f_bfe3c");
    check(ez2_select_opt_next(m, EZ2_OPTROW_CATCHER, 6) == 0 &&
          ez2_select_opt_next(m, EZ2_OPTROW_CATCHSKIN, 9) == 0 &&
          ez2_select_opt_next(m, EZ2_OPTROW_TURN, 1) == 0 &&
          ez2_select_opt_next(m, EZ2_OPTROW_CATCH4D, 1) == 0,
          "seven catchers, ten skins, two each of turn and 4D");
    for (i = 0; i < 4; i++) {
        v = ez2_select_opt_next(m, EZ2_OPTROW_ORDER, v);
        seen[i] = v;
    }
    check(seen[0] == EZ2_OPT_RANDOM && seen[1] == EZ2_OPT_SRANDOM &&
          seen[2] == EZ2_OPT_MIRROR && seen[3] == EZ2_OPT_NONE,
          "its arrangement ring is OFF, RANDOM, SRANDOM, MIRROR (@0x43a8f3)");
}

static void test_keys_modes_unchanged(void)
{
    check(ez2_select_fx_row(EZ2_MODE_5KEY, 1, 2) == EZ2_OPTROW_ORDER &&
          ez2_select_fx_row(EZ2_MODE_5KEY, 1, 3) == EZ2_OPTROW_SKIN &&
          ez2_select_fx_row(EZ2_MODE_5KEY, 1, 4) == EZ2_OPTROW_NONE,
          "5KeyMix page one is arrangement, skin, nothing (input5KeyMix "
          "@0x43ff00's default arm)");
    check(ez2_select_fx_row(EZ2_MODE_5KEY, 2, 2) == EZ2_OPTROW_FADER &&
          ez2_select_fx_row(EZ2_MODE_5KEY, 2, 4) == EZ2_OPTROW_BGA,
          "and page two fader ... BGA");
    check(ez2_select_cell_row(EZ2_MODE_5KEY, 1, 6) == EZ2_OPTROW_NONE,
          "its page-one cell 6 is the fixed AUTO_DISABLE (f_bff54)");
}

/* The page-one auto assist, and the cell that shows it: the setCell blocks of
 * the seven handlers put g_37dcee8 in cell 6, inputRubyMix's in cell 5. */
static void test_auto(void)
{
    static const ez2_mode with[] = {
        EZ2_MODE_STREET, EZ2_MODE_7STREET, EZ2_MODE_CLUB, EZ2_MODE_SPACE,
        EZ2_MODE_5RADIO, EZ2_MODE_RADIO, EZ2_MODE_10RADIO, EZ2_MODE_14RADIO
    };
    int i, ok = 1;

    for (i = 0; i < (int)(sizeof with / sizeof with[0]); i++)
        ok = ok && ez2_select_fx_row(with[i], 1, 4) == EZ2_OPTROW_AUTO &&
             ez2_select_cell_row(with[i], 1, 6) == EZ2_OPTROW_AUTO &&
             ez2_select_cell_row(with[i], 2, 6) == EZ2_OPTROW_BGA;
    check(ok, "the street, club, space and four radio modes step the auto assist "
              "on FX4 and show it in page one's last cell");
    check(ez2_select_cell_row(EZ2_MODE_RUBY, 1, 4) == EZ2_OPTROW_ORDER &&
          ez2_select_cell_row(EZ2_MODE_RUBY, 1, 5) == EZ2_OPTROW_AUTO &&
          ez2_select_cell_row(EZ2_MODE_RUBY, 1, 6) == EZ2_OPTROW_BGA,
          "RubyMix's one page is arrangement, auto assist, BGA");
}

/* update2 @0x446540:1343-1395, the three flags as the keys they gate. */
static void test_assist_keys(void)
{
    static const struct { ez2_mode m; int v; int l, r, pedal; } k[] = {
        { EZ2_MODE_STREET,   0, 0, 0, 0 }, { EZ2_MODE_STREET,   1, 1, 1, 0 },
        { EZ2_MODE_STREET,   2, 0, 0, 1 }, { EZ2_MODE_STREET,   3, 1, 1, 1 },
        { EZ2_MODE_10RADIO,  1, 1, 1, 0 }, { EZ2_MODE_10RADIO,  2, 0, 0, 1 },
        { EZ2_MODE_SPACE,    1, 1, 0, 0 }, { EZ2_MODE_SPACE,    2, 0, 1, 0 },
        { EZ2_MODE_SPACE,    3, 1, 1, 0 }, { EZ2_MODE_14RADIO,  1, 1, 0, 0 },
        { EZ2_MODE_14RADIO,  2, 0, 1, 0 }, { EZ2_MODE_14RADIO,  3, 1, 1, 1 },
    };
    int i, key, ok = 1;

    for (i = 0; i < (int)(sizeof k / sizeof k[0]); i++) {
        for (key = 0; key < 0x1a; key++) {
            int want = key == 0x0f || key == 0x10 ? k[i].l
                     : key == 0x17 || key == 0x18 ? k[i].r
                     : key == 0x11 || key == 0x19 ? k[i].pedal : 0;

            ok = ok && ez2_auto_assist_key(k[i].m, k[i].v, key) == want;
        }
    }
    check(ok, "the auto assist plays both turntables, the pedals, or all of "
              "them - and in the 14-key modes the left, the right, or both");
}

static void test_fx3_hold(void)
{
    check(ez2_select_fx3_repeats(EZ2_MODE_5KEY, 0) &&
          ez2_select_fx3_repeats(EZ2_MODE_STREET, 3) &&
          ez2_select_fx3_repeats(EZ2_MODE_14RADIO, 11),
          "5KeyMix, StreetMix and the radio modes repeat FX3 when held");
    check(!ez2_select_fx3_repeats(EZ2_MODE_5KEY, 7),
          "but not AT SKIN 7 (`g_37dcea4 != 7`): the hold stops there");
    check(!ez2_select_fx3_repeats(EZ2_MODE_SCRATCH, 0) &&
          !ez2_select_fx3_repeats(EZ2_MODE_RUBY, 0) &&
          !ez2_select_fx3_repeats(EZ2_MODE_CATCH, 0) &&
          !ez2_select_fx3_repeats(EZ2_MODE_CV2, 0),
          "and ScratchMix, RubyMix, EZ2CATCH and CV2Mix never do - their "
          "handlers have no heldFor(8)");
}

/* U6 - CV2's tail rules run every tick (0x442672..0x4426c8). */
static void test_cv2_tick(void)
{
    int speed, note;

    speed = 1; note = 1;
    check(ez2_cv2_opts_tick(3, 1, &speed, &note) && speed == 2 && note == 1,
          "scrolling onto 11ambit lifts a speed of 1 to 2 with no press");
    speed = 5; note = 1;
    check(ez2_cv2_opts_tick(8, 0, &speed, &note) && note == 0 && speed == 5,
          "sub-mode 8 forces the note skin to 0");
    speed = 5; note = 0;
    check(ez2_cv2_opts_tick(7, 0, &speed, &note) && speed == 0,
          "StreetMix1st drops a speed off its four stops to 0");
    speed = 6; note = 1;
    check(!ez2_cv2_opts_tick(7, 0, &speed, &note) && speed == 6 && note == 1,
          "and keeps 6 - nothing changes, nothing to redraw");
    speed = 1; note = 0;
    check(ez2_cv2_opts_tick(7, 1, &speed, &note) && speed == 2,
          "in order: 11ambit's floor first, then the kind-7 stops (2 is one)");
}

/* The hidden code, as m446440 and m4462e0 take it. */
static void test_code(void)
{
    ez2_select_code c;
    int i, hits = 0;

    memset(&c, 0, sizeof c);
    ez2_select_code_tick(&c, 0);
    for (i = 0; i < 3; i++)
        hits += ez2_select_code_key(&c, 6);
    check(hits == 0, "FX1 three times without the pedal is nothing");
    ez2_select_code_tick(&c, 1);
    check(!ez2_select_code_key(&c, 6), "nor on the pedal's own tick");
    ez2_select_code_tick(&c, 1);
    check(!ez2_select_code_key(&c, 6) && !ez2_select_code_key(&c, 6) &&
          ez2_select_code_key(&c, 6), "the pedal held and FX1 x3 is the code");
    check(!ez2_select_code_key(&c, 6) && !ez2_select_code_key(&c, 6) &&
          ez2_select_code_key(&c, 6), "three more, the pedal still held, are it again");
    check(!ez2_select_code_key(&c, 6) && !ez2_select_code_key(&c, 6) &&
          !ez2_select_code_key(&c, 10) && !ez2_select_code_key(&c, 6) &&
          !ez2_select_code_key(&c, 6), "a white key between them breaks it");
    ez2_select_code_tick(&c, 0);
    ez2_select_code_tick(&c, 1);
    ez2_select_code_tick(&c, 1);
    check(!ez2_select_code_key(&c, 6), "and so does letting the pedal go");
}

int main(void)
{
    test_code();
    test_scratch_keys();
    test_scratch_rings();
    test_catch();
    test_keys_modes_unchanged();
    test_auto();
    test_assist_keys();
    test_fx3_hold();
    test_cv2_tick();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
