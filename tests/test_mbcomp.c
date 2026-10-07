/* The three-band compressor. See ../ez2/mbcomp.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/mbcomp.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 44100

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

static float buf[RATE * 2 * 2];

/* `seconds` of a sine at `hz`, `dbfs` peak, both channels, from phase 0. */
static int sine(double hz, double dbfs, double seconds)
{
    int i, n = (int)(seconds * RATE);
    double a = pow(10.0, dbfs / 20.0);

    for (i = 0; i < n; i++)
        buf[i * 2] = buf[i * 2 + 1] = (float)(a * sin(2.0 * M_PI * hz * i / RATE));
    return n;
}

/* RMS of the left channel over [from, to) frames, in dB. */
static double rms_db(int from, int to)
{
    double s = 0.0;
    int i;

    for (i = from; i < to; i++)
        s += (double)buf[i * 2] * buf[i * 2];
    return 10.0 * log10(s / (to - from) + 1e-30);
}

int main(void)
{
    ez2_mbcomp m;
    ez2_comp_band b = { -10.0, 2.0, 12.0, 10.0, 100.0 };
    char what[160];
    int n, i;

    /* --- the static curve --- */
    check(ez2_comp_curve(&b, -30.0) == 0.0, "curve: under the knee, nothing");
    check(near(ez2_comp_curve(&b, -10.0), -0.5 * 12.0 / 8.0, 1e-12),
          "curve: at the threshold, the knee's middle (slope * w / 8)");
    check(near(ez2_comp_curve(&b, 10.0), -10.0, 1e-12),
          "curve: past the knee, 2:1 (20 dB over gives 10 back)");
    check(near(ez2_comp_curve(&b, -16.0), 0.0, 1e-12) &&
          near(ez2_comp_curve(&b, -4.0), -3.0, 1e-12),
          "curve: continuous at both ends of the knee");

    /* --- off is off --- */
    ez2_mbcomp_init(&m, RATE, EZ2_COMP_OFF);
    n = sine(1000.0, 6.0, 0.1);
    ez2_mbcomp_process(&m, buf, n);
    check(near(buf[100], (float)(pow(10.0, 0.3) * sin(2.0 * M_PI * 1000.0 * 50 / RATE)), 1e-6),
          "off: the mix is untouched");

    /* --- at rest it is transparent: the three bands sum flat, and only the
     * preset's makeup is added --- */
    {
        static const double hz[] = { 40, 120, 200, 600, 1000, 2500, 5000, 12000 };
        double makeup;
        int k;

        ez2_comp_preset(EZ2_COMP_LIGHT, 0, &makeup);

        for (k = 0; k < (int)(sizeof hz / sizeof hz[0]); k++) {
            double in, out;

            ez2_mbcomp_init(&m, RATE, EZ2_COMP_LIGHT);
            n = sine(hz[k], -40.0, 1.0);
            in = rms_db(RATE / 2, n);
            ez2_mbcomp_process(&m, buf, n);
            out = rms_db(RATE / 2, n);
            snprintf(what, sizeof what, "under threshold, %5.0f Hz passes at %+.3f dB "
                     "(+ makeup %.1f)", hz[k], out - in - makeup, makeup);
            check(near(out - in, makeup, 0.05), what);
        }
    }

    /* --- over it, a band settles to its curve, and only that band --- */
    {
        ez2_comp_band bands[EZ2_COMP_BANDS];
        double in, out, want, makeup;

        ez2_comp_preset(EZ2_COMP_LIGHT, bands, &makeup);
        ez2_mbcomp_init(&m, RATE, EZ2_COMP_LIGHT);
        n = sine(80.0, 6.0, 2.0);
        in = rms_db(RATE, n);
        ez2_mbcomp_process(&m, buf, n);
        out = rms_db(RATE, n);
        want = ez2_comp_curve(&bands[0], 6.0);
        snprintf(what, sizeof what, "a +6 dBFS 80 Hz sine: low band at %.2f dB, curve %.2f",
                 m.gr_db[0], want);
        check(near(m.gr_db[0], want, 1.0), what);
        snprintf(what, sizeof what, "  ...and the output down %.2f dB before makeup",
                 in - out + makeup);
        check(near(out - in - makeup, want, 1.0), what);
        snprintf(what, sizeof what, "  ...while mid (%.2f) and high (%.2f) are left alone",
                 m.gr_db[1], m.gr_db[2]);
        check(m.gr_db[1] > -0.5 && m.gr_db[2] > -0.5, what);
    }

    /* --- no look-ahead: a hit's first millisecond goes through --- */
    {
        double first, settled;

        ez2_mbcomp_init(&m, RATE, EZ2_COMP_LIGHT);
        n = sine(4000.0, 6.0, 0.5);
        ez2_mbcomp_process(&m, buf, n);
        first = rms_db(0, RATE / 1000);
        settled = rms_db(RATE / 4, n);
        snprintf(what, sizeof what, "a hit's first ms is %.1f dB over its settled level",
                 first - settled);
        check(first - settled > 2.0, what);
    }

    /* --- silence stays silence, and nothing goes to NaN --- */
    {
        int bad = 0;

        ez2_mbcomp_init(&m, RATE, EZ2_COMP_FIRM);
        memset(buf, 0, sizeof buf);
        ez2_mbcomp_process(&m, buf, RATE);
        for (i = 0; i < RATE * 2; i++)
            if (!(fabs(buf[i]) < 1e-9))
                bad++;
        check(bad == 0, "silence in, silence out (no NaN, no hum)");
    }

    check(!ez2_comp_preset(EZ2_COMP_OFF, 0, 0) && ez2_comp_preset(EZ2_COMP_FIRM, 0, 0),
          "off has no preset, firm has one");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
