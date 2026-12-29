/* The master chain. See ../ez2/master.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/master.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 44100
#define N    (RATE * 3)

static int failures;
static float in[N * 2], out[N * 2];
static ez2_master ms;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void sine(double hz, double left, double right)
{
    int i;

    for (i = 0; i < N; i++) {
        double s = sin(2.0 * M_PI * hz * i / RATE);

        in[i * 2] = (float)(left * s);
        in[i * 2 + 1] = (float)(right * s);
    }
}

/* `in` through `set`, in the device's small pieces, into `out`. */
static void play(ez2_master_set set, int piece)
{
    int i, n;

    ez2_master_init(&ms, RATE, &set);
    ms.metering = 1;
    memcpy(out, in, sizeof out);
    for (i = 0; i < N; i += n) {
        n = N - i < piece ? N - i : piece;
        ez2_master_effects(&ms, out + i * 2, n);
        ez2_master_limit(&ms, out + i * 2, n);
    }
}

/* How much of `hz` there is in channel `ch` of the last second. */
static double level(const float *lr, int ch, double hz)
{
    double c = 0.0, s = 0.0;
    int i;

    for (i = N - RATE; i < N; i++) {
        c += lr[i * 2 + ch] * cos(2.0 * M_PI * hz * i / RATE);
        s += lr[i * 2 + ch] * sin(2.0 * M_PI * hz * i / RATE);
    }
    return 2.0 * sqrt(c * c + s * s) / RATE;
}

int main(void)
{
    ez2_master_set off = { 0, 0, 0, 0, 0 }, s;
    double top, was;
    int i, same;

    sine(440.0, 0.7, 0.3);
    play(off, 128);
    check(memcmp(in, out, sizeof in) == 0, "all off: the same to the bit");

    /* ---- the limiter ---- */
    s = off; s.limiter = EZ2_LIMIT_CLEAN;
    sine(440.0, 0.5, 0.5);
    play(s, 128);
    check(fabs(level(out, 0, 440.0) - 0.5) < 0.002 && ms.m.limit_gr == 0.0,
          "limiter: a quiet sound is left alone");
    sine(60.0, 2.5, 2.5);
    play(s, 128);
    for (top = 0.0, i = N - RATE; i < N; i++)
        if (fabs(out[i * 2]) > top)
            top = fabs(out[i * 2]);
    check(top < 0.9 && top > 0.8, "  8 dB over: held under the knee");
    check(level(out, 0, 180.0) < 0.01 * level(out, 0, 60.0), "  and a bass note stays a clean one");
    check(ms.m.limit_gr < -8.0 && ms.m.limit_gr > -10.5, "  its meter says how much");
    memset(in, 0, sizeof in);
    for (i = RATE; i < N; i++)
        in[i * 2] = in[i * 2 + 1] = (float)(3.0 * sin(2.0 * M_PI * 1000.0 * (i - RATE) / RATE));
    play(s, 64);
    for (i = 0; i < RATE && out[i * 2] == 0.0f; i++)
        ;
    check(fabs(out[(RATE + 11) * 2]) > 1.0, "  a hit is not held back: it is out at once");
    check(fabs(out[(RATE + 221) * 2 + 1]) < 1.0, "  and turned down five milliseconds on");

    /* ---- warmth, air, width ---- */
    s = off; s.warmth = 2;
    sine(55.0, 0.8, 0.8);
    play(s, 128);
    check(level(out, 0, 165.0) > 0.03 && level(out, 0, 110.0) > 0.02,
          "warmth: a low note gets its overtones");
    check(fabs(level(out, 0, 55.0) / 0.8 - 1.0) < 0.12, "  and keeps its own level");
    sine(1000.0, 0.8, 0.8);
    play(s, 128);
    check(fabs(level(out, 0, 1000.0) - 0.8) < 0.01 && level(out, 0, 3000.0) < 0.001,
          "  a high one is left alone");
    s = off; s.air = 2;
    sine(12000.0, 0.02, 0.02);
    play(s, 128);
    was = level(out, 0, 12000.0) / 0.02;
    sine(12000.0, 0.8, 0.8);
    play(s, 128);
    top = level(out, 0, 12000.0) / 0.8;
    check(was > 1.35 && top < 1.0 + (was - 1.0) * 0.5 && top >= 1.0,
          "air: quiet treble lifted, loud treble far less");
    sine(200.0, 0.5, 0.5);
    play(s, 128);
    check(fabs(level(out, 0, 200.0) - 0.5) < 0.005, "  and nothing under it");
    s = off; s.width = 2;
    sine(1000.0, 0.5, 0.5);
    play(s, 128);
    for (top = 0.0, i = 0; i < N * 2; i++)
        if (fabs(in[i] - out[i]) > top)
            top = fabs(in[i] - out[i]);
    check(top < 1e-9, "width: what is in the middle stays");
    sine(1000.0, 0.5, -0.5);
    play(s, 128);
    check(level(out, 0, 1000.0) > 0.7, "  the sides come up");
    sine(50.0, 0.5, 0.0);
    play(s, 128);
    check(level(out, 1, 50.0) < 0.06, "  but not the bass");

    /* ---- everything, however it is cut up ---- */
    s.comp = EZ2_COMP_HEAVY; s.warmth = s.air = s.width = 3; s.limiter = EZ2_LIMIT_LOUD;
    srand(1);
    for (i = 0; i < N * 2; i++)
        in[i] = (float)(rand() % 2001 - 1000) / 400.0f;
    play(s, 64);
    {
        static float once[N * 2];

        memcpy(once, out, sizeof once);
        play(s, 1777);
        check(memcmp(once, out, sizeof once) == 0, "the device's piece size changes nothing");
    }
    for (same = 1, i = 0; i < N * 2; i++)
        if (!(fabs(ez2_master_knee(out[i])) <= 1.0f))
            same = 0;
    check(same, "and nothing leaves the knee past full scale");
    check(ms.m.band_gr[0] < -1.0 && ms.m.band_gr[2] < -1.0, "each band has its meter");

    /* ---- a change does not click ---- */
    sine(200.0, 0.8, 0.8);
    ez2_master_init(&ms, RATE, &off);
    memcpy(out, in, sizeof out);
    for (i = 0; i < N; i += 128) {
        int n = N - i < 128 ? N - i : 128;

        if (i == 128 * 300)
            ez2_master_change(&ms, &s);
        if (i == 128 * 600)
            ez2_master_change(&ms, &off);
        ez2_master_effects(&ms, out + i * 2, n);
        ez2_master_limit(&ms, out + i * 2, n);
    }
    for (top = 0.0, i = 1; i < N; i++)
        if (fabs(out[i * 2] - out[i * 2 - 2]) > top)
            top = fabs(out[i * 2] - out[i * 2 - 2]);
    check(top < 0.12, "a change of setting is heard as a fade, not a click");
    check(memcmp(in + (N - RATE) * 2, out + (N - RATE) * 2, RATE * 2 * sizeof *in) == 0,
          "and after it, off is off");

    printf("test_master: %s\n", failures ? "FAILED" : "PASSED");
    return failures != 0;
}
