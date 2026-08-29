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
    for (i = 0; i < EZ2_WHEEL_IDLE_PREVIEW; i++)
        (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    check(!ez2_select_wheel_wants_preview(&w),
          "thirty idle ticks are not yet a preview (the gate is > 0x1e)");
    (void)ez2_select_wheel_step(&w, 0, 0, 0, 0, 0);
    check(ez2_select_wheel_wants_preview(&w), "the thirty-first is");

    (void)ez2_select_wheel_step(&w, 0, 1, 0, 0, 0);
    check(!ez2_select_wheel_wants_preview(&w),
          "a step resets the dwell - the preview waits again");
}

int main(void)
{
    test_chase_bands();
    test_chase_takes_the_ring_short_way();
    test_step_thresholds();
    test_idle_and_preview();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
