/* The select wheel's input rules and chase - pinned against the listings.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Sources: inputRubyMix @0x43b8d0 (100%) for the input side, update2
 * @0x446540 (call-exact) for the chase. Every threshold asserted here is a
 * number in one of those listings.
 */
#include "../ez2/selectwheel.h"

#include <math.h>
#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* Frames of chase from `from` toward cursor `to` on an n-ring, capped. */
static int chase_frames(int n, float from, int to, int cap)
{
    ez2_select_wheel w;
    int f;

    ez2_select_wheel_init(&w, n, to);
    w.scroll = from;
    for (f = 0; f < cap; f++) {
        if (w.scroll == (float)(to * 100))
            return f;
        ez2_select_wheel_chase(&w);
    }
    return -1;
}

static void test_chase_bands(void)
{
    ez2_select_wheel w;

    /* d = 170: band 20 -> 150, band 20 -> 130, 110, band 20 -> 90 (under
     * 100 the band is 10)... transcribe by stepping and watching the speeds
     * change at the game's boundaries. */
    ez2_select_wheel_init(&w, 40, 0);
    w.scroll = 170.0f;
    ez2_select_wheel_chase(&w);
    check(fabsf(w.scroll - 150.0f) < 0.01f, "at |d|=170 the speed is 20");
    w.scroll = 250.0f;
    ez2_select_wheel_chase(&w);
    check(fabsf(w.scroll - 220.0f) < 0.01f, "at |d|=250 the speed is 30");
    w.scroll = 90.0f;
    ez2_select_wheel_chase(&w);
    check(fabsf(w.scroll - 80.0f) < 0.01f, "at |d|=90 the speed is 10");
    w.scroll = 40.0f;
    ez2_select_wheel_chase(&w);
    check(fabsf(w.scroll - 35.0f) < 0.01f, "at |d|=40 the speed is 5");
    w.scroll = 8.0f;
    ez2_select_wheel_chase(&w);
    check(w.scroll == 0.0f, "under 10 it snaps to the target");

    check(chase_frames(40, 170.0f, 0, 60) > 0, "the chase terminates");
}

static void test_chase_takes_the_ring_short_way(void)
{
    ez2_select_wheel w;

    /* Cursor 0, scroll near the top of a 40-ring: d = -3900, but through
     * the wrap it is +100 - the chase must move UP through the wrap, not
     * back down the whole list. */
    ez2_select_wheel_init(&w, 40, 0);
    w.scroll = 3900.0f;
    ez2_select_wheel_chase(&w);
    check(w.scroll > 3900.0f || w.scroll == 0.0f,
          "a wrap target is approached the short way round");

    /* And the zero-target snap: from count*100 - 10 the scroll lands ON 0
     * rather than oscillating across the seam. */
    w.scroll = 3995.0f;
    ez2_select_wheel_chase(&w);
    check(w.scroll == 0.0f,
          "the last ten before the seam snap to a zero target");
}

static void test_step_thresholds(void)
{
    ez2_select_wheel w;
    int i, moved;

    /* Edges step immediately, in both directions. */
    ez2_select_wheel_init(&w, 20, 5);
    moved = ez2_select_wheel_step(&w, 0, 1, 0, 1, 0);
    check(moved == 1 && w.cursor == 6 && w.prev == 5,
          "a down edge steps at once and remembers the previous cursor");
    moved = ez2_select_wheel_step(&w, 1, 0, 1, 0, 0);
    check(moved == -1 && w.cursor == 5, "an up edge steps back");

    /* The turntable accumulator: a long list fires past 0xa, a short one
     * needs 0x14. */
    ez2_select_wheel_init(&w, 20, 0);
    moved = ez2_select_wheel_step(&w, 0, 0, 0, 0, 0xa);
    check(moved == 0, "a long list's accumulator at exactly 0xa is short of the threshold");
    moved = ez2_select_wheel_step(&w, 0, 0, 0, 0, 1);
    check(moved == 1 && w.accum == 0,
          "0xb fires, and the step consumes the accumulator");

    ez2_select_wheel_init(&w, 7, 0);
    moved = ez2_select_wheel_step(&w, 0, 0, 0, 0, 0x14);
    check(moved == 0, "a short list needs more than 0x14");
    moved = ez2_select_wheel_step(&w, 0, 0, 0, 0, 1);
    check(moved == 1, "0x15 fires on the short list");

    /* Hold-repeat: nothing until the 150-tick arm plus the counter's climb
     * past its threshold - the FIRST repeat lands on held frame 153 for a
     * long list (rep reaches 4 > 3 there) - then a step every 4th frame. */
    ez2_select_wheel_init(&w, 20, 0);
    for (i = 0, moved = 0; i < EZ2_WHEEL_HOLD_ARM + 2; i++)
        moved += ez2_select_wheel_step(&w, 0, 0, 0, 1, 0);
    check(moved == 0 && w.cursor == 0,
          "a held key does nothing for the first 152 frames");
    for (i = 0; i < 40; i++)
        moved += ez2_select_wheel_step(&w, 0, 0, 0, 1, 0);
    check(moved == 10 && w.cursor == 10,
          "then repeats every 4th frame on a long list (counter > 3, reset "
          "on step)");

    /* Short list: > 0xa -> every 11th frame. */
    ez2_select_wheel_init(&w, 7, 0);
    for (i = 0; i < EZ2_WHEEL_HOLD_ARM; i++)
        (void)ez2_select_wheel_step(&w, 0, 0, 0, 1, 0);
    for (i = 0, moved = 0; i < 44; i++)
        moved += ez2_select_wheel_step(&w, 0, 0, 0, 1, 0);
    check(moved == 4, "and every 11th on a short one (counter > 0xa)");

    /* The cursor wraps both ways. */
    ez2_select_wheel_init(&w, 5, 0);
    (void)ez2_select_wheel_step(&w, 1, 0, 1, 0, 0);
    check(w.cursor == 4, "stepping up from 0 wraps to count-1");
    (void)ez2_select_wheel_step(&w, 0, 1, 0, 1, 0);
    check(w.cursor == 0, "and back");
}

static void test_idle_and_preview(void)
{
    ez2_select_wheel w;
    int i;

    ez2_select_wheel_init(&w, 20, 0);
    check(!ez2_select_wheel_wants_preview(&w),
          "on entry the dwell is SEEDED at 0x1e (songselectctor.cpp:314) - "
          "not yet past the gate");
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    check(ez2_select_wheel_wants_preview(&w),
          "so the first tick's `++ > 0x1e` passes: the remembered song's "
          "preview starts on the screen's first frame");

    (void)ez2_select_wheel_step(&w, 0, 1, 0, 0, 0);
    check(!ez2_select_wheel_wants_preview(&w),
          "a step resets the dwell - the preview waits again");
    for (i = 0; i < EZ2_WHEEL_IDLE_PREVIEW - 1; i++)
        (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    check(!ez2_select_wheel_wants_preview(&w),
          "the HANDLER's own increment alone takes thirty ticks after a move");
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    check(ez2_select_wheel_wants_preview(&w), "then the preview");
    (void)i;
}

/* THE SCREEN'S TICK, not the handler's: update2 @0x446540 runs the handler
 * and then m4458d0 @0x4458d0 in state 4, and both bump f_20e894 - m4458d0
 * only while the option panel is shut (`if (f_20c6bc != 0) return`). The
 * preview check is `> 0x1e` after either. */
static void test_preview_dwell_on_the_screen(void)
{
    ez2_select_wheel w;
    int i, n;

    /* Panel shut: two a tick, so the move tick is 2 and tick k is 2k. */
    ez2_select_wheel_init(&w, 20, 0);
    (void)ez2_select_wheel_step(&w, 0, 1, 0, 0, 0);       /* the move */
    ez2_select_wheel_dwell(&w);
    for (n = 1; !ez2_select_wheel_wants_preview(&w) && n < 100; n++) {
        (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
        ez2_select_wheel_dwell(&w);
    }
    check(n == 16,
          "with the panel shut the preview comes on the 16th tick after a "
          "move (2 a tick past 0x1e) - not the 31st the port waited");

    /* Panel open: m4458d0 returns, the handler's increment still runs. */
    ez2_select_wheel_init(&w, 20, 0);
    (void)ez2_select_wheel_step(&w, 0, 1, 0, 0, 0);
    for (n = 1; !ez2_select_wheel_wants_preview(&w) && n < 100; n++)
        ez2_select_wheel_gated(&w, 0, 0);
    check(n == 31, "with the option panel open it is one a tick: the 31st");

    /* The difficulty page keeps dwelling (m444ae0's own increment): a pick
     * two ticks after a move still gets its preview. */
    ez2_select_wheel_init(&w, 20, 0);
    (void)ez2_select_wheel_step(&w, 0, 1, 0, 0, 0);
    ez2_select_wheel_dwell(&w);
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    ez2_select_wheel_dwell(&w);                           /* 4: B1 now */
    for (n = 0; !ez2_select_wheel_wants_preview(&w) && n < 100; n++)
        ez2_select_wheel_dwell(&w);
    check(n == 27,
          "on the difficulty page the dwell runs on at one a tick, so the "
          "preview still starts (27 ticks later) - the port froze it there");

    /* A category page change zeroes it (m4445c0) where entry seeds 0x1e. */
    ez2_select_wheel_init(&w, 20, 0);
    ez2_select_wheel_page(&w);
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    ez2_select_wheel_dwell(&w);
    check(!ez2_select_wheel_wants_preview(&w),
          "a page change waits a full dwell for its preview, where entering "
          "the screen starts it on the first tick");
    for (i = 0; i < 14; i++) {
        (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
        ez2_select_wheel_dwell(&w);
    }
    check(!ez2_select_wheel_wants_preview(&w), "15 ticks: 30, not yet");
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    ez2_select_wheel_dwell(&w);
    check(ez2_select_wheel_wants_preview(&w), "the 16th: the new page's preview");
}

/* THE OPTION PANEL GATES THE WHEEL (U3): every keys handler wraps its step
 * blocks and its hold-repeat counters in `if (f_20c6bc == 0)`. Holding the
 * scratch through the panel must not bank repeats that fire when it shuts. */
static void test_panel_gates_the_wheel(void)
{
    ez2_select_wheel w;
    int i, moved;

    ez2_select_wheel_init(&w, 20, 5);
    for (i = 0; i < 200; i++)
        ez2_select_wheel_gated(&w, 0, 1);
    check(w.cursor == 5 && w.rep_down == 0,
          "200 ticks held with the panel open: no step and no repeat banked");
    check(w.hold_down == 200,
          "while the held-for time kept counting - it is the input object's");
    moved = ez2_select_wheel_step(&w, 0, 0, 0, 1, 0);
    check(moved == 0,
          "so the first tick after it shuts does not fire a banked repeat "
          "(one repeat counted, the long list wants more than 4)");
}

static void test_carousel_placement(void)
{
    ez2_select_wheel w;
    ez2_select_place p;

    ez2_select_wheel_init(&w, 40, 3);   /* scroll = 300, on the cursor */

    /* The focus: full size, full brightness, and the centre the drawer
     * m431ae0 paints the big disc at - the spot the port had hand-placed at
     * (454, 230) before the math was read. */
    check(ez2_select_wheel_place(&w, 3, &p) == 1, "the focused entry places");
    check(p.size == 176.0f && p.bright == 255, "at full size and brightness");
    check(fabsf(p.x - 473.6f) < 1.0f && fabsf(p.y - 231.0f) < 1.0f,
          "at the arc's focus, (473.6, 231)");

    /* One entry along in each direction: spread 200, the far size and dim. */
    check(ez2_select_wheel_place(&w, 4, &p) == 1 &&
          p.size == 112.0f && p.bright == 0x9b,
          "the next entry is at the far size and 0x9b bright");
    check(ez2_select_wheel_place(&w, 2, &p) == 1 && p.size == 112.0f,
          "and so is the previous one");

    /* The gate: d*2 must sit in (-400, 800) - two entries below the focus
     * and four above exist, the rest cull. */
    check(ez2_select_wheel_place(&w, 6, &p) == 1 &&
          ez2_select_wheel_place(&w, 7, &p) == 0,
          "the gate admits +3 entries and culls +4 (d = 800 is out)");
    check(ez2_select_wheel_place(&w, 1, &p) == 0,
          "and culls -2 (d = -400 is out)");

    /* Mid-chase the sizes interpolate: scroll 50 units past the cursor's
     * slot puts the focus at d=-100 -> 176/(1+1) = 88... no - the SPREAD is
     * doubled, so 50 raw is d=-100: size 176/2 = 88 is the NEXT band? No:
     * |d|=100 < 200, so 176/(1+100*0.01) = 88. */
    w.scroll = 350.0f;
    check(ez2_select_wheel_place(&w, 3, &p) == 1 &&
          fabsf(p.size - 88.0f) < 0.01f && p.bright == 0x9b,
          "half a slot off focus the disc is at 88px and already dim");

    /* ONE DISC ON SCREEN, and that is the cabinet's behaviour - confirmed
     * 2026-08-30. The gate admits five entries out of forty and four of them
     * are off the 640x480 screen; the neighbours exist so a disc can fly the
     * arc while the scroll chases, not so several sit there together. This
     * check exists because the arithmetic reads like a carousel that is
     * broken, and the next reader's instinct will be to widen the gate or
     * drop the doubling. If this assertion fails, the screen has been
     * "fixed" into something the game does not do. */
    w.scroll = 0.0f;
    {
        int i, placed = 0, onscreen = 0;

        for (i = 0; i < 40; i++)
            if (ez2_select_wheel_place(&w, i, &p)) {
                placed++;
                if (p.x >= 0.0f && p.x <= 640.0f &&
                    p.y >= 0.0f && p.y <= 480.0f)
                    onscreen++;
            }
        check(placed == 5, "five of forty entries pass the gate");
        check(onscreen == 1, "and exactly ONE of them is on screen");
    }

    /* The ring: the last entry of the list sits one slot BELOW entry 0. */
    w.scroll = 0.0f;
    check(ez2_select_wheel_place(&w, 39, &p) == 1 && p.size == 112.0f,
          "the list's tail wraps to just below the head - the wheel is a "
          "ring, not a strip");
}

/* The focused disc's swing spring (m431ae0's tail): rest angles are whole
 * extra turns per difficulty, the approach closes a sixth of the gap per
 * frame, and the art flip's 180-degree line is crossed on the way up. */
static void test_swing_spring(void)
{
    static const struct { int idx; float rest; } d[4] = {
        { 0, 0.0f }, { 1, 360.0f }, { 3, 720.0f }, { 4, 1080.0f },
    };
    int k;

    for (k = 0; k < 4; k++) {
        float angle = 0.0f, step = -30.0f;
        int f, crossed = 0;

        for (f = 0; f < 600; f++) {
            ez2_select_swing_tick(d[k].idx, &angle, &step);
            if (angle >= 180.0f)
                crossed = 1;
        }
        check(fabsf(angle - d[k].rest) < 0.5f,
              "the spring rests at the difficulty's own full turn");
        check(crossed == (d[k].idx != 0),
              "and crosses the art flip's 180 line iff the tier is not NM");
    }

    /* Coming back DOWN from EX to NM spins out through 180 again. */
    {
        float angle = 1080.0f, step = 0.0f;
        int f, recrossed = 0;

        for (f = 0; f < 600; f++) {
            ez2_select_swing_tick(0, &angle, &step);
            if (angle < 180.0f)
                recrossed = 1;
        }
        check(fabsf(angle) < 0.5f && recrossed,
              "a retarget to NM unwinds every turn and re-shows the NM face");
    }
}

/* The song-name rail - m438d30 @0x438d30 + drawOne @0x4323c0. The rail is
   the other half of the select page and the half a player actually reads:
   fifteen 256x32 title pictures down the left edge with the cursor's own in
   a widened gap. */
static void test_name_rail(void)
{
    ez2_select_wheel w;
    ez2_select_rail  r;
    int   k, seen = 0, focus_slot = -1;
    float prev_y = -1e9f;

    ez2_select_wheel_init(&w, 40, 17);   /* scroll = 1700, on the cursor */

    check(ez2_select_rail_slots(&w) == 40,
          "a list of 30 or more walks one slot per entry");

    for (k = 0; k < ez2_select_rail_slots(&w); k++) {
        if (!ez2_select_rail_place(&w, k, &r))
            continue;
        seen++;
        check(r.x == 26.5f, "every plate's left edge is drawOne's 76.5 - 50");
        check(r.y > prev_y, "and the rail runs strictly DOWN the screen");
        prev_y = r.y;
        if (r.entry == w.cursor)
            focus_slot = k;
    }
    check(seen == 15, "fifteen slots pass the 85..1500 gate");

    /* THE FOCUS IS AT d == 700, not at d == 0 like the disc carousel's -
       the walk's seven-slot lead is what puts it there. */
    check(focus_slot == w.cursor + 7,
          "the cursor's own plate is seven slots along - the d==700 focus");
    check(ez2_select_rail_place(&w, focus_slot, &r) == 1 && r.bright == 0xff,
          "and it is drawn at full brightness");
    check(fabsf(r.y + 16.0f + EZ2_SELECT_RAIL_DY - 189.8f) < 0.5f,
          "with its top edge at y 189.8 once drawOne's centring is added");

    /* The widened band: ~50px of air above the focused row and ~90 below,
       against a 31.7 pitch everywhere else. That gap IS the highlight. */
    {
        float above, below, focus;

        ez2_select_rail_place(&w, focus_slot - 1, &r); above = r.y;
        ez2_select_rail_place(&w, focus_slot,     &r); focus = r.y;
        ez2_select_rail_place(&w, focus_slot + 1, &r); below = r.y;
        check(fabsf((focus - above) - 49.6f) < 0.5f,
              "the row above the focus sits 49.6 up, not the 31.7 pitch");
        check(fabsf((below - focus) - 89.8f) < 0.5f,
              "and the row below 89.8 down - the gap the cursor fills");
        ez2_select_rail_place(&w, focus_slot + 2, &r); above = r.y;
        check(fabsf((above - below) - 31.7f) < 0.5f,
              "past which the flat 0.317 pitch resumes");
    }

    /* Both ends fade: dark coming in at the top, dimming out at the
       bottom, full through the middle. And never out of range - the
       original's own 1455 - d goes negative past d 1455. */
    check(ez2_select_rail_place(&w, 18, &r) == 1 && r.bright == 100,
          "the topmost row is dim (bright = d)");
    check(ez2_select_rail_place(&w, 30, &r) == 1 && r.bright == 155,
          "and the bottom ones fade back out (1455 - d)");
    /* AND THE BOTTOM OF THE RAIL GOES NEGATIVE TOO, for the same reason the
       CV2 page's does: `1455 - (int)d` against a cull that stops at 1500.
       The function's own comment has said so since it was written; this
       check still asserted a byte and had been failing on it. */
    for (k = 0; k < ez2_select_rail_slots(&w); k++)
        if (ez2_select_rail_place(&w, k, &r))
            check(r.bright >= -45 && r.bright <= 255,
                  "brightness is a byte at the top and runs to -45 at the bottom");

    /* A SHORT LIST REPEATS. Under 30 entries the walk runs count*60 slots
       with a wider wrap, so the rail stays full instead of showing ten
       plates and five gaps - which is the whole reason for the two
       halves. */
    ez2_select_wheel_init(&w, 10, 3);
    check(ez2_select_rail_slots(&w) == 600,
          "a list under 30 walks sixty times round");
    {
        int  count[10];
        int  n = 0;

        for (k = 0; k < 10; k++)
            count[k] = 0;
        for (k = 0; k < ez2_select_rail_slots(&w); k++)
            if (ez2_select_rail_place(&w, k, &r)) {
                check(r.entry >= 0 && r.entry < 10, "every slot names a row");
                count[r.entry]++;
                n++;
            }
        check(n == 15, "ten songs still fill fifteen rail slots");
        check(count[0] == 2 && count[1] == 2 && count[2] == 1,
              "five of them twice over - the rail repeats the list");
    }
}

/* CV2Mix's own page - m4391b0 @0x4391b0. A different window, a different
   gate, a different focus and a flat ramp: nothing about it is the keys
   page, which is the finding. */
static void test_cv2_page(void)
{
    ez2_select_wheel w;
    ez2_select_cv2   c;
    int k, seen = 0, focus_slot = -1;
    float prev = -1e9f;

    ez2_select_wheel_init(&w, 40, 17);       /* scroll = 1700 */

    check(ez2_select_cv2_slots(&w) == 40,
          "one slot per entry - CV2 walks the RAW table, not a category page");

    for (k = 0; k < ez2_select_cv2_slots(&w); k++) {
        if (!ez2_select_cv2_place(&w, k, &c))
            continue;
        seen++;
        check(c.x == 45.0f, "every panel sits at x 45");
        check(c.y > prev, "and the column runs down the screen");
        prev = c.y;
        if (c.entry == w.cursor)
            focus_slot = k;
    }
    check(seen == 12, "twelve slots pass the 85..1200 gate");

    /* THE FOCUS IS AT d == 500, not the keys rail's 700 - a FIVE slot lead
       rather than seven. Getting this wrong points the whole column at the
       wrong song. */
    check(focus_slot == w.cursor + 5,
          "the cursor's own panel is five slots along - the d==500 focus");
    check(ez2_select_cv2_place(&w, focus_slot, &c) == 1 && c.bright == 0xff,
          "and it is drawn at full brightness");

    /* A FLAT RAMP. The rail opens a gap around its focus with a cosine;
       this one does not - every step is the same 39.06 px. */
    {
        float a, b, cc;

        ez2_select_cv2_place(&w, focus_slot - 1, &c); a = c.y;
        ez2_select_cv2_place(&w, focus_slot,     &c); b = c.y;
        ez2_select_cv2_place(&w, focus_slot + 1, &c); cc = c.y;
        check(fabsf((b - a) - 39.0625f) < 0.01f &&
              fabsf((cc - b) - 39.0625f) < 0.01f,
              "the pitch is a flat 39.06 either side of the focus - no arc");
    }

    /* Both ends fade, on this page's own numbers. */
    check(ez2_select_cv2_place(&w, 18, &c) == 1 && c.bright == 100,
          "the top panel is dim (bright = d)");
    /* THE BOTTOM OF THE RUN GOES NEGATIVE AND THE ORIGINAL KEEPS IT. The
       fade past d == 900 is `1155 - (int)d` and d runs to 1200, so the last
       panel asks for -45; m4324b0 @0x4324b0 ORs the value into itself rather
       than packing four bytes, so -45 comes out 0xffffffd3 - which is what
       the original draws its bottom row with (measured, playcv2_hits). A
       clamp to zero made that row invisible in the port. */
    for (k = 0; k < ez2_select_cv2_slots(&w); k++)
        if (ez2_select_cv2_place(&w, k, &c))
            check(c.bright >= -45 && c.bright <= 255,
                  "brightness is a byte at the top and runs to -45 at the bottom");

    /* And it is NOT the keys page: same wheel, different answers. */
    {
        ez2_select_rail r;
        int rail_focus = -1, cv2_focus = -1;

        for (k = 0; k < ez2_select_rail_slots(&w); k++)
            if (ez2_select_rail_place(&w, k, &r) && r.entry == w.cursor)
                { rail_focus = k; break; }
        for (k = 0; k < ez2_select_cv2_slots(&w); k++)
            if (ez2_select_cv2_place(&w, k, &c) && c.entry == w.cursor)
                { cv2_focus = k; break; }
        check(rail_focus != cv2_focus,
              "the two pages do not even agree on which slot the cursor is");
    }
}

/* THE DIFFICULTY COLUMN (U4). Read off m4458d0 @0x4458d0: its ladders
 * (0x445c42..0x445d0c) and clampCursor (0x446003..0x4461f9, the jump table at
 * 0x4462cc). Tiers 0..3 are NM, HD, SHD, EX. */
static void test_tier_column(void)
{
    static const int all[4]   = { 1, 1, 1, 1 };
    static const int no_ex[4] = { 1, 1, 1, 0 };
    static const int hd[4]    = { 1, 1, 0, 0 };
    static const int nm[4]    = { 1, 0, 0, 0 };
    static const int nm_ex[4] = { 1, 0, 0, 1 };
    static const int gap[4]   = { 1, 1, 0, 1 };
    static const int nm_shd[4] = { 1, 0, 1, 0 };
    int t, c;

    t = 3; c = ez2_select_tier_clamp(&t, no_ex);
    check(t == 2 && c == 2,
          "EX onto a song with no EX lands on SHD, one step down (case 4, "
          "0x446150) - the port dropped to NM");
    c = ez2_select_tier_clamp(&t, all);
    check(t == 2 && c == 2,
          "and the column stays SHD on the next song, even one with EX");
    t = 3; c = ez2_select_tier_clamp(&t, hd);
    check(t == 1 && c == 1, "EX with neither EX nor SHD is HD (0x44615e)");
    t = 3; c = ez2_select_tier_clamp(&t, nm);
    check(t == 1 && c == 0,
          "and HD UNCHECKED: a song with NM alone shows HD for the tick, "
          "loading NM (the post-check at 0x4461e7)");
    c = ez2_select_tier_clamp(&t, nm);
    check(t == 0 && c == 0, "and the next tick's case 2 takes it to NM");
    t = 2; c = ez2_select_tier_clamp(&t, gap);
    check(t == 1 && c == 1, "SHD without SHD is HD");
    t = 1; c = ez2_select_tier_clamp(&t, nm_shd);
    check(t == 0 && c == 0, "HD without HD is NM (0x44607d)");
    t = 3; c = ez2_select_tier_clamp(&t, all);
    check(t == 3 && c == 3, "EX on a song with EX stays");

    check(ez2_select_tier_step(0, +1, all) == 1 &&
          ez2_select_tier_step(3, +1, all) == 3 &&
          ez2_select_tier_step(0, -1, all) == 0,
          "a step moves one column, bounded at both ends");
    check(ez2_select_tier_step(1, +1, gap) == 1,
          "STEPPING STOPS BELOW A GAP: up from HD with no SHD stays HD "
          "(`cur >= 3 && !SHD -> 2`) - the port's chart list reached EX");
    check(ez2_select_tier_step(0, +1, nm_ex) == 0,
          "so a song with NM and EX alone never steps to EX");
    check(ez2_select_tier_step(3, -1, nm_ex) == 0 &&
          ez2_select_tier_step(3, -1, gap) == 1,
          "but down from EX skips the gap: the ladder's first match wins");
}

/* U1 - the turntable's running total, m40c4b0 @0x40c4b0, against the
 * ORIGINAL's own recordings (tools/oracle, CV2 select, limit 10, the
 * handler's `accum > 10`). Returns how many ticks passed the threshold. */
static int crossings(ez2_tt_accum *a, int units, int frames, int idle,
                     int *at, int max)
{
    int f, n = 0;

    for (f = 0; f < frames + idle; f++) {
        int t = ez2_tt_accum_tick(a, f < frames ? units : 0, 10);

        if (t > 10) {
            if (at && n < max)
                at[n] = f;
            n++;
        }
    }
    return n;
}

static void test_tt_accum(void)
{
    ez2_tt_accum a = { 0, 0 };
    int at[8], n, k, total = 0;

    /* ttprobe: 40 units at 1 a tick - the original stepped on the edge at
     * +0 and then at +10, +21, +32: a crossing at 11 each time, the total
     * thrown away on the next tick and counted up again from there. */
    n = crossings(&a, 1, 40, 240, at, 8);
    check(n == 3 && at[0] == 10 && at[1] == 21 && at[2] == 32,
          "a long spin crosses at 11, 22 and 33 units - the original's "
          "steps at +10, +21 and +32 ticks");
    /* then 30 units at 2 a tick, 240 ticks later: the original stepped at
     * +5 and +11 - which is a total starting from NOTHING, though the
     * first spin left 7 in it. Six still ticks clear it. */
    n = crossings(&a, 2, 15, 60, at, 8);
    check(n == 2 && at[0] == 5 && at[1] == 11,
          "and a spin after a pause starts from zero: +5 and +11, as "
          "recorded - left at 7 it would have crossed at +1");

    /* cv27k: five spins of 5 units, 55 still ticks apart. The original
     * made five steps, one per spin's edge - no crossing at all. */
    a.total = a.still = 0;
    for (k = 0; k < 5; k++)
        total += crossings(&a, 1, 5, 55, 0, 0);
    check(total == 0,
          "FIVE SPINS A SECOND APART NEVER CROSS - the port kept the total "
          "across the pauses and stepped once too far on the fifth (U1)");

    /* The clear takes SIX still ticks, this one and the five in history. */
    a.total = a.still = 0;
    for (k = 0; k < 8; k++)
        ez2_tt_accum_tick(&a, 1, 10);
    for (k = 0; k < 5; k++)
        ez2_tt_accum_tick(&a, 0, 10);
    check(a.total == 8, "five still ticks keep the total");
    ez2_tt_accum_tick(&a, 0, 10);
    check(a.total == 0, "the sixth clears it");
}

int main(void)
{
    test_chase_bands();
    test_chase_takes_the_ring_short_way();
    test_step_thresholds();
    test_idle_and_preview();
    test_preview_dwell_on_the_screen();
    test_panel_gates_the_wheel();
    test_carousel_placement();
    test_swing_spring();
    test_name_rail();
    test_cv2_page();
    test_tier_column();
    test_tt_accum();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
