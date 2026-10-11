/* Frame, clock and audio-call statistics. See ../ez2/framestats.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Synthetic present streams with known answers: a clean 60 Hz screen whose
 * swaps block, the same with missed refreshes, a driver whose swaps only
 * queue (the cabinet's AMD before hard sync), and the helpers on their own.
 */
#include "../ez2/framestats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int near(double a, double b, double tol)
{
    return fabs(a - b) <= tol;
}

#define N 600

int main(void)
{
    static double iv[N], sw[N], wk[N];
    ez2_frame_summary s;
    char what[160];
    int i;

    /* --- a clean 60 Hz screen: every swap blocks most of the refresh --- */
    for (i = 0; i < N; i++) {
        iv[i] = 1000.0 / 59.94;
        wk[i] = 4.0;
        sw[i] = iv[i] - wk[i];
    }
    ez2_frame_summarize(iv, sw, wk, N, 60.0, &s);
    snprintf(what, sizeof what, "clean 59.94 Hz: %.2f fps, spread %.3f", s.fps, s.spread_ms);
    check(s.n == N && near(s.fps, 59.94, 0.01) && s.spread_ms < 1e-6, what);
    check(s.late == 0 && near(s.p99_ms, iv[0], 1e-9) && near(s.worst_ms, iv[0], 1e-9),
          "  ...nothing late, p99 and worst one refresh");
    check(near(s.swap_ms, iv[0] - 4.0, 1e-9) && near(s.work_ms, 4.0, 1e-9),
          "  ...the swap/work split as fed");
    snprintf(what, sizeof what, "  ...every swap blocked, the refresh measured %.3f Hz "
             "where the mode said 60", s.measured_hz);
    check(near(s.blocking, 1.0, 1e-9) && near(s.measured_hz, 59.94, 0.001), what);

    /* --- the same with one refresh in ten repeated --- */
    for (i = 0; i < N; i++)
        iv[i] = (i % 10 == 9) ? 2000.0 / 60.0 : 1000.0 / 60.0;
    for (i = 0; i < N; i++)
        sw[i] = iv[i] - wk[i];
    ez2_frame_summarize(iv, sw, wk, N, 60.0, &s);
    snprintf(what, sizeof what, "a repeat every ten: %d late, worst %.1f, p50 %.1f", s.late,
             s.worst_ms, s.p50_ms);
    check(s.late == N / 10 && near(s.worst_ms, 2000.0 / 60.0, 1e-9) &&
          near(s.p50_ms, 1000.0 / 60.0, 1e-9), what);
    snprintf(what, sizeof what, "  ...the measured refresh ignores them: %.3f Hz", s.measured_hz);
    check(near(s.measured_hz, 60.0, 0.001), what);
    check(s.spread_ms > 4.0, "  ...and the spread says judder");
    ez2_frame_summarize(iv, sw, wk, N, 0.0, &s);
    check(s.late == N / 10, "  ...and with no target given, the same hitches by the median");

    /* --- a menu paced to 60 on a 240 Hz screen: not late every frame --- */
    for (i = 0; i < N; i++)
        iv[i] = (i == 100) ? 40.0 : 1000.0 / 60.0;
    ez2_frame_summarize(iv, 0, 0, N, 0.0, &s);
    snprintf(what, sizeof what, "60 fps on a fast screen, judged by its median: %d hitch", s.late);
    check(s.late == 1, what);

    /* --- a driver whose swap only queues: nothing to measure the screen by */
    for (i = 0; i < N; i++) {
        iv[i] = 1000.0 / 60.0;
        sw[i] = 0.3;
        wk[i] = iv[i] - 0.3;
    }
    ez2_frame_summarize(iv, sw, wk, N, 60.0, &s);
    check(s.blocking == 0.0 && s.measured_hz == 0.0,
          "queued swaps: no blocking, no measured refresh (a queue says nothing "
          "about the screen)");

    /* --- a clock ring: steps only, refresh unknown --- */
    for (i = 0; i < N; i++)
        iv[i] = (i % 2) ? 15.0 : 18.0;
    ez2_frame_summarize(iv, 0, 0, N, 0.0, &s);
    check(near(s.mean_ms, 16.5, 1e-9) && near(s.spread_ms, 1.5, 1e-9) &&
          s.late == 0 && s.swap_ms == 0.0 && s.measured_hz == 0.0,
          "steps alone: mean 16.5, spread 1.5, nothing else claimed");

    /* --- the edges --- */
    iv[0] = 0.0; iv[1] = -3.0; iv[2] = 10.0;
    ez2_frame_summarize(iv, 0, 0, 3, 60.0, &s);
    check(s.n == 1 && near(s.mean_ms, 10.0, 1e-9), "non-positive intervals are skipped");
    ez2_frame_summarize(iv, 0, 0, 0, 60.0, &s);
    check(s.n == 0 && s.fps == 0.0, "nothing in, nothing out");

    /* --- the helpers --- */
    {
        double v[10] = { 9, 1, 8, 2, 7, 3, 6, 4, 5, 10 };
        int bins[4], top;

        check(ez2_quantile(v, 10, 0.5) == 5.0 && ez2_quantile(v, 10, 0.99) == 10.0 &&
              ez2_quantile(v, 10, 0.0) == 1.0 && v[0] == 9.0,
              "quantiles by nearest rank, the input untouched");
        top = ez2_histogram(v, 10, 2.0, 3.0, bins, 4);
        check(bins[0] == 4 && bins[1] == 3 && bins[2] == 3 && bins[3] == 0 && top == 4,
              "a histogram: below the first edge counts in the first bucket");
        v[0] = 100.0;
        ez2_histogram(v, 10, 2.0, 3.0, bins, 4);
        check(bins[3] == 1, "  ...and past the last in the last");
    }

    /* --- a whole song's accumulator --- */
    {
        ez2_frame_acc a;

        ez2_frame_acc_init(&a, 1000.0 / 60.0);
        for (i = 0; i < 6000; i++) {
            double d = 1000.0 / 60.0;

            if (i == 1000) d = 33.4;
            if (i == 2500) d = 50.0;
            if (i == 4000) d = 20.0;          /* late-ish, not a hitch */
            if (i == 5000) d = 26.0;
            ez2_frame_acc_add(&a, d, i * 1000.0 / 60.0);
        }
        snprintf(what, sizeof what, "a song: %d frames, %d hitches", a.n, a.hitches);
        check(a.n == 6000 && a.hitches == 3, what);
        check(a.ntop == EZ2_ACC_WORST && a.top_ms[0] == 50.0 && a.top_ms[1] == 33.4 &&
              a.top_ms[2] == 26.0 && a.top_ms[3] == 20.0 &&
              near(a.top_at[0], 2500 * 1000.0 / 60.0, 1e-6),
              "  ...the worst four kept, worst first, with when they happened");
        check(near(ez2_frame_acc_mean(&a), 1000.0 / 60.0, 0.02) &&
              ez2_frame_acc_spread(&a) > 0.0 && a.worst_ms == 50.0,
              "  ...mean, spread and worst");
        ez2_frame_acc_add(&a, 0.0, 0.0);
        check(a.n == 6000, "  ...a non-positive interval is ignored");
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
