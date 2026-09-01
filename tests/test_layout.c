/* The screen layout - the `Wide` switch and the anchor rule.
 * See ../ez2/layout.h and ../WIDESCREEN.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The anchor rule is validated two ways: a few synthetic boxes here, and -
 * when EZ2_ROOT names the game tree - the real shipped skins, measured at
 * run time. No numbers read out of the STYLE_*.pvi files are embedded in
 * the repo (extracted asset data stays out, per the project rule); the data
 * stays in the game's own files and is read back each run, which also means
 * the check measures what actually ships rather than what was once copied.
 */
#include "../ez2/layout.h"
#include "../ez2/pvi.h"
#include "../platform/platform.h"
#include "../ez2/portcfg.h"

#include <stdio.h>
#include <stdlib.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static const char *anchor_name(int a)
{
    return a == EZ2_ANCHOR_LEFT   ? "LEFT" :
           a == EZ2_ANCHOR_RIGHT  ? "RIGHT" :
           a == EZ2_ANCHOR_CENTER ? "CENTER" :
           a == EZ2_ANCHOR_CANVAS ? "CANVAS" : "COVER";
}

static void test_anchor_rule(void)
{
    check(ez2_layout_anchor_for_box(0, 0) == EZ2_ANCHOR_CENTER,
          "a degenerate box is CENTER - a mode with no skin is not shoved left");
    check(ez2_layout_anchor_for_box(0, 640) == EZ2_ANCHOR_CENTER,
          "a field spanning the whole screen is CENTER");
    check(ez2_layout_anchor_for_box(0, 320) == EZ2_ANCHOR_LEFT,
          "flush against the left edge is LEFT");
    check(ez2_layout_anchor_for_box(320, 640) == EZ2_ANCHOR_RIGHT,
          "flush against the right edge is RIGHT");
}


/* THE REAL SKINS, when the game is available. Each mode's default style is
 * loaded through the .pvi reader, the horizontal extent of its enabled
 * tracks measured, and the box handed to the rule: a two-player mode must
 * come back 1P LEFT / 2P RIGHT, a single-field mode CENTER. This is the
 * check the doc's retired extents table used to make from copied numbers -
 * now it measures the shipped files themselves. */
typedef struct {
    const char *mode;
    int players;               /* 2 = 1P LEFT + 2P RIGHT, 1 = CENTER */
} SkinCase;

static const SkinCase kSkins[] = {
    { "StreetMix",  2 }, { "5KeyMix",   2 }, { "5RadioMix",  2 },
    { "7StreetMix", 2 }, { "RadioMix",  2 }, { "RubyMix",    2 },
    { "ScratchMix", 2 },
    { "ClubMix",    1 }, { "10RadioMix", 1 }, { "SpaceMix",  1 },
    { "14RadioMix", 1 }
};

static int track_extent(const ez2_pvi *p, int *left, int *right)
{
    int t, found = 0;

    *left = 0;
    *right = 0;
    for (t = 0; t < EZ2_PVI_TRACKS; t++) {
        if (!p->tracks[t].present || !p->tracks[t].enable)
            continue;
        if (!found || p->tracks[t].x < *left)
            *left = p->tracks[t].x;
        if (!found || p->tracks[t].x + p->tracks[t].w > *right)
            *right = p->tracks[t].x + p->tracks[t].w;
        found = 1;
    }
    return found;
}

static void test_shipped_skins(void)
{
    const char *root = getenv("EZ2_ROOT");
    size_t i;
    int found = 0, all = 1;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped skins are not measured\n");
        return;
    }
    for (i = 0; i < sizeof kSkins / sizeof kSkins[0]; i++) {
        int player;

        for (player = 0; player < kSkins[i].players; player++) {
            ez2_pvi p;
            int left, right, got;
            int want = kSkins[i].players == 1 ? EZ2_ANCHOR_CENTER
                     : player == 0           ? EZ2_ANCHOR_LEFT
                                             : EZ2_ANCHOR_RIGHT;

            if (!ez2_pvi_load(root, kSkins[i].mode, 1, player, &p, 0, 0)) {
                printf("skip: %s has no STYLE_%s1_%d.pvi\n",
                       kSkins[i].mode, kSkins[i].mode, player);
                continue;
            }
            if (!track_extent(&p, &left, &right)) {
                printf("     %s P%d: no enabled tracks\n",
                       kSkins[i].mode, player + 1);
                all = 0;
                continue;
            }
            found++;
            got = ez2_layout_anchor_for_box(left, right);
            if (got != want) {
                printf("     %s P%d: %d..%d -> %s, wanted %s\n",
                       kSkins[i].mode, player + 1, left, right,
                       anchor_name(got), anchor_name(want));
                all = 0;
            }
        }
    }
    check(all, "every shipped field classifies to the edge it is laid out on");
    check(found > 0, "at least one shipped skin was measured");
}

static void test_wide_switch(void)
{
    ez2_layout l;

    ez2_layout_from_wide(0, EZ2_BGA_COVER, &l);
    check(l.canvas_w == 640 && l.canvas_h == 480 && l.gutter == 0,
          "Wide = 0 is 640x480 with no gutter - the fallback");
    check(l.window_w == 640 && l.window_h == 480,
          "...in a 640x480 window");

    ez2_layout_from_wide(1, EZ2_BGA_COVER, &l);
    check(l.canvas_w == 854 && l.canvas_h == 480,
          "Wide = 1 is the original's own 854x480");
    check(l.gutter == 214, "...so the gutter is 214px, 107 a side");

    /* The original's Wide = 2 is 1440x1080, which is 4:3 - a bigger picture,
     * not a wider one. KEngineApp::create @0x401450. */
    ez2_layout_from_wide(2, EZ2_BGA_COVER, &l);
    check(l.canvas_w == 640 && l.gutter == 0,
          "Wide = 2 keeps the 4:3 canvas - 1440x1080 IS 4:3");
    check(l.window_w == 1440 && l.window_h == 1080,
          "...and only the window grows");

    ez2_layout_from_wide(99, EZ2_BGA_COVER, &l);
    check(l.canvas_w == 640 && l.gutter == 0,
          "an unknown Wide falls back to 4:3");

    ez2_layout_from_wide(1, 12345, &l);
    check(l.bga_mode == EZ2_BGA_COVER, "an unknown bga mode falls back to cover");
    ez2_layout_from_wide(1, EZ2_BGA_BACKDROP, &l);
    check(l.bga_mode == EZ2_BGA_BACKDROP, "backdrop survives");
}

/* ez2core cannot include the platform header (it must link without a
 * renderer), so the two anchor enumerations are declared twice. This is what
 * stops them drifting apart - it is the only place both are in scope. */
static void test_enums_agree(void)
{
    check((int)EZ2_ANCHOR_LEFT   == (int)EZ_ANCHOR_LEFT   &&
          (int)EZ2_ANCHOR_CENTER == (int)EZ_ANCHOR_CENTER &&
          (int)EZ2_ANCHOR_RIGHT  == (int)EZ_ANCHOR_RIGHT  &&
          (int)EZ2_ANCHOR_CANVAS == (int)EZ_ANCHOR_CANVAS &&
          (int)EZ2_ANCHOR_COVER  == (int)EZ_ANCHOR_COVER,
          "ez2/layout.h's anchors match the platform's one for one");

    /* THE AUDIO BACKENDS ARE THE SAME KIND OF PAIR and the same kind of
     * hazard, so they are pinned in the same place. `settings.ini` stores the
     * ez2core value and the seam is handed it unchanged - a disagreement
     * would silently put the game on a different backend from the one the
     * operator chose, and nothing about the sound would say so. */
    check((int)EZ2_AUDIO_SHARED    == (int)EZ_AUDIO_SHARED    &&
          (int)EZ2_AUDIO_EXCLUSIVE == (int)EZ_AUDIO_EXCLUSIVE &&
          (int)EZ2_AUDIO_ASIO      == (int)EZ_AUDIO_ASIO,
          "ez2/portcfg.h's audio backends match the platform's one for one");
}

int main(void)
{
    test_anchor_rule();
    test_shipped_skins();
    test_wide_switch();
    test_enums_agree();
    printf("%s\n", failures ? "FAILURES" : "all layout checks passed");
    return failures ? 1 : 0;
}
