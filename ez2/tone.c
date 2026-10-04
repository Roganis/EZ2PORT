/* The effector's tone shelves. See tone.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The shelf formulae are 2EZConfig's (audio-eq/biquad.c), which are the
 * bilinear first-order shelves and Robert Bristow-Johnson's Audio EQ Cookbook
 * second-order ones at Q = 0.707.
 */
#include "tone.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 2EZConfig's anchors and range (mixer_hook.cpp). */
#define FADER_MAX      65535.0
#define BASS_ANCHOR    19065.0
#define TREBLE_ANCHOR  43690.0
#define SHELF_RANGE_DB 12.0

/* How fast a press moves the shelves, and how often the coefficients are
 * worked out again while they move: 200 dB/s is a boost in ~20 ms, and a
 * 32-frame step is under a millisecond. */
#define GLIDE_DB_PER_S 200.0
#define GLIDE_FRAMES   32

static double map_db(unsigned value, double anchor)
{
    double v = (double)value;

    if (v <= anchor)
        return -SHELF_RANGE_DB * (1.0 - v / anchor);
    return SHELF_RANGE_DB * (v - anchor) / (FADER_MAX - anchor);
}

double ez2_tone_bass_db(unsigned value)
{
    return map_db(value, BASS_ANCHOR);
}

double ez2_tone_treble_db(unsigned value)
{
    return map_db(value, TREBLE_ANCHOR);
}

void ez2_tone_boosts(int bass_on, int treble_on, double gain,
                     double *bass_db, double *treble_db)
{
    if (gain < 0.0) gain = 0.0;
    if (gain > 3.0) gain = 3.0;
    if (bass_db)
        *bass_db = bass_on ? ez2_tone_bass_db(EZ2_TONE_BASS_ON) * gain : 0.0;
    if (treble_db)
        *treble_db = treble_on ? ez2_tone_treble_db(EZ2_TONE_TREBLE_ON) * gain : 0.0;
}

void ez2_shelf_low(ez2_biquad *f, double rate, double hz, double db, int steep)
{
    if (!steep) {
        double sa = sqrt(pow(10.0, db / 20.0));
        double k = tan(M_PI * hz / rate);
        double n = 1.0 / (1.0 + k / sa);

        f->b0 = (1.0 + k * sa) * n;
        f->b1 = (k * sa - 1.0) * n;
        f->b2 = 0.0;
        f->a1 = (k / sa - 1.0) * n;
        f->a2 = 0.0;
    } else {
        double a = pow(10.0, db / 40.0);
        double w0 = 2.0 * M_PI * hz / rate;
        double c = cos(w0);
        double al2 = 2.0 * sqrt(a) * (sin(w0) / (2.0 * 0.707));
        double n = 1.0 / ((a + 1.0) + (a - 1.0) * c + al2);

        f->b0 = a * ((a + 1.0) - (a - 1.0) * c + al2) * n;
        f->b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * c) * n;
        f->b2 = a * ((a + 1.0) - (a - 1.0) * c - al2) * n;
        f->a1 = -2.0 * ((a - 1.0) + (a + 1.0) * c) * n;
        f->a2 = ((a + 1.0) + (a - 1.0) * c - al2) * n;
    }
}

void ez2_shelf_high(ez2_biquad *f, double rate, double hz, double db, int steep)
{
    if (!steep) {
        double sa = sqrt(pow(10.0, db / 20.0));
        double k = tan(M_PI * hz / rate);
        double n = 1.0 / (1.0 / sa + k);

        f->b0 = (sa + k) * n;
        f->b1 = (k - sa) * n;
        f->b2 = 0.0;
        f->a1 = (k - 1.0 / sa) * n;
        f->a2 = 0.0;
    } else {
        double a = pow(10.0, db / 40.0);
        double w0 = 2.0 * M_PI * hz / rate;
        double c = cos(w0);
        double al2 = 2.0 * sqrt(a) * (sin(w0) / (2.0 * 0.707));
        double n = 1.0 / ((a + 1.0) - (a - 1.0) * c + al2);

        f->b0 = a * ((a + 1.0) + (a - 1.0) * c + al2) * n;
        f->b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * c) * n;
        f->b2 = a * ((a + 1.0) + (a - 1.0) * c - al2) * n;
        f->a1 = 2.0 * ((a - 1.0) - (a + 1.0) * c) * n;
        f->a2 = ((a + 1.0) - (a - 1.0) * c - al2) * n;
    }
}

void ez2_tone_init(ez2_tone *t, double rate, int steep)
{
    memset(t, 0, sizeof *t);
    t->rate = rate > 0.0 ? rate : 44100.0;
    t->steep = steep ? 1 : 0;
}

void ez2_tone_set(ez2_tone *t, double bass_db, double treble_db)
{
    t->bass_to = bass_db;
    t->treble_to = treble_db;
}

static double glide(double now, double to, double step)
{
    if (now < to)
        return now + step < to ? now + step : to;
    return now - step > to ? now - step : to;
}

static double run(const ez2_biquad *f, double *z, double in)
{
    double out = f->b0 * in + z[0];

    z[0] = f->b1 * in - f->a1 * out + z[1];
    z[1] = f->b2 * in - f->a2 * out;
    return out;
}

void ez2_tone_process(ez2_tone *t, float *lr, int frames)
{
    while (frames > 0) {
        int n = frames, i;
        int moving = t->bass_db != t->bass_to || t->treble_db != t->treble_to;

        if (!t->live && !moving && t->bass_db == 0.0 && t->treble_db == 0.0)
            return;                                  /* flat: out of the chain */
        if (moving || !t->live) {
            double step;

            if (n > GLIDE_FRAMES)
                n = GLIDE_FRAMES;
            step = GLIDE_DB_PER_S * (double)n / t->rate;
            t->bass_db = glide(t->bass_db, t->bass_to, step);
            t->treble_db = glide(t->treble_db, t->treble_to, step);
            ez2_shelf_low(&t->bass, t->rate, EZ2_TONE_BASS_HZ, t->bass_db, t->steep);
            ez2_shelf_high(&t->treble, t->rate, EZ2_TONE_TREBLE_HZ, t->treble_db, t->steep);
            t->live = 1;
        }
        for (i = 0; i < n; i++) {
            /* A band at 0 dB is unity and runs anyway, so its memory is
             * never stale when it moves again. */
            double l = lr[i * 2], r = lr[i * 2 + 1];

            l = run(&t->bass, t->z[0][0], l);
            r = run(&t->bass, t->z[0][1], r);
            l = run(&t->treble, t->z[1][0], l);
            r = run(&t->treble, t->z[1][1], r);
            lr[i * 2] = (float)l;
            lr[i * 2 + 1] = (float)r;
        }
        lr += n * 2;
        frames -= n;
        /* Landed on flat: the shelves are unity now, so they leave the
         * chain and their memory goes with them. */
        if (t->bass_db == 0.0 && t->treble_db == 0.0 &&
            t->bass_to == 0.0 && t->treble_to == 0.0) {
            memset(t->z, 0, sizeof t->z);
            t->live = 0;
        }
    }
}
