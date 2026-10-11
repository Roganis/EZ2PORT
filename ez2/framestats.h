/* Frame, clock and audio-call statistics - the arithmetic behind the
 * test menu's BENCHMARK & TROUBLESHOOT tools (BENCHMARK-ROADMAP.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The platform keeps rings of raw samples (platform.h: ezFrameHistory,
 * ezClockHistory, ezAudioStats) and nothing else; every figure a tool shows
 * or a report saves is worked out HERE, from those samples, so the page and
 * the file cannot disagree and the arithmetic is tested without a window.
 *
 * A FRAME SAMPLE is one PRESENT - a picture the screen was given:
 *
 *     interval   the time from the previous present's return to this one's
 *                (what the eye sees: one refresh is smooth, two is a repeat)
 *     swap       how long the swap itself took (the vsync wait, the GPU
 *                finishing - hard sync's glFinish is inside it)
 *     work       the time before the swap: the game's own update and draw
 *
 * so interval = work + swap, and the split says which of the two is the
 * budget. A swap that took 2 ms or more BLOCKED - it came back on a vblank -
 * and while most swaps block, the intervals between them measure the
 * screen's real refresh, whatever the display mode claims.
 */
#ifndef EZ2_FRAMESTATS_H
#define EZ2_FRAMESTATS_H

#ifdef __cplusplus
extern "C" {
#endif

/* A swap that took this long came back on a vblank (ezlate.c's rule). */
#define EZ2_SWAP_BLOCKED_MS 2.0

typedef struct ez2_frame_summary {
    int    n;               /* samples summarised */
    double fps;             /* 1000 / mean interval */
    double mean_ms, p50_ms, p99_ms, worst_ms, best_ms;
    double spread_ms;       /* standard deviation of the interval: judder */
    double swap_ms, work_ms;   /* means; 0 when not given */
    /* HITCHES: intervals of more than one and a half of the EXPECTED one -
     * the target refresh when the caller gives it (a loop that aims at the
     * screen: one over 1.5 refreshes showed the same picture again), else
     * the stream's own median (a menu paced to 60 on a 240 Hz screen is not
     * late every frame; one that took twice its usual time is a hitch). */
    int    late;
    /* The share of swaps that blocked (0..1), and the refresh measured from
     * their intervals - 0 unless at least half of the swaps blocked, since a
     * swap that only queues says nothing about the screen. */
    double blocking;
    double measured_hz;
} ez2_frame_summary;

/* `interval` is required; `swap` and `work` may be null (a clock ring has
 * only steps). `refresh_hz` is the interval the loop aims at, <= 0 to judge
 * hitches against the median. Samples are in milliseconds, oldest first;
 * non-positive intervals are skipped. */
void ez2_frame_summarize(const double *interval, const double *swap,
                         const double *work, int n, double refresh_hz,
                         ez2_frame_summary *out);

/* A WHOLE SONG'S FRAMES, accumulated as they come - longer than any history
 * holds - for the one line play writes to the log per song (the cabinet's
 * "sometimes the motion is not smooth": which songs, and when). `expect_ms`
 * is the refresh interval; an interval over 1.5 of it is a hitch, 0 counts
 * none. The worst EZ2_ACC_WORST intervals are kept with the song time they
 * happened at. */
#define EZ2_ACC_WORST 4

typedef struct ez2_frame_acc {
    int    n, hitches;
    double sum, sq, best_ms, worst_ms, expect_ms;
    double top_ms[EZ2_ACC_WORST], top_at[EZ2_ACC_WORST];   /* worst first */
    int    ntop;
} ez2_frame_acc;

void   ez2_frame_acc_init(ez2_frame_acc *a, double expect_ms);
void   ez2_frame_acc_add(ez2_frame_acc *a, double interval_ms, double at_ms);
double ez2_frame_acc_mean(const ez2_frame_acc *a);
double ez2_frame_acc_spread(const ez2_frame_acc *a);

/* The q-quantile (0..1) of `n` values, nearest-rank, without changing
 * them; 0 for n <= 0. */
double ez2_quantile(const double *v, int n, double q);

/* A histogram of `n` values into `bins` buckets of `width` from `lo`; the
 * last bucket takes everything at or above its start, the first everything
 * below `lo`. Returns the largest bucket's count. */
int ez2_histogram(const double *v, int n, double lo, double width, int *bins,
                  int nbins);

#ifdef __cplusplus
}
#endif

#endif
