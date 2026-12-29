/* A gentle three-band compressor. See mbcomp.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The Butterworth sections are Robert Bristow-Johnson's Audio EQ Cookbook
 * low- and high-pass at Q = 1/sqrt(2); two in series are the Linkwitz-Riley
 * 24 dB/oct crossover.
 */
#include "mbcomp.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Silence decays the filter state toward the denormal range, where x86
 * arithmetic crawls; this much is 360 dB under full scale and stops it. */
#define ANTI_DENORMAL 1e-18

/* THE PRESETS, as levels of the raw voice sum (the scale ez2render
 * --loudness reads: the game's charts sit at -5.4 LUFS there with peaks
 * near +10 dBFS). The makeup brings a levelled song back to the loudness it
 * had going in, so turning the compressor on changes how a song moves, not
 * how loud it is. CALIBRATED (2026-10-07) on 240 charts - 100 EZ2, 70 DJM,
 * 70 BM3, each first levelled to the game's -5.4 LUFS as the port plays them
 * (`ez2render --loudness --gain G --comp P`):
 *
 *            loudness lost    loudness range (EBU 3342), median
 *     off         -             4.95 LU
 *     light   -0.77 dB          4.38 LU    (p10..p90 of the loss: -0.97..-0.60)
 *     firm    -2.41 dB          3.57 LU    (-2.78..-2.07)
 *
 * The three banks lose the same to within 0.2 dB, so one makeup per preset
 * holds for all of them; after it the levelled songs still sit within
 * ~0.4 dB (light) / ~0.7 dB (firm) of each other. PUNCH and HEAVY the same way
 * (2026-12-29) on 32 charts of 20 songs, as they come: -2.1 and -8.5 dB, their
 * range from 6.8 LU to 5.2 and 3.4 (firm: 5.1). */
static const struct {
    ez2_comp_band band[EZ2_COMP_BANDS];
    double makeup_db;
} kPreset[EZ2_COMP_PRESETS] = {
    /* off */
    { { { 0, 1, 0, 1, 1 }, { 0, 1, 0, 1, 1 }, { 0, 1, 0, 1, 1 } }, 0.0 },
    /* light: 2:1 over a wide knee, slow enough to leave a hit's body */
    { { { -4.0, 2.0, 12.0, 20.0, 250.0 },
        { -6.0, 2.0, 12.0, 10.0, 180.0 },
        { -9.0, 2.0, 12.0,  5.0, 120.0 } }, 0.8 },
    /* firm: 3:1, lower and quicker */
    { { { -8.0, 3.0, 10.0, 12.0, 200.0 },
        { -10.0, 3.0, 10.0, 6.0, 140.0 },
        { -13.0, 3.0, 10.0, 3.0, 100.0 } }, 2.4 },
    /* punch: the attack longer than a drum's */
    { { { -10.0, 3.5, 8.0, 35.0, 130.0 },
        { -12.0, 3.5, 8.0, 25.0, 100.0 },
        { -15.0, 3.5, 8.0, 15.0, 70.0 } }, 2.1 },
    /* heavy: 5:1 from far down */
    { { { -16.0, 5.0, 10.0, 8.0, 260.0 },
        { -18.0, 5.0, 10.0, 4.0, 180.0 },
        { -21.0, 5.0, 10.0, 2.0, 120.0 } }, 8.5 },
};

int ez2_comp_preset(int preset, ez2_comp_band band[EZ2_COMP_BANDS],
                    double *makeup_db)
{
    if (preset <= EZ2_COMP_OFF || preset >= EZ2_COMP_PRESETS)
        return 0;
    if (band)
        memcpy(band, kPreset[preset].band, sizeof kPreset[preset].band);
    if (makeup_db)
        *makeup_db = kPreset[preset].makeup_db;
    return 1;
}

double ez2_comp_curve(const ez2_comp_band *b, double x_db)
{
    double over = x_db - b->threshold_db, slope = 1.0 / b->ratio - 1.0;
    double w = b->knee_db;

    if (2.0 * over < -w)
        return 0.0;
    if (2.0 * over <= w && w > 0.0) {
        double t = over + w / 2.0;
        return slope * t * t / (2.0 * w);
    }
    return slope * over;
}

static void butter(ez2_biquad *f, double rate, double hz, int high)
{
    double w = 2.0 * M_PI * hz / rate, cs = cos(w), sn = sin(w);
    double alpha = sn / (2.0 * 0.70710678118654752), a0 = 1.0 + alpha;

    if (high) {
        f->b0 = (1.0 + cs) / 2.0 / a0;
        f->b1 = -(1.0 + cs) / a0;
    } else {
        f->b0 = (1.0 - cs) / 2.0 / a0;
        f->b1 = (1.0 - cs) / a0;
    }
    f->b2 = f->b0;
    f->a1 = -2.0 * cs / a0;
    f->a2 = (1.0 - alpha) / a0;
}

void ez2_lr4_init(ez2_lr4 *f, double rate, double hz, int high)
{
    memset(f, 0, sizeof *f);
    butter(&f->c, rate, hz, high);
}

/* Transposed Direct Form II, through both sections. */
double ez2_lr4_run(ez2_lr4 *f, int ch, double x)
{
    const ez2_biquad *c = &f->c;
    int s;

    for (s = 0; s < 2; s++) {
        double *z = f->z[s][ch], y = c->b0 * x + z[0];

        z[0] = c->b1 * x - c->a1 * y + z[1];
        z[1] = c->b2 * x - c->a2 * y;
        x = y;
    }
    return x;
}

void ez2_mbcomp_init(ez2_mbcomp *m, double rate, int preset)
{
    double makeup_db = 0.0;
    int b;

    memset(m, 0, sizeof *m);
    m->rate = rate;
    if (rate <= 0.0 || !ez2_comp_preset(preset, m->band, &makeup_db)) {
        m->preset = EZ2_COMP_OFF;
        return;
    }
    m->preset = preset;
    ez2_lr4_init(&m->lp1, rate, EZ2_COMP_SPLIT_LOW, 0);
    ez2_lr4_init(&m->hp1, rate, EZ2_COMP_SPLIT_LOW, 1);
    ez2_lr4_init(&m->lp2, rate, EZ2_COMP_SPLIT_HIGH, 0);
    ez2_lr4_init(&m->hp2, rate, EZ2_COMP_SPLIT_HIGH, 1);
    ez2_lr4_init(&m->aplp, rate, EZ2_COMP_SPLIT_HIGH, 0);
    ez2_lr4_init(&m->aphp, rate, EZ2_COMP_SPLIT_HIGH, 1);
    for (b = 0; b < EZ2_COMP_BANDS; b++) {
        m->att[b] = exp(-1000.0 / (m->band[b].attack_ms * rate));
        m->rel[b] = exp(-1000.0 / (m->band[b].release_ms * rate));
    }
    m->makeup = pow(10.0, makeup_db / 20.0);
}

void ez2_mbcomp_process(ez2_mbcomp *m, float *lr, int frames)
{
    int i, ch, b;

    if (!m || m->preset == EZ2_COMP_OFF)
        return;
    for (i = 0; i < frames; i++) {
        double band[EZ2_COMP_BANDS][2], out[2] = { 0.0, 0.0 };

        for (ch = 0; ch < 2; ch++) {
            double x = lr[i * 2 + ch] + ANTI_DENORMAL, lo, rest;

            lo   = ez2_lr4_run(&m->lp1, ch, x);
            rest = ez2_lr4_run(&m->hp1, ch, x);
            /* the low band through the upper split's pair too, so its phase
             * matches what the mid and high bands went through */
            band[0][ch] = ez2_lr4_run(&m->aplp, ch, lo) + ez2_lr4_run(&m->aphp, ch, lo);
            band[1][ch] = ez2_lr4_run(&m->lp2, ch, rest);
            band[2][ch] = ez2_lr4_run(&m->hp2, ch, rest);
        }
        for (b = 0; b < EZ2_COMP_BANDS; b++) {
            double pk = fabs(band[b][0]) > fabs(band[b][1]) ? fabs(band[b][0])
                                                            : fabs(band[b][1]);
            double gc = ez2_comp_curve(&m->band[b],
                                       20.0 * log10(pk > 1e-6 ? pk : 1e-6));
            double y = m->gr_db[b], a = gc < y ? m->att[b] : m->rel[b], g;

            y = a * y + (1.0 - a) * gc;
            m->gr_db[b] = y;
            g = pow(10.0, y / 20.0);
            if (m->least_db && y < m->least_db[b])
                m->least_db[b] = y;
            out[0] += band[b][0] * g;
            out[1] += band[b][1] * g;
        }
        lr[i * 2]     = (float)(out[0] * m->makeup);
        lr[i * 2 + 1] = (float)(out[1] * m->makeup);
    }
}
