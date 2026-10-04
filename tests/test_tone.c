/* The effector's tone shelves. See ../ez2/tone.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/tone.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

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

/* |H(e^jw)| in dB at `hz`. */
static double response_db(const ez2_biquad *f, double rate, double hz)
{
    double w = 2.0 * M_PI * hz / rate;
    double nr = f->b0 + f->b1 * cos(w) + f->b2 * cos(2 * w);
    double ni = -f->b1 * sin(w) - f->b2 * sin(2 * w);
    double dr = 1.0 + f->a1 * cos(w) + f->a2 * cos(2 * w);
    double di = -f->a1 * sin(w) - f->a2 * sin(2 * w);

    return 10.0 * log10((nr * nr + ni * ni) / (dr * dr + di * di));
}

/* A sine through the tone after it has settled; returns the output's peak
 * over the input's, in dB. */
static double sine_gain_db(ez2_tone *t, double hz)
{
    static float buf[44100 * 2];
    int i, n = 44100;
    double peak = 0.0;

    for (i = 0; i < n; i++)
        buf[i * 2] = buf[i * 2 + 1] = (float)(0.25 * sin(2 * M_PI * hz * i / 44100.0));
    ez2_tone_process(t, buf, n);
    for (i = n / 2; i < n; i++)
        if (fabs(buf[i * 2]) > peak)
            peak = fabs(buf[i * 2]);
    return 20.0 * log10(peak / 0.25);
}

int main(void)
{
    double b, t;
    int steep;

    /* 2EZConfig's mapping, at this game's levels. */
    check(near(ez2_tone_bass_db(EZ2_TONE_BASS_ON), 3.924, 0.001),
          "bass on (0x85d4) is +3.92 dB, as 2EZConfig plays it");
    check(near(ez2_tone_treble_db(EZ2_TONE_TREBLE_ON), 3.362, 0.001),
          "treble on (0xc293) is +3.36 dB");
    check(near(ez2_tone_treble_db(EZ2_TONE_TREBLE_OFF), 0.0, 1e-9),
          "treble off (0xaaaa) is 2EZConfig's own 0 dB");
    check(near(ez2_tone_bass_db(EZ2_TONE_BASS_OFF), 0.975, 0.001),
          "bass off (0x5938) is +0.98 dB under 2EZConfig - why the port anchors off itself");
    check(near(ez2_tone_bass_db(0), -12.0, 1e-9) && near(ez2_tone_bass_db(65535), 12.0, 1e-9),
          "the fader's ends are -12 and +12 dB");

    ez2_tone_boosts(0, 0, 1.0, &b, &t);
    check(b == 0.0 && t == 0.0, "both off is exactly flat");
    ez2_tone_boosts(1, 1, 2.0, &b, &t);
    check(near(b, 7.848, 0.002) && near(t, 6.724, 0.002), "the gain multiplies the boost");
    ez2_tone_boosts(1, 1, 9.0, &b, &t);
    check(near(b, 3.0 * 3.924, 0.003), "the gain is clamped at 3x");
    ez2_tone_boosts(1, 1, 0.0, &b, &t);
    check(b == 0.0 && t == 0.0, "a gain of 0 silences the boosts");

    /* The shelves are shelves, both orders. */
    for (steep = 0; steep < 2; steep++) {
        ez2_biquad lo, hi;
        char what[128];

        ez2_shelf_low(&lo, 44100.0, EZ2_TONE_BASS_HZ, 6.0, steep);
        ez2_shelf_high(&hi, 44100.0, EZ2_TONE_TREBLE_HZ, 6.0, steep);
        snprintf(what, sizeof what, "%s low shelf: +6 dB at 20 Hz, ~0 at 10 kHz",
                 steep ? "12 dB/oct" : "6 dB/oct");
        check(near(response_db(&lo, 44100.0, 20.0), 6.0, 0.3) &&
              near(response_db(&lo, 44100.0, 10000.0), 0.0, 0.2), what);
        snprintf(what, sizeof what, "%s high shelf: ~0 at 50 Hz, +6 dB at 20 kHz",
                 steep ? "12 dB/oct" : "6 dB/oct");
        check(near(response_db(&hi, 44100.0, 50.0), 0.0, 0.2) &&
              near(response_db(&hi, 44100.0, 20000.0), 6.0, 0.5), what);
        ez2_shelf_low(&lo, 44100.0, EZ2_TONE_BASS_HZ, 0.0, steep);
        snprintf(what, sizeof what, "%s shelf at 0 dB is unity", steep ? "12 dB/oct" : "6 dB/oct");
        check(near(response_db(&lo, 44100.0, 100.0), 0.0, 1e-9) &&
              near(response_db(&lo, 44100.0, 1000.0), 0.0, 1e-9), what);
    }

    /* The running tone: flat is out of the chain, to the bit. */
    {
        ez2_tone tone;
        float buf[256 * 2], ref[256 * 2];
        int i;

        ez2_tone_init(&tone, 44100.0, 0);
        for (i = 0; i < 512; i++)
            buf[i] = ref[i] = (float)sin(i * 0.37) * 0.5f;
        ez2_tone_process(&tone, buf, 256);
        check(memcmp(buf, ref, sizeof buf) == 0, "flat leaves the mix untouched");

        ez2_tone_boosts(1, 0, 1.0, &b, &t);
        ez2_tone_set(&tone, b, t);
        check(near(sine_gain_db(&tone, 60.0), 3.924, 0.15), "bass boost on: a 60 Hz tone is ~+3.9 dB");
        check(near(sine_gain_db(&tone, 8000.0), 0.0, 0.25), "and an 8 kHz one is untouched");

        ez2_tone_boosts(0, 1, 1.0, &b, &t);
        ez2_tone_set(&tone, b, t);
        check(near(sine_gain_db(&tone, 60.0), 0.0, 0.15), "bass off, treble on: 60 Hz back to flat");
        check(near(sine_gain_db(&tone, 16000.0), 3.362, 0.35), "and 16 kHz is ~+3.4 dB");

        ez2_tone_set(&tone, 0.0, 0.0);
        sine_gain_db(&tone, 440.0);
        check(!tone.live, "back to flat, the shelves leave the chain");
        for (i = 0; i < 512; i++)
            buf[i] = ref[i];
        ez2_tone_process(&tone, buf, 256);
        check(memcmp(buf, ref, sizeof buf) == 0, "and the mix is untouched again");
    }

    /* The glide: a press swells over ~20 ms, it does not jump. */
    {
        ez2_tone tone;
        float buf[32 * 2];

        ez2_tone_init(&tone, 44100.0, 1);
        memset(buf, 0, sizeof buf);
        ez2_tone_set(&tone, 3.924, 0.0);
        ez2_tone_process(&tone, buf, 32);
        check(tone.bass_db > 0.0 && tone.bass_db < 0.5, "one 32-frame step moves the shelf a little");
        {
            static float more[44100 * 2];
            memset(more, 0, sizeof more);
            ez2_tone_process(&tone, more, 1000);   /* ~23 ms */
        }
        check(tone.bass_db == 3.924, "and ~20 ms later it is there");
    }

    if (failures)
        printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
