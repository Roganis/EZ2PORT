/* The loudness meter. See ../ez2/loudness.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The K-weighting against the 48 kHz table in BS.1770-4, and the meter
 * against EBU Tech 3341's minimum-requirement signals 1-5 (stereo 1 kHz
 * sines; each must read -23.0 LUFS, or -33.0 for case 2, within 0.1 LU).
 */
#include "../ez2/loudness.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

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

/* Feed `seconds` of a 1 kHz sine at `dbfs` peak into both channels. The
 * phase carries across calls, as one continuous signal would. */
static void sine(ez2_loud *m, double dbfs, double seconds)
{
    static float buf[4096 * 2];
    static double phase;
    double amp = pow(10.0, dbfs / 20.0), step = 2.0 * M_PI * 1000.0 / m->rate;
    size_t left = (size_t)(seconds * m->rate + 0.5);

    while (left) {
        size_t n = left < 4096 ? left : 4096, i;

        for (i = 0; i < n; i++) {
            float v = (float)(amp * sin(phase));

            buf[i * 2] = buf[i * 2 + 1] = v;
            phase += step;
        }
        phase = fmod(phase, 2.0 * M_PI);
        ez2_loud_add(m, buf, n);
        left -= n;
    }
}

static double measure(double rate, const double *db, const double *sec, int n)
{
    ez2_loud m;
    double l;
    int i;

    ez2_loud_init(&m, rate);
    for (i = 0; i < n; i++)
        sine(&m, db[i], sec[i]);
    l = ez2_loud_integrated(&m);
    ez2_loud_free(&m);
    return l;
}

int main(void)
{
    double s1[5], s2[5], l;
    char what[160];

    /* --- the filter, at the rate the recommendation tabulates --- */
    ez2_loud_kweight(48000.0, s1, s2);
    check(near(s1[0], 1.53512485958697, 1e-8) &&
          near(s1[1], -2.69169618940638, 1e-8) &&
          near(s1[2], 1.19839281085285, 1e-8) &&
          near(s1[3], -1.69065929318241, 1e-8) &&
          near(s1[4], 0.73248077421585, 1e-8),
          "48 kHz shelf is BS.1770's table");
    check(s2[0] == 1.0 && s2[1] == -2.0 && s2[2] == 1.0 &&
          near(s2[3], -1.99004745483398, 1e-8) &&
          near(s2[4], 0.99007225036621, 1e-8),
          "48 kHz high-pass is BS.1770's table");

    /* --- EBU Tech 3341, cases 1-5, at 48 kHz and at the game's 44.1 --- */
    {
        static const double rates[2] = { 48000.0, 44100.0 };
        int r;

        for (r = 0; r < 2; r++) {
            double c1d[] = { -23 }, c1s[] = { 20 };
            double c2d[] = { -33 }, c2s[] = { 20 };
            double c3d[] = { -36, -23, -36 }, c3s[] = { 10, 60, 10 };
            double c4d[] = { -72, -36, -23, -36, -72 };
            double c4s[] = { 10, 10, 60, 10, 10 };
            double c5d[] = { -26, -20, -26 }, c5s[] = { 20, 20.1, 20 };

            l = measure(rates[r], c1d, c1s, 1);
            snprintf(what, sizeof what, "%.0f Hz: 3341 case 1 reads %.2f, -23", rates[r], l);
            check(near(l, -23.0, 0.1), what);
            l = measure(rates[r], c2d, c2s, 1);
            snprintf(what, sizeof what, "%.0f Hz: 3341 case 2 reads %.2f, -33", rates[r], l);
            check(near(l, -33.0, 0.1), what);
            l = measure(rates[r], c3d, c3s, 3);
            snprintf(what, sizeof what, "%.0f Hz: 3341 case 3 (relative gate) reads %.2f, -23",
                     rates[r], l);
            check(near(l, -23.0, 0.1), what);
            l = measure(rates[r], c4d, c4s, 5);
            snprintf(what, sizeof what, "%.0f Hz: 3341 case 4 (both gates) reads %.2f, -23",
                     rates[r], l);
            check(near(l, -23.0, 0.1), what);
            l = measure(rates[r], c5d, c5s, 3);
            snprintf(what, sizeof what, "%.0f Hz: 3341 case 5 reads %.2f, -23", rates[r], l);
            check(near(l, -23.0, 0.1), what);
        }
    }

    /* --- the 22.05 kHz samples the library also carries --- */
    {
        double d[] = { -23 }, s[] = { 20 };

        l = measure(22050.0, d, s, 1);
        snprintf(what, sizeof what, "22050 Hz: -23 dBFS sine reads %.2f", l);
        check(near(l, -23.0, 0.2), what);
    }

    /* --- the edges: silence, too short, a peak over full scale --- */
    {
        ez2_loud m;
        float z[2 * 4410] = { 0 }, over[2] = { 1.5f, -0.25f };
        int i;

        ez2_loud_init(&m, 44100.0);
        for (i = 0; i < 20; i++)
            ez2_loud_add(&m, z, 4410);
        check(ez2_loud_integrated(&m) == EZ2_LOUD_SILENT, "silence is SILENT");
        check(ez2_loud_peak_db(&m) == EZ2_LOUD_SILENT, "silence has no peak");
        ez2_loud_add(&m, over, 1);
        check(near(ez2_loud_peak_db(&m), 20.0 * log10(1.5), 1e-6),
              "a sum past full scale is measured, not clamped");
        ez2_loud_free(&m);

        ez2_loud_init(&m, 44100.0);
        ez2_loud_add(&m, z, 4410);
        check(ez2_loud_integrated(&m) == EZ2_LOUD_SILENT,
              "under one 400 ms block is SILENT");
        ez2_loud_free(&m);
        check(ez2_loud_init(&m, 0.0) == -1, "rate 0 refused");
    }

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
