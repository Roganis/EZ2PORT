/* THE LATE PRESENT - keeping the input path off the vsync wait. The
 * header (ezlate.h) says what for; this says how, after three cabinet logs
 * (2026-09-13) took the refresh ESTIMATOR out of it.
 *
 * THE PERIOD IS THE DISPLAY MODE'S, NEVER MEASURED. The first version took
 * the median interval between swap returns as the refresh. On a driver
 * whose swap blocks on the vblank (Mesa) that is exact; on the cabinet's
 * Windows AMD GL the swap queues the frame and returns in 0.2 ms, so a
 * return time says nothing about the vblank, and every refinement that
 * tried to measure from the few swaps that DID block - the queue filling,
 * or a GPU stall - ratcheted the estimate up: presented fell from 120 a
 * window to 20 (18 fps, then 10), and a 25 ms cap merely floored it at 45.
 * The display mode reports the refresh to the hundredth of a hertz, which
 * is all the pacer needs; nothing here can drift it.
 *
 * THE PHASE COMES FROM A BLOCKING SWAP WHEN THERE IS ONE. A swap that
 * blocked 2 ms or more came back at (or near) a vblank on a driver that
 * waits for it, and the timeline is re-based on that return so the next
 * present is made `margin` before the following vblank - the late present
 * proper. Without one the timeline free-runs at the display's period: one
 * present per refresh, whatever the phase, the driver's queue absorbing it
 * a frame deep at most. On a queueing driver a GPU stall that happens to
 * block 2 ms re-bases the timeline by up to a frame - one doubled or
 * skipped frame - and that is the whole cost.
 *
 * THE TIMELINE IS FIXED, NOT "A PERIOD AFTER THE LAST PRESENT". The
 * cabinet's passes are 5 ms, so a present made when past due and re-based
 * on its own late time would lose 0..5 ms a refresh, 52 fps out of 60. The
 * due time advances by whole periods and re-bases only after a stall. */
#include "ezlate.h"
#include "../platform.h"

#include <stdlib.h>
#include <SDL3/SDL.h>

static int      g_on;
static uint64_t g_period;         /* the display mode's refresh, ns; 0 = unknown */
static uint64_t g_margin;         /* how early the swap is made, ns */
static uint64_t g_next_due;       /* the timeline's next present, ns */
static uint64_t g_last_call;      /* when the last swap was called */
static unsigned g_presented, g_skipped, g_missed;
static int      g_gated;          /* the last swap was made by the gate's say-so */
static int      g_anchored;       /* the timeline sits on a blocking swap's vblank */

#define SWAP_BLOCKED_NS 2000000ull

void ezSetLatePresent(int on)
{
    g_on = on ? 1 : 0;
    if (!g_margin) {
        /* EZ2_PRESENT_MARGIN_MS tunes the lead on a cabinet whose swap
         * returns late or whose driver needs longer to flush; 3 ms leaves
         * room for a render and a loop pass on a 16.7 ms refresh. */
        const char *e = getenv("EZ2_PRESENT_MARGIN_MS");
        double ms = e && e[0] ? atof(e) : 3.0;
        if (ms < 0.5) ms = 0.5;
        if (ms > 12.0) ms = 12.0;
        g_margin = (uint64_t)(ms * 1000000.0);
    }
    if (!g_on) {
        g_period = 0;
        g_next_due = 0;
        g_last_call = 0;
        g_anchored = 0;
    }
}

int ez2_late_on(void)
{
    return g_on;
}

static uint64_t period_now(void)
{
    if (!g_period) {
        double hz = ezDisplayRefreshHz();
        if (hz > 1.0)
            g_period = (uint64_t)(1e9 / hz);
    }
    return g_period;
}

int ez2_late_gate(uint64_t now_ns)
{
    uint64_t per;

    if (!g_on || !ezVsyncActive()) {
        g_presented++;
        return 1;
    }
    per = period_now();
    if (!per) {
        g_presented++;                /* no refresh to pace by: every pass */
        return 1;
    }
    /* A stall past a whole period re-bases the timeline on now rather
     * than presenting a burst to catch up. */
    if (!g_next_due || g_next_due + per < now_ns) {
        g_next_due = now_ns;
        g_anchored = 0;
    }
    if (now_ns + g_margin >= g_next_due) {
        g_next_due += per;
        g_presented++;
        g_gated = 1;
        return 1;
    }
    g_skipped++;
    return 0;
}

double ezPresentEtaMs(void)
{
    uint64_t now;

    if (!g_on || !ezVsyncActive() || !g_next_due || !g_period)
        return 0.0;
    now = SDL_GetTicksNS();
    if (g_next_due <= now)
        return 0.0;
    if (g_next_due - now > g_period)
        return (double)g_period / 1e6;
    return (double)(g_next_due - now) / 1e6;
}

void ez2_late_returned(uint64_t ret_ns)
{
    ez2_late_swapped(ret_ns, ret_ns);
}

void ez2_late_swapped(uint64_t call_ns, uint64_t ret_ns)
{
    uint64_t per = g_period;

    if (per && ret_ns > call_ns && ret_ns - call_ns >= SWAP_BLOCKED_NS &&
        ret_ns - call_ns < per * 2) {
        /* Came back on a vblank (or a stall of the same size): the next
         * present is due `margin` before the vblank after it. A gated swap
         * that was called early enough and still blocked most of a period
         * was on time; one that blocked past a period missed its vblank -
         * count it, and widen the margin half a millisecond, to eight. */
        if (g_gated && ret_ns - call_ns > per + per / 2) {
            g_missed++;
            if (g_margin < 8000000ull)
                g_margin += 500000ull;
        }
        g_next_due = ret_ns + per - g_margin;
        g_anchored = 1;
    }
    g_last_call = call_ns;
    g_gated = 0;
}

void ez2_late_stats(unsigned *presented, unsigned *skipped, unsigned *missed)
{
    if (presented) *presented = g_presented;
    if (skipped)   *skipped   = g_skipped;
    if (missed)    *missed    = g_missed;
    g_presented = g_skipped = g_missed = 0;
}
