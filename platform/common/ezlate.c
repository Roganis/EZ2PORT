/* The late present - see ezlate.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE. */
#include "ezlate.h"
#include "../platform.h"

#include <stdlib.h>
#include <SDL3/SDL.h>

#define HIST 16

static int      g_on;
static uint64_t g_last_ret;       /* when the last swap returned, ns */
static uint64_t g_period;         /* the refresh, ns; 0 until measured */
static uint64_t g_margin;         /* how early the swap is made, ns */
static uint64_t g_hist[HIST];
static int      g_hn;
static unsigned g_presented, g_skipped, g_missed;
static int      g_gated;          /* the last swap was made by the gate's say-so */
/* THE ANCHOR. A swap that BLOCKED came back on a vblank and says where the
 * refresh is; one that returned at once (a driver queueing frames - the
 * cabinet's Windows AMD GL, swap 0.2 ms) says nothing about it. Only
 * blocking returns feed the period and the anchor; and with none in the
 * last eight swaps the gate stands down and every pass presents. */
static uint64_t g_last_anchor;    /* the last blocking return, ns */
static uint64_t g_last_present;   /* the last swap made, blocking or not */
static unsigned g_blockmask;      /* the last eight swaps: bit = it blocked */
static int      g_prev_blocked;
#define SWAP_BLOCKED_NS 1000000ull

void ezSetLatePresent(int on)
{
    g_on = on ? 1 : 0;
    if (!g_margin) {
        /* EZ2_PRESENT_MARGIN_MS tunes the lead on a cabinet whose swap
         * returns late or whose driver needs longer to flush; 3 ms leaves
         * room for a 0.3 ms render and a 1 ms loop sleep on a 16.7 ms
         * refresh, and on a 4 ms one it is most of the frame, which is
         * what the unsynchronised loop did anyway. */
        const char *e = getenv("EZ2_PRESENT_MARGIN_MS");
        double ms = e && e[0] ? atof(e) : 3.0;
        if (ms < 0.5) ms = 0.5;
        if (ms > 12.0) ms = 12.0;
        g_margin = (uint64_t)(ms * 1000000.0);
    }
    if (!g_on) {
        g_last_ret = 0;
        g_period = 0;
        g_hn = 0;
        g_last_anchor = g_last_present = 0;
        g_blockmask = 0;
        g_prev_blocked = 0;
    }
}

int ez2_late_on(void)
{
    return g_on;
}

/* The first vblank after the last present: the frame it queued shows at the
 * vblank after the present, so the next swap is for the one after that. */
static uint64_t next_vblank(void)
{
    uint64_t next = g_last_anchor + g_period;

    if (g_last_present > g_last_anchor)
        next = g_last_anchor + g_period * ((g_last_present - g_last_anchor) / g_period + 1);
    return next;
}

int ez2_late_gate(uint64_t now_ns)
{
    uint64_t next;

    if (!g_on || !ezVsyncActive() || !g_period || !g_last_anchor ||
        (g_blockmask & 0xff) == 0) {
        /* UNANCHORED: no swap of the last eight blocked, so the refresh is
         * not known and the driver's own queue paces the loop. Skipping
         * here fed the gate its own cadence, which grew every time the
         * queue stalled - "presented" fell from 120 a window to 36, the
         * cabinet at 18 fps (the owner's log, 2026-09-13). */
        g_presented++;
        return 1;
    }
    next = next_vblank();
    if (now_ns + g_margin >= next) {
        g_presented++;
        g_gated = 1;
        return 1;
    }
    g_skipped++;
    return 0;
}

double ezPresentEtaMs(void)
{
    uint64_t now, next;

    if (!g_on || !ezVsyncActive() || !g_period || !g_last_ret)
        return 0.0;
    now = SDL_GetTicksNS();
    next = g_last_ret + g_period;
    if (next <= now)
        return 0.0;
    if (next - now > g_period)
        return (double)g_period / 1e6;
    return (double)(next - now) / 1e6;
}

void ez2_late_returned(uint64_t ret_ns)
{
    ez2_late_swapped(ret_ns, ret_ns);
}

void ez2_late_swapped(uint64_t call_ns, uint64_t ret_ns)
{
    int blocked = ret_ns > call_ns && ret_ns - call_ns >= SWAP_BLOCKED_NS;

    g_blockmask = (g_blockmask << 1) | (blocked ? 1u : 0u);
    g_last_present = ret_ns;
    if (!blocked) {
        /* Nothing learned about the refresh; the anchor and the period
         * stand, and the miss test does not apply. */
        g_last_ret = ret_ns;
        g_gated = 0;
        g_prev_blocked = 0;
        return;
    }
    if (g_last_anchor && ret_ns > g_last_anchor) {
        uint64_t dt = ret_ns - g_last_anchor;
        int consecutive = g_prev_blocked;

        /* A swap that did not block (the window hidden, vsync refused) is
         * under a millisecond and says nothing about the refresh; a stall
         * over a tenth of a second is not a refresh either. */
        /* A GATED SWAP THAT CAME BACK A REFRESH LATE MISSED ITS VBLANK: the
         * margin was too short for this machine's swap. Widen it, half a
         * millisecond a miss, up to eight - the cost is that much more
         * blocking, the alternative is a doubled frame. */
        if (consecutive && g_gated && g_period && dt > g_period + g_period * 3 / 4) {
            g_missed++;
            if (g_margin < 8000000ull)
                g_margin += 500000ull;
        }
        if (dt > 1000000ull && dt < 100000000ull) {
            int i, j, n;
            uint64_t sorted[HIST];

            g_hist[g_hn % HIST] = dt;
            g_hn++;
            /* THE MEDIAN, NOT THE MINIMUM. A compositor hands the swap back
             * a little early or late of the vblank, so the smallest interval
             * undershoots the refresh and a miss test against it fired on
             * jitter alone (56 "misses" in a window that presented every
             * one of its 480 frames). The median of the last sixteen sits
             * on the refresh and shrugs off the odd doubled one. */
            n = g_hn < HIST ? g_hn : HIST;
            for (i = 0; i < n; i++) {
                uint64_t v = g_hist[i];
                for (j = i; j > 0 && sorted[j - 1] > v; j--)
                    sorted[j] = sorted[j - 1];
                sorted[j] = v;
            }
            /* Four blocking swaps before the gate trusts the estimate. */
            g_period = g_hn >= 4 ? sorted[n / 2] : 0;
        }
    }
    g_last_ret = ret_ns;
    g_last_anchor = ret_ns;
    g_prev_blocked = 1;
    g_gated = 0;
}

void ez2_late_stats(unsigned *presented, unsigned *skipped, unsigned *missed)
{
    if (presented) *presented = g_presented;
    if (skipped)   *skipped   = g_skipped;
    if (missed)    *missed    = g_missed;
    g_presented = g_skipped = g_missed = 0;
}
