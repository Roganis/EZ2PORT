/* The song-select wheel - implementation. Header comment in selectwheel.h;
 * every constant and arm below is a transcription, with its source named.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "selectwheel.h"

void ez2_select_wheel_init(ez2_select_wheel *w, int count, int cursor)
{
    w->count  = count > 0 ? count : 1;
    w->cursor = (count > 0) ? ((cursor % count) + count) % count : 0;
    w->prev   = w->cursor;
    /* The seed @0x435070 / the re-entry blocks in update2: scroll and target
     * start ON the cursor - no chase on entry. */
    w->scroll = (float)(w->cursor * 100);
    w->hold_up = w->hold_down = 0;
    w->rep_up = w->rep_down = 0;
    w->accum = 0;
    w->idle = 0;
}

/* One direction's step test - inputRubyMix @0x43b8d0. The turntable
 * accumulator, the button edge, and the hold-repeat counter are OR'd; the
 * caller (below) resets both repeat counters when either direction fires,
 * as the `moved == 1` aftermath does. */
static int dir_fires(int accum_past, int edge, int rep, int rep_thresh)
{
    return accum_past || edge || rep > rep_thresh;
}

int ez2_select_wheel_step(ez2_select_wheel *w, int up_edge, int down_edge,
                          int up_held, int down_held, int accum_delta)
{
    int short_list = w->count < 8;
    int rep_thresh = short_list ? EZ2_WHEEL_REP_SHORT : EZ2_WHEEL_REP_LONG;
    int acc_thresh = short_list ? EZ2_WHEEL_ACCUM_SHORT : EZ2_WHEEL_ACCUM_LONG;
    int moved = 0;   /* net step for the caller */
    int fired = 0;   /* the original's `moved` FLAG - either direction */

    /* heldFor: frames the control has been down. The repeat counter counts
     * only past the 150-tick arm (`heldFor(..) >= 0x96` gates the ++). */
    w->hold_up   = up_held   ? w->hold_up + 1   : 0;
    w->hold_down = down_held ? w->hold_down + 1 : 0;
    if (w->hold_up >= EZ2_WHEEL_HOLD_ARM)
        w->rep_up++;
    if (w->hold_down >= EZ2_WHEEL_HOLD_ARM)
        w->rep_down++;

    w->accum += accum_delta;

    /* Down the list first, then up - the handlers test the +accum block
     * before the -accum block, and both can fire in one tick (a step each
     * way cancels, which is what the original does too). */
    if (dir_fires(w->accum > acc_thresh, down_edge, w->rep_down, rep_thresh)) {
        w->prev = w->cursor;
        w->cursor += 1;
        moved += 1;
        fired = 1;
    }
    if (dir_fires(w->accum < -acc_thresh, up_edge, w->rep_up, rep_thresh)) {
        w->prev = w->cursor;
        w->cursor -= 1;
        moved -= 1;
        fired = 1;
    }

    /* The wrap runs every tick, not only on a step (`f84 = (f84+f7c) % f7c`
     * sits after the step blocks unconditionally). */
    w->cursor = ((w->cursor % w->count) + w->count) % w->count;

    if (fired) {
        /* The `moved == 1` aftermath: idle to zero, BOTH repeat counters to
         * zero, the accumulator consumed. (The original re-latches the
         * accumulator inside its input object; consuming it here is the same
         * one-step-per-threshold behaviour.) A step each way still runs it,
         * as the original's flag does. */
        w->idle = 0;
        w->rep_up = w->rep_down = 0;
        w->accum = 0;
    }
    w->idle++;

    return moved;
}

void ez2_select_wheel_chase(ez2_select_wheel *w)
{
    /* update2 @0x446540, the non-radio arm. `nf` is the ring length in
     * entries; all comparisons strict, exactly as compiled. */
    float target = (float)(w->cursor * 100);
    float nf = (float)w->count;
    float d = target - w->scroll;

    if (d > nf * 50.0f) {
        /* Shorter the other way round the ring, downward. NOTE the ladder:
         * 5/10/30/50, not 5/10/20/30 - the original's own asymmetry. */
        float dd = d - nf * 100.0f;
        if (dd > -50.0f)        w->scroll -= 5.0f;
        else if (dd > -100.0f)  w->scroll -= 10.0f;
        else if (dd > -200.0f)  w->scroll -= 30.0f;
        else                    w->scroll -= 50.0f;
    } else if (nf * -50.0f > d) {
        float du = d + nf * 100.0f;
        if (50.0f > du)         w->scroll += 5.0f;
        else if (100.0f > du)   w->scroll += 10.0f;
        else if (200.0f > du)   w->scroll += 20.0f;
        else                    w->scroll += 30.0f;
    } else if (50.0f > d && d > -50.0f) {
        w->scroll += (d > 0.0f) ? 5.0f : -5.0f;
    } else if (100.0f > d && d > -100.0f) {
        w->scroll += (d > 0.0f) ? 10.0f : -10.0f;
    } else if (200.0f > d && d > -200.0f) {
        w->scroll += (d > 0.0f) ? 20.0f : -20.0f;
    } else if (d > 0.0f) {
        w->scroll += 30.0f;
    } else {
        w->scroll -= 30.0f;
    }

    if (10.0f > d && d > -10.0f)
        w->scroll = target;
    /* Approaching a zero target through the wrap: snap from the last ten. */
    if (w->scroll > nf * 100.0f - 10.0f && target == 0.0f)
        w->scroll = target;
    if (w->scroll > nf * 100.0f)
        w->scroll -= nf * 100.0f;
    if (0.0f > w->scroll)
        w->scroll += nf * 100.0f;
}

int ez2_select_wheel_wants_preview(const ez2_select_wheel *w)
{
    return w->idle > EZ2_WHEEL_IDLE_PREVIEW;
}
