/* THE PICTURE'S STEPS UNDER THE LATE PRESENT (platform/common/ezlate.c):
 * a simulated screen and a thread the system wakes late. The time the
 * picture shows must step as the screen does, whatever the wake-up, and the
 * grid that sees to it must not cost a frame.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <SDL3/SDL.h>

static double T;                                /* the simulated time, ms */
static Uint64 sim_ns(void) { return (Uint64)(T * 1e6); }
#define SDL_GetTicksNS sim_ns
#include "../platform/common/ezlate.c"

static double g_reported;
int    ezVsyncActive(void) { return 1; }
double ezDisplayRefreshHz(void) { return g_reported; }

static uint32_t g_seed;
static double rnd(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return ((g_seed >> 8) + 0.5) / 16777216.0;
}
static double late(double mean) { return -mean * log(rnd()); }

typedef struct { double sd, worst; int frames, repeats; double hz; int pct; } Res;

/* `blip`: how many returns in one come 1-3 ms late. `spike`: how many frames
 * in one take 20 ms to draw. `block` 0: a driver that only queues. */
static Res run(double hz, double reported, double jitter, double blip,
               double spike, int block)
{
    /* a drawing pass: 3 ms, less on a refresh too short to hold it */
    double per = 1000.0 / hz, draw = per > 10.0 ? 3.0 : 1.0, end, last_d = 0.0, last_v = 0.0, sum = 0.0;
    Res r = {0};
    int n = 0;

    g_seed = 7;
    g_reported = reported;
    ezSetLatePresent(0);
    ezSetLatePresent(1);
    T = 1000.0;
    end = T + 60000.0;
    while (T < end) {
        if (ez2_late_due(sim_ns())) {
            double shown, call, vb, ret, step, want;

            T += 0.1 + late(0.1);
            shown = T + ezPresentEtaMs();
            T += draw * (0.8 + 0.4 * rnd()) + (rnd() < spike ? 20.0 : 0.0);
            ez2_late_gate(sim_ns());
            call = T;
            vb = ceil((call + 0.3) / per) * per;
            ret = !block ? call + 0.2
                         : vb + late(jitter) + (rnd() < blip ? 1.0 + 2.0 * rnd() : 0.0);
            T = ret;
            ez2_late_swapped((uint64_t)(call * 1e6), (uint64_t)(ret * 1e6));
            if (T > 6000.0) {                   /* settled */
                if (last_v > 0.0) {
                    want = vb - last_v;
                    step = fabs(shown - last_d - want);
                    sum += step * step;
                    if (step > r.worst)
                        r.worst = step;
                    if (want > per * 1.5)
                        r.repeats++;
                    n++;
                }
                last_v = vb;
                last_d = shown;
            }
        }
        T += 1.0 + rnd();
    }
    r.frames = n;
    r.sd = sqrt(sum / (n ? n : 1));
    ez2_late_screen(&r.hz, &r.pct);
    return r;
}

static int g_bad;
static void check(int ok, const char *what, Res r)
{
    printf("%s: %s (sd %.3f ms, worst %.2f, %d frames, %d repeats, %.2f Hz, %d%%)\n",
           ok ? "ok" : "FAIL", what, r.sd, r.worst, r.frames, r.repeats, r.hz, r.pct);
    g_bad |= !ok;
}

int main(void)
{
    static const double hz[] = { 59.91, 59.94, 60.0, 60.1, 75.0, 143.9 };
    Res r;
    size_t i;

    for (i = 0; i < sizeof hz / sizeof hz[0]; i++) {
        r = run(hz[i], floor(hz[i] + 0.5), 0.195, 0.0, 0.0, 1);
        check(r.sd < 0.08 && r.worst < 0.3 && r.repeats == 0 && r.pct > 50 &&
              fabs(r.hz - hz[i]) < 0.1, "even steps under a cabinet's jitter", r);
    }
    r = run(59.91, 60.0, 0.195, 0.01, 0.0, 1);
    check(r.sd < 0.1 && r.worst < 0.4, "a late wake-up now and then", r);
    /* a frame that takes too long is shown a refresh late, off by that
     * refresh twice, and the grid is not moved by it */
    r = run(59.91, 60.0, 0.195, 0.0, 0.005, 1);
    check(r.repeats > 5 && r.repeats < 40 && r.worst < 34.0 &&
          fabs(r.hz - 59.91) < 0.1, "long frames cost themselves only", r);
    r = run(59.91, 60.0, 0.195, 0.0, 0.0, 0);
    check(r.pct == 0 && r.hz == 0.0 && r.frames > 3200, "a driver that queues: no grid, no lost frame", r);
    return g_bad;
}
