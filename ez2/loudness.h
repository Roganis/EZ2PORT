/* A loudness meter - ITU-R BS.1770-4 / EBU R128 integrated loudness.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHY THE PORT HAS ONE. The banks it imports (DJMAX, BM3, user charts) were
 * mastered for other engines, and the DJM previews came out ~7.5 dB under the
 * game's own (their generator scales to a PEAK, and a dense mix with a sharp
 * kick peaks early). Levelling is done by MEASURING once and storing the
 * number beside the song (tools/loudness.py writes `<songs root>/loudness.ini`),
 * never by touching a sample: delete the file and every song is as shipped.
 * This is the measurement both halves agree on.
 *
 * THE STANDARD, PLAINLY: the signal goes through the K-weighting (a +4 dB
 * high shelf at ~1.7 kHz, then a ~38 Hz high-pass - two biquads per channel,
 * worked out for any sample rate from the analogue prototypes, so 44.1 kHz
 * and 22.05 kHz charts need no resampling); the mean square of left plus
 * right is taken over 400 ms blocks every 100 ms; blocks under -70 LUFS are
 * dropped (absolute gate), then blocks 10 LU under the mean of the rest
 * (relative gate); what is left, averaged, is the integrated loudness in
 * LUFS. A full-scale 1 kHz sine in both channels reads about +3 LUFS; EBU
 * Tech 3341's -23 dBFS one reads -23.0.
 *
 * Gating is why this and not a plain RMS: a song's quiet intro and its end
 * silence do not drag its figure down, so a song is measured by how loud it
 * is while it plays.
 */
#ifndef EZ2_LOUDNESS_H
#define EZ2_LOUDNESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a meter that heard nothing (or only silence) reports. */
#define EZ2_LOUD_SILENT (-200.0)

typedef struct ez2_loud {
    double rate;
    double s1[5], s2[5];        /* shelf, high-pass: b0 b1 b2 a1 a2 */
    double z[2][2][2];          /* [stage][channel][slot] */
    size_t sub_frames;          /* frames in a 100 ms sub-block */
    size_t sub_fill;            /* frames in the current one */
    double sub_sum;             /* its weighted square sum, L + R */
    double *subs;               /* every finished sub-block's mean square */
    size_t nsub, capsub;
    double peak;                /* the largest |sample| seen, 1.0 = 0 dBFS */
    size_t frames;              /* everything fed */
} ez2_loud;

/* 0 on success, -1 when the rate is unusable or there is no memory. */
int    ez2_loud_init(ez2_loud *m, double rate);
void   ez2_loud_free(ez2_loud *m);

/* `frames` interleaved stereo frames, full scale 1.0. Not clamped: a mix
 * that runs past 1.0 is measured as it is, and its peak says so. Returns 0,
 * or -1 when the block list cannot grow (the meter stays usable; the rest of
 * the signal is then not counted). */
int    ez2_loud_add(ez2_loud *m, const float *lr, size_t frames);

/* The integrated loudness in LUFS, or EZ2_LOUD_SILENT. */
double ez2_loud_integrated(const ez2_loud *m);

/* The sample peak in dBFS (may be above 0), or EZ2_LOUD_SILENT. */
double ez2_loud_peak_db(const ez2_loud *m);

/* The K-weighting's two stages for `rate`, as b0 b1 b2 a1 a2 (a0 = 1) - out
 * of the meter so the test can check them against the 48 kHz table the
 * recommendation prints. */
void   ez2_loud_kweight(double rate, double shelf[5], double highpass[5]);

#ifdef __cplusplus
}
#endif

#endif
