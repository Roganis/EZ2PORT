/* The song-select wheel - the cursor's input rules and the scroll's chase.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The game's select cursor is not an instant list index: presses, held keys
 * and the turntable all step a cursor, and a SCROLL value then chases
 * `cursor * 100` at a stepped velocity. Both halves are read off matched or
 * call-exact reconstructions, and both are pure arithmetic - which is why
 * they live here and not in the tool: the feel of the wheel is game
 * behaviour, testable with no screen.
 *
 * ---- the input side, read off `inputRubyMix` @0x43b8d0 (100%) ------------
 *
 * All thirteen handlers share the shape (`src/songselectinput.cpp`); the
 * per-mode differences are which buttons feed it, not the arithmetic:
 *
 *   - a step fires on a BUTTON EDGE, on the turntable's accumulator passing
 *     a threshold, or on a HOLD-REPEAT counter passing one;
 *   - the thresholds are LIST-SIZE dependent, split on `count >= 8`: the
 *     turntable needs +-0x14 on a short list and +-0xa on a long one, the
 *     repeat counter > 0xa short and > 3 long - a short list scrolls
 *     deliberately, a long one fast;
 *   - the repeat counter starts counting only once the key has been held
 *     0x96 (150) ticks, increments per tick, and EVERY counter resets on
 *     ANY step - so repeat cadence is ~11 frames short, ~4 long;
 *   - a step remembers the previous cursor, zeroes the idle counter, stops
 *     the preview; the idle counter feeds the preview reload at > 0x1e (30).
 *
 * The move sound is `system\SongSelect\select2.wav` for the keys modes
 * (`select.wav` in modes 6..9, CV2's own elsewhere) and the confirm
 * `decide.wav` - the ctor @0x435390 loads them (`src/songselectctor.cpp`);
 * the shipped tree carries them as `.ssf`.
 *
 * ---- the motion side, read off update2 @0x446540 (call-exact) ------------
 *
 * Per tick the scroll moves toward `cursor * 100` by a velocity picked from
 * the remaining distance - 5 under 50, 10 under 100, 20 under 200, 30
 * beyond - taking the SHORT WAY around the ring (the wrap arms re-bias by
 * count*100 first; note the game's wrap-DOWN ladder is 5/10/30/50, not
 * 5/10/20/30 - reproduced as read). It snaps when within 10, snaps a
 * wrap-approach to a zero target from count*100-10, and re-wraps into
 * [0, count*100).
 *
 * The port's select list positions rows from `scroll`, so the chase is what
 * a player sees. The RADIO modes (6..9) have none of this - their handlers
 * step the cursor directly (PORT-DELTAS, song-select behaviour 4) - and the
 * eased ANGLE pair at +0x20c0d4/+0x20c0d8 (the 2*pi/count per step, chased
 * by a third per tick) drives the rotating disc, not this scroll.
 */
#ifndef EZ2_SELECTWHEEL_H
#define EZ2_SELECTWHEEL_H

#ifdef __cplusplus
extern "C" {
#endif

/* The game's constants, named so the tests read like the listing. */
#define EZ2_WHEEL_HOLD_ARM     0x96   /* ticks held before repeat counts */
#define EZ2_WHEEL_REP_SHORT    0xa    /* repeat counter threshold, count < 8 */
#define EZ2_WHEEL_REP_LONG     3      /* and count >= 8 */
#define EZ2_WHEEL_ACCUM_SHORT  0x14   /* turntable threshold, count < 8 */
#define EZ2_WHEEL_ACCUM_LONG   0xa    /* and count >= 8 */
#define EZ2_WHEEL_IDLE_PREVIEW 0x1e   /* idle ticks before the preview */

typedef struct ez2_select_wheel {
    int   count;       /* f7c - entries on the ring */
    int   cursor;      /* f84 - wrapped into [0, count) */
    int   prev;        /* f_bfdd8 - the cursor before the last step */
    float scroll;      /* f_c4 - entry units of 100, chases cursor*100 */

    int   hold_up;     /* ticks the up control has been held (heldFor) */
    int   hold_down;
    int   rep_up;      /* f_c0e20 / f_c0e24 - the repeat counters */
    int   rep_down;
    int   accum;       /* the turntable accumulator, if the caller has one */
    int   idle;        /* f_20e894 - ticks since the last step */
} ez2_select_wheel;

void ez2_select_wheel_init(ez2_select_wheel *w, int count, int cursor);

/* One input tick. `up_edge`/`down_edge` are this tick's presses;
 * `up_held`/`down_held` whether the controls are down at all (the wheel
 * counts the hold itself). `accum_delta` adds to the turntable accumulator
 * (0 for a keyboard). Returns -1, 0 or +1 - how the cursor stepped - and a
 * caller that gets non-zero stops its preview and plays the move sound,
 * which is the game's own aftermath. */
int  ez2_select_wheel_step(ez2_select_wheel *w, int up_edge, int down_edge,
                           int up_held, int down_held, int accum_delta);

/* One motion tick - the stepped-velocity chase. Call once per frame. */
void ez2_select_wheel_chase(ez2_select_wheel *w);

/* 1 once the idle dwell has reached the preview threshold. */
int  ez2_select_wheel_wants_preview(const ez2_select_wheel *w);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SELECTWHEEL_H */
