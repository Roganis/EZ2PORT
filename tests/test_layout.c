/* The screen layout - the `Wide` switch and the anchor rule.
 * See ../ez2/layout.h and ../WIDESCREEN.md.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The table below is DATA, not invention: it is the measured horizontal
 * extent of the enabled tracks in the shipped STYLE_*.pvi files, one row per
 * mode and player. If the rule ever stops classifying one of these the way
 * the shipped skin is actually laid out, this fails.
 */
#include "../ez2/layout.h"
#include "../platform/platform.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* One measured field. */
typedef struct {
    const char *name;
    int left, right, want;
} FieldCase;

static const FieldCase kFields[] = {
    /* Two-player modes: 1P hard left, 2P hard right. */
    { "streetmix 1P",     18, 200, EZ2_ANCHOR_LEFT   },
    { "streetmix 2P",    439, 623, EZ2_ANCHOR_RIGHT  },
    { "5keymix 1P",       40, 180, EZ2_ANCHOR_LEFT   },
    { "5keymix 2P",      460, 600, EZ2_ANCHOR_RIGHT  },
    { "5radiomix 1P",     18, 200, EZ2_ANCHOR_LEFT   },
    { "5radiomix 2P",    439, 623, EZ2_ANCHOR_RIGHT  },
    { "7streetmix 1P",    18, 242, EZ2_ANCHOR_LEFT   },
    { "7streetmix 2P",   399, 623, EZ2_ANCHOR_RIGHT  },
    { "radiomix 1P",      18, 242, EZ2_ANCHOR_LEFT   },
    { "radiomix 2P",     399, 623, EZ2_ANCHOR_RIGHT  },
    { "rubymix 1P",       22, 236, EZ2_ANCHOR_LEFT   },
    { "rubymix 2P",      403, 618, EZ2_ANCHOR_RIGHT  },
    { "scratchmix 1P",    20, 181, EZ2_ANCHOR_LEFT   },
    { "scratchmix 2P",   459, 620, EZ2_ANCHOR_RIGHT  },
    { "streetmix1st 1P",  24, 173, EZ2_ANCHOR_LEFT   },
    { "streetmix1st 2P", 469, 616, EZ2_ANCHOR_RIGHT  },
    /* Single-field modes: centred, margins within a few pixels. */
    { "clubmix",         169, 472, EZ2_ANCHOR_CENTER },
    { "10radiomix",      169, 472, EZ2_ANCHOR_CENTER },
    { "spacemix",        137, 505, EZ2_ANCHOR_CENTER },
    { "14radiomix",      137, 505, EZ2_ANCHOR_CENTER },
    { "andromedamix",    112, 528, EZ2_ANCHOR_CENTER },
    { "ez2catch",        104, 572, EZ2_ANCHOR_CENTER },
    { "ez2dancer",       104, 572, EZ2_ANCHOR_CENTER },
    { "CV2Mix",          104, 572, EZ2_ANCHOR_CENTER }
};

static const char *anchor_name(int a)
{
    return a == EZ2_ANCHOR_LEFT   ? "LEFT" :
           a == EZ2_ANCHOR_RIGHT  ? "RIGHT" :
           a == EZ2_ANCHOR_CENTER ? "CENTER" :
           a == EZ2_ANCHOR_CANVAS ? "CANVAS" : "COVER";
}

static void test_anchor_rule(void)
{
    size_t i;
    int all = 1;

    for (i = 0; i < sizeof kFields / sizeof kFields[0]; i++) {
        int got = ez2_layout_anchor_for_box(kFields[i].left, kFields[i].right);

        if (got != kFields[i].want) {
            printf("     %s: %d..%d -> %s, wanted %s\n", kFields[i].name,
                   kFields[i].left, kFields[i].right, anchor_name(got),
                   anchor_name(kFields[i].want));
            all = 0;
        }
    }
    check(all, "every shipped field classifies to the edge it is laid out on");

    check(ez2_layout_anchor_for_box(0, 0) == EZ2_ANCHOR_CENTER,
          "a degenerate box is CENTER - a mode with no skin is not shoved left");
    check(ez2_layout_anchor_for_box(0, 640) == EZ2_ANCHOR_CENTER,
          "a field spanning the whole screen is CENTER");
    check(ez2_layout_anchor_for_box(0, 320) == EZ2_ANCHOR_LEFT,
          "flush against the left edge is LEFT");
    check(ez2_layout_anchor_for_box(320, 640) == EZ2_ANCHOR_RIGHT,
          "flush against the right edge is RIGHT");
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
}

int main(void)
{
    test_anchor_rule();
    test_wide_switch();
    test_enums_agree();
    printf("%s\n", failures ? "FAILURES" : "all layout checks passed");
    return failures ? 1 : 0;
}
