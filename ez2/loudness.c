/* A loudness meter. See loudness.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The K-weighting for an arbitrary rate is the bilinear transform of the
 * filters BS.1770 tabulates at 48 kHz, with the prototype constants
 * libebur128 derived from that table (its ebur128_init_filter); at 48 kHz
 * they give the table back to ~1e-9 (tests/test_loudness.c checks it).
 */
#include "loudness.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* BS.1770's offset: the K-weighting lifts 1 kHz by 0.691 dB, and the scale
 * is set so that 1 kHz reads its own level. */
#define LUFS_OFFSET   (-0.691)
#define GATE_ABSOLUTE (-70.0)
#define GATE_RELATIVE (-10.0)
#define SUBS_PER_BLOCK 4        /* 400 ms of 100 ms steps */

void ez2_loud_kweight(double rate, double shelf[5], double highpass[5])
{
    /* stage 1: the head's acoustic effect, a high shelf */
    double f0 = 1681.974450955533, g = 3.999843853973347;
    double q = 0.7071752369554196;
    double k = tan(M_PI * f0 / rate);
    double vh = pow(10.0, g / 20.0);
    double vb = pow(vh, 0.4996667741545416);
    double a0 = 1.0 + k / q + k * k;

    shelf[0] = (vh + vb * k / q + k * k) / a0;
    shelf[1] = 2.0 * (k * k - vh) / a0;
    shelf[2] = (vh - vb * k / q + k * k) / a0;
    shelf[3] = 2.0 * (k * k - 1.0) / a0;
    shelf[4] = (1.0 - k / q + k * k) / a0;

    /* stage 2: the RLB high-pass. Its numerator is 1 -2 1 unnormalised, as
     * the recommendation's table prints it. */
    f0 = 38.13547087602444;
    q = 0.5003270373238773;
    k = tan(M_PI * f0 / rate);
    a0 = 1.0 + k / q + k * k;
    highpass[0] = 1.0;
    highpass[1] = -2.0;
    highpass[2] = 1.0;
    highpass[3] = 2.0 * (k * k - 1.0) / a0;
    highpass[4] = (1.0 - k / q + k * k) / a0;
}

int ez2_loud_init(ez2_loud *m, double rate)
{
    if (!m)
        return -1;
    memset(m, 0, sizeof *m);
    /* the high shelf's corner must sit under Nyquist */
    if (!(rate >= 8000.0))
        return -1;
    m->rate = rate;
    ez2_loud_kweight(rate, m->s1, m->s2);
    m->sub_frames = (size_t)(rate * 0.1 + 0.5);
    return 0;
}

void ez2_loud_free(ez2_loud *m)
{
    if (!m)
        return;
    free(m->subs);
    m->subs = 0;
    m->nsub = m->capsub = 0;
}

/* Transposed Direct Form II, one sample. */
static double stage(const double c[5], double z[2], double x)
{
    double y = c[0] * x + z[0];

    z[0] = c[1] * x - c[3] * y + z[1];
    z[1] = c[2] * x - c[4] * y;
    return y;
}

int ez2_loud_add(ez2_loud *m, const float *lr, size_t frames)
{
    size_t f;
    int ch;

    if (!m || !lr || m->sub_frames == 0)
        return -1;
    for (f = 0; f < frames; f++) {
        double sq = 0.0;

        for (ch = 0; ch < 2; ch++) {
            double x = lr[f * 2 + ch], a = fabs(x), y;

            if (a > m->peak)
                m->peak = a;
            y = stage(m->s1, m->z[0][ch], x);
            y = stage(m->s2, m->z[1][ch], y);
            sq += y * y;
        }
        m->sub_sum += sq;
        m->frames++;
        if (++m->sub_fill < m->sub_frames)
            continue;
        if (m->nsub == m->capsub) {
            size_t cap = m->capsub ? m->capsub * 2 : 4096;
            double *grown = (double *)realloc(m->subs, cap * sizeof *grown);

            if (!grown)
                return -1;
            m->subs = grown;
            m->capsub = cap;
        }
        m->subs[m->nsub++] = m->sub_sum / (double)m->sub_frames;
        m->sub_sum = 0.0;
        m->sub_fill = 0;
    }
    return 0;
}

static double to_lufs(double mean_square)
{
    return mean_square > 0.0 ? LUFS_OFFSET + 10.0 * log10(mean_square)
                             : EZ2_LOUD_SILENT;
}

/* Block j's mean square: the four sub-blocks from j. */
static double block(const ez2_loud *m, size_t j)
{
    return (m->subs[j] + m->subs[j + 1] + m->subs[j + 2] + m->subs[j + 3]) /
           SUBS_PER_BLOCK;
}

double ez2_loud_integrated(const ez2_loud *m)
{
    size_t j, nblock, n = 0;
    double sum = 0.0, gate;

    if (!m || m->nsub < SUBS_PER_BLOCK)
        return EZ2_LOUD_SILENT;
    nblock = m->nsub - SUBS_PER_BLOCK + 1;

    /* the absolute gate, and the mean of what passes it */
    for (j = 0; j < nblock; j++) {
        double b = block(m, j);

        if (to_lufs(b) > GATE_ABSOLUTE) {
            sum += b;
            n++;
        }
    }
    if (n == 0)
        return EZ2_LOUD_SILENT;

    /* the relative gate, 10 LU under that mean */
    gate = to_lufs(sum / (double)n) + GATE_RELATIVE;
    sum = 0.0;
    n = 0;
    for (j = 0; j < nblock; j++) {
        double b = block(m, j), l = to_lufs(b);

        if (l > GATE_ABSOLUTE && l > gate) {
            sum += b;
            n++;
        }
    }
    return n ? to_lufs(sum / (double)n) : EZ2_LOUD_SILENT;
}

double ez2_loud_peak_db(const ez2_loud *m)
{
    if (!m || m->peak <= 0.0)
        return EZ2_LOUD_SILENT;
    return 20.0 * log10(m->peak);
}
