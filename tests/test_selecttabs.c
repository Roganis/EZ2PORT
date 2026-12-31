/* The song select's tabs (ez2/selecttabs.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/selecttabs.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    failures += !cond;
}

/* The pager as it was written off the original's, before the tabs were a list. */
static int old_step(ez2_mode pm, int v, int dir, int ncat)
{
    if (dir > 0) {
        if (v >= ncat - 1)
            return 0;
        if ((pm == EZ2_MODE_RUBY && v >= 0x1e && v <= 0x24) || (pm == EZ2_MODE_5KEY && v >= 0x23 && v <= 0x24))
            return 0x25;
        return v + 1;
    }
    if (v <= 0)
        return ncat - 1;
    if (pm == EZ2_MODE_RUBY && v <= 0x25 && v >= 0x1f)
        return 0x1e;
    if (pm == EZ2_MODE_5KEY && v <= 0x25 && v >= 0x24)
        return 0x23;
    return v - 1;
}

int main(void)
{
    static const ez2_mode modes[] = { EZ2_MODE_RUBY, EZ2_MODE_5KEY, EZ2_MODE_STREET };
    int shown[EZ2_TAB_CATS] = { 0 }, i, k, same = 1, turns = 0, at;
    ez2_tabs t;

    shown[EZ2_SONGDB_CATEGORIES] = shown[EZ2_SONGDB_CATEGORIES + 1] = 1;
    ez2_tabs_build(&t, 0, 0, shown);
    check(t.n == 49 && t.ring == 4900.0f && t.cat[0] == 0 && t.at[48] == 4800.0f,
          "FULL is the game's 47 and the two banks, a hundred apart, and no player's");
    for (k = 0; k < 3; k++)
        for (i = 0; i < t.n; i++)
            same &= (modes[k] == EZ2_MODE_RUBY && i >= 0x1f && i <= 0x24) || (modes[k] == EZ2_MODE_5KEY && i == 0x24) ||
                    (ez2_tabs_step(&t, modes[k], i, 1) == old_step(modes[k], i, 1, t.n) &&
                     ez2_tabs_step(&t, modes[k], i, -1) == old_step(modes[k], i, -1, t.n));
    check(same, "its pager is the original's, the banks RubyMix and 5KeyMix lack hopped over");
    /* a long name moves its neighbours away */
    {
        const int was = shown[EZ2_SONGDB_CATEGORIES];

        check(ez2_tab_room(0.0f) == 35 && ez2_tab_room(57.3f) == 58 && ez2_tab_room(999.0f) == EZ2_TAB_ROOM_MOST,
              "a word has the room it wants, the game's at the least");
        check(ez2_tab_picture(58, &i) == 128 && i == 62 && ez2_tab_picture(157, &i) >= 157 + 8 && i >= 157 / 2 + 4,
              "and a picture that holds it");
        shown[EZ2_SONGDB_CATEGORIES] = 80;
        ez2_tabs_build(&t, 0, 0, shown);
        check(t.at[EZ2_SONGDB_CATEGORIES] == 4750.0f && t.at[EZ2_SONGDB_CATEGORIES + 1] == 4900.0f, "and its neighbours give way");
        shown[EZ2_SONGDB_CATEGORIES] = 214;
        ez2_tabs_build(&t, 0, 0, shown);
        check(ez2_tabs_at(&t, EZ2_SONGDB_CATEGORIES) == t.at[EZ2_SONGDB_CATEGORIES] - 100.0f, "a very long one stands further right");
        shown[EZ2_SONGDB_CATEGORIES] = was;
    }
    ez2_tabs_build(&t, 0, 1, shown);
    check(t.n == 50 && t.cat[0] == EZ2_TAB_PLAYER && t.cat[1] == 0 && t.at[1] == 130.0f && t.ring == 130.0f + 4800.0f + 130.0f,
          "...and one before them, with what a player searched for");
    shown[EZ2_SONGDB_CATEGORIES] = 0;
    ez2_tabs_build(&t, 0, 0, shown);
    check(t.n == 48 && ez2_tabs_find(&t, EZ2_SONGDB_CATEGORIES) < 0 && ez2_tabs_at(&t, EZ2_SONGDB_CATEGORIES + 1) == 4700.0f,
          "a bank with nothing in it has no tab, and leaves no hole");

    for (i = 0; i < EZ2_SONGDB_CATEGORIES; i++)
        shown[i] = i != 5;
    ez2_tabs_build(&t, 1, 2, shown);
    check(t.n == 2 + 18 + 1 && t.cat[0] == EZ2_TAB_PLAYER && t.cat[1] == EZ2_TAB_PLAYER + 1 && t.cat[2] == EZ2_SONGDB_CAT_HOT,
          "SHORT begins with the players', then HOT");
    check(ez2_tabs_find(&t, 5) < 0 && ez2_tabs_find(&t, 18) >= 0 && ez2_tabs_find(&t, 19) < 0 && ez2_tabs_find(&t, 46) < 0,
          "...without the empty ones, the levels and the letters");
    check(t.at[1] == 160.0f && t.at[2] == 290.0f && t.at[3] == 390.0f && t.ring == t.at[t.n - 1] + 130.0f,
          "...a name with more room round it");
    for (at = EZ2_TAB_PLAYER, i = 0; i < t.n; i++) {
        at = ez2_tabs_step(&t, EZ2_MODE_RUBY, at, 1);
        turns += at == EZ2_TAB_PLAYER;
    }
    check(turns == 1 && at == EZ2_TAB_PLAYER && ez2_tabs_step(&t, EZ2_MODE_RUBY, at, -1) == EZ2_SONGDB_CATEGORIES + 1,
          "...and goes round");
    ez2_tabs_build(&t, 1, 1, shown);
    check(t.cat[0] == EZ2_TAB_PLAYER && t.cat[1] == EZ2_SONGDB_CAT_HOT && ez2_tabs_step(&t, EZ2_MODE_STREET, EZ2_TAB_PLAYER + 1, 1) == EZ2_TAB_PLAYER,
          "one player has one, and a tab that is gone steps to the first");
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures != 0;
}
