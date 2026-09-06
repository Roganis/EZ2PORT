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
    }
}

int ez2_late_on(void)
{
    return g_on;
}

int ez2_late_gate(uint64_t now_ns)
{
    uint64_t next;

    if (!g_on || !ezVsyncActive() || !g_period || !g_last_ret) {
        g_presented++;
        return 1;
    }
    next = g_last_ret + g_period;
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
    if (g_last_ret && ret_ns > g_last_ret) {
        uint64_t dt = ret_ns - g_last_ret;

        /* A swap that did not block (the window hidden, vsync refused) is
         * under a millisecond and says nothing about the refresh; a stall
         * over a tenth of a second is not a refresh either. */
        /* A GATED SWAP THAT CAME BACK A REFRESH LATE MISSED ITS VBLANK: the
         * margin was too short for this machine's swap. Widen it, half a
         * millisecond a miss, up to eight - the cost is that much more
         * blocking, the alternative is a doubled frame. */
        if (g_gated && g_period && dt > g_period + g_period * 3 / 4) {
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
    g_gated = 0;
}

void ez2_late_stats(unsigned *presented, unsigned *skipped, unsigned *missed)
{
    if (presented) *presented = g_presented;
    if (skipped)   *skipped   = g_skipped;
    if (missed)    *missed    = g_missed;
    g_presented = g_skipped = g_missed = 0;
}
