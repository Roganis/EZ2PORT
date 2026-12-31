/* The song select's tabs. See selecttabs.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "selecttabs.h"

#include <string.h>

#define FIRST_LEVEL 19                  /* LV1; then the letters, to the 47th */

const char *ez2_tab_word(int cat)
{
    static const char *const k[EZ2_SONGDB_CATEGORIES] = {
        "HOT", "NEW", "ALL", "1st", "S/E", "2nd", "3rd", "4th", "PLT", "6th",
        "7th", "1.5-2.0", "CV", "3s-BE", "AEIC", "EC", "EV", "NT", "TT", "LV1",
        "LV2", "LV3", "LV4", "LV5", "LV6", "LV7", "LV8", "LV9", "LV10", "LV11",
        "LV12", "LV13", "LV14", "LV15", "LV16", "LV17", "LV18+", "ABC", "DEF", "GHI",
        "JKL", "MNO", "PQR", "STU", "VWX", "YZ+", "OTH"
    };

    return cat >= 0 && cat < EZ2_SONGDB_CATEGORIES ? k[cat] : "";
}

/* The game's 100 from one to the next, and what the two are wider than its
 * words: 0.45 of a unit is one of the picture's pixels. */
static float gap(const ez2_tabs *t, int a, int b)
{
    return 100.0f + (float)(t->room[a] + t->room[b] - 2 * EZ2_TAB_ROOM) / 2.0f / 0.45f;
}

static void add(ez2_tabs *t, int cat)
{
    t->at[t->n] = t->n ? t->at[t->n - 1] + gap(t, t->cat[t->n - 1], cat) : 0.0f;
    t->cat[t->n++] = cat;
}

int ez2_tab_room(float width)
{
    const int w = (int)(width + 0.999f);

    return w < EZ2_TAB_ROOM ? EZ2_TAB_ROOM : w > EZ2_TAB_ROOM_MOST ? EZ2_TAB_ROOM_MOST : w;
}

int ez2_tab_picture(int room, int *mid)
{
    if (room <= 116) {                  /* the game's own */
        *mid = 62;
        return 128;
    }
    *mid = (room + 12) / 2;
    return *mid * 2;
}

void ez2_tabs_build(ez2_tabs *t, int is_short, int players, const int shown[EZ2_TAB_CATS])
{
    int g;

    memset(t, 0, sizeof *t);
    for (g = 0; g < EZ2_TAB_CATS; g++) {
        const int least = g >= EZ2_TAB_PLAYER ? EZ2_TAB_ROOM_PLAYER : EZ2_TAB_ROOM;

        t->room[g] = shown[g] > least ? shown[g] : least;
    }
    for (g = 0; g < players && g < 2; g++)
        add(t, EZ2_TAB_PLAYER + g);
    for (g = 0; g < EZ2_SONGDB_GROUPS; g++)
        if (g >= EZ2_SONGDB_CATEGORIES ? shown[g] : !is_short || (g < FIRST_LEVEL && shown[g]))
            add(t, g);
    if (t->n)
        t->ring = t->at[t->n - 1] + gap(t, t->cat[t->n - 1], t->cat[0]);
}

int ez2_tabs_find(const ez2_tabs *t, int cat)
{
    int i;

    for (i = 0; i < t->n; i++)
        if (t->cat[i] == cat)
            return i;
    return -1;
}

float ez2_tabs_at(const ez2_tabs *t, int cat)
{
    int i = ez2_tabs_find(t, cat);

    float at;

    if (i < 0)
        return 0.0f;
    /* its middle comes to the screen's column 72: a long word would begin
     * left of the screen, and stands further right */
    at = t->at[i];
    if (t->room[cat] > 2 * 62)
        at -= (float)(t->room[cat] - 2 * 62) / 2.0f / 0.45f;
    return at < 0.0f ? at + t->ring : at;
}

/* The banks RubyMix and 5KeyMix lack, which the pager m4445c0 @0x4445c0 hops over. */
static int passed_over(ez2_mode m, int cat)
{
    return (m == EZ2_MODE_RUBY && cat >= 0x1f && cat <= 0x24) || (m == EZ2_MODE_5KEY && cat == 0x24);
}

int ez2_tabs_step(const ez2_tabs *t, ez2_mode m, int cat, int dir)
{
    int i = ez2_tabs_find(t, cat), k;

    if (!t->n)
        return cat;
    if (i < 0)
        return t->cat[0];
    for (k = 0; k < t->n; k++) {
        i = (i + (dir > 0 ? 1 : t->n - 1)) % t->n;
        if (!passed_over(m, t->cat[i]))
            break;
    }
    return t->cat[i];
}
