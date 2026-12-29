/* The master chain. See master.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "master.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FADE_MS      20.0
#define WARM_SPLIT   110.0      /* the bass whose overtones are made, */
#define WARM_TOP     600.0      /* and how far up they go */
#define AIR_SPLIT    6000.0
#define SIDE_SPLIT   250.0
#define LIMIT_HOLD   8.0        /* ms: a bass note's half wave */
#define TINY         1e-18      /* mbcomp.c's: no denormals */

static const double kWarm[EZ2_MASTER_AMOUNTS]  = { 0.0, 0.35, 0.7, 1.1 };
static const double kAir[EZ2_MASTER_AMOUNTS]   = { 0.0, 0.35, 0.7, 1.1 };
static const double kWidth[EZ2_MASTER_AMOUNTS] = { 0.0, 0.25, 0.5, 0.8 };
/* where the limiter holds the level, dBFS. CLEAN stays under the knee; LOUD
 * leaves it the points of the peaks */
static const double kCeiling[EZ2_LIMIT_MODES]  = { 0.0, -1.0, 2.0 };

const char *ez2_limit_name(int mode)
{
    return mode == EZ2_LIMIT_LOUD ? "loud" : mode == EZ2_LIMIT_CLEAN ? "clean" : "off";
}

const char *ez2_amount_name(int amount)
{
    return amount == 3 ? "high" : amount == 2 ? "medium" : amount == 1 ? "low" : "off";
}

float ez2_master_knee(float x)
{
    const float knee = 0.9f, room = 1.0f - 0.9f;
    float a = x < 0.0f ? -x : x, over, y;

    if (a <= knee)
        return x;
    over = (a - knee) / room;                  /* 0.. */
    y = knee + room * (over / (1.0f + over));  /* -> 1.0, never past */
    return x < 0.0f ? -y : y;
}

void ez2_master_meters_reset(ez2_master_meters *m)
{
    memset(m, 0, sizeof *m);
}

static double smooth(double ms, double rate)
{
    return exp(-1000.0 / (ms * rate));
}

static int in_range(int v, int n)
{
    return v > 0 && v < n ? v : 0;
}

static void chain_init(ez2_chain *c, double rate, const ez2_master_set *set)
{
    memset(c, 0, sizeof *c);
    c->set.comp = in_range(set->comp, EZ2_COMP_PRESETS);
    c->set.warmth = in_range(set->warmth, EZ2_MASTER_AMOUNTS);
    c->set.air = in_range(set->air, EZ2_MASTER_AMOUNTS);
    c->set.width = in_range(set->width, EZ2_MASTER_AMOUNTS);
    c->set.limiter = in_range(set->limiter, EZ2_LIMIT_MODES);
    ez2_mbcomp_init(&c->comp, rate, c->set.comp);
    ez2_lr4_init(&c->wlow, rate, WARM_SPLIT, 0);
    ez2_lr4_init(&c->whigh, rate, WARM_SPLIT, 1);
}

void ez2_master_init(ez2_master *m, double rate, const ez2_master_set *set)
{
    memset(m, 0, sizeof *m);
    m->rate = rate;
    m->asked = *set;
    chain_init(&m->chain[0], rate, set);
    m->fade_len = (int)(rate * FADE_MS / 1000.0);
    m->k_wtop = 1.0 - exp(-2.0 * M_PI * WARM_TOP / rate);
    m->k_air = 1.0 - exp(-2.0 * M_PI * AIR_SPLIT / rate);
    m->k_side = 1.0 - exp(-2.0 * M_PI * SIDE_SPLIT / rate);
    m->k_air_att = smooth(3.0, rate);
    m->k_air_rel = smooth(80.0, rate);
    m->k_lim_att = smooth(0.5, rate);
    m->k_lim_rel = smooth(90.0, rate);
    m->k_slow_att = smooth(400.0, rate);
    m->k_slow_rel = smooth(1200.0, rate);
    m->hold_len = (int)(rate * LIMIT_HOLD / 1000.0);
    ez2_master_meters_reset(&m->m);
}

void ez2_master_change(ez2_master *m, const ez2_master_set *set)
{
    if (memcmp(set, &m->asked, sizeof *set) == 0)
        return;                         /* every piece the mixer makes asks */
    m->asked = *set;
    m->now ^= 1;
    chain_init(&m->chain[m->now], m->rate, set);
    m->fade = m->fade_len;
}

/* ---- the effects ---------------------------------------------------------- */

static void warmth(const ez2_master *m, ez2_chain *c, float *lr, int frames)
{
    const double a = kWarm[c->set.warmth];
    int i, ch;

    for (i = 0; i < frames; i++)
        for (ch = 0; ch < 2; ch++) {
            double x = lr[i * 2 + ch] + TINY, h;

            /* bent, and off centre: even overtones beside the odd ones. The
             * bass itself comes out again; what is left is what was added */
            h = ez2_lr4_run(&c->wlow, ch, x);
            h = tanh(1.6 * h + 0.35) - 0.33637554433633;
            h = ez2_lr4_run(&c->whigh, ch, h);
            c->wtop[ch] += (h - c->wtop[ch]) * m->k_wtop;
            lr[i * 2 + ch] += (float)(a * c->wtop[ch]);
        }
}

static void air(const ez2_master *m, ez2_chain *c, float *lr, int frames)
{
    const double a = kAir[c->set.air];
    int i;

    for (i = 0; i < frames; i++) {
        double h[2], p, k;
        int ch;

        for (ch = 0; ch < 2; ch++) {
            c->air_z[ch] += (lr[i * 2 + ch] + TINY - c->air_z[ch]) * m->k_air;
            h[ch] = lr[i * 2 + ch] - c->air_z[ch];
        }
        p = fabs(h[0]) > fabs(h[1]) ? fabs(h[0]) : fabs(h[1]);
        k = p > c->air_env ? m->k_air_att : m->k_air_rel;
        c->air_env = k * c->air_env + (1.0 - k) * p;
        /* a bright passage is bright enough: the lift gives way to it */
        k = a * 0.25 / (0.25 + c->air_env);
        lr[i * 2]     += (float)(h[0] * k);
        lr[i * 2 + 1] += (float)(h[1] * k);
    }
}

static void width(const ez2_master *m, ez2_chain *c, float *lr, int frames)
{
    const double a = kWidth[c->set.width];
    int i;

    for (i = 0; i < frames; i++) {
        double s = 0.5 * (lr[i * 2] - lr[i * 2 + 1]);

        c->side_z += (s + TINY - c->side_z) * m->k_side;
        s = a * (s - c->side_z);
        lr[i * 2]     += (float)s;
        lr[i * 2 + 1] -= (float)s;
    }
}

static void effects(ez2_master *m, ez2_chain *c, float *lr, int frames, int meter)
{
    if (c->set.comp) {
        c->comp.least_db = meter ? m->m.band_gr : 0;
        ez2_mbcomp_process(&c->comp, lr, frames);
    }
    if (c->set.warmth)
        warmth(m, c, lr, frames);
    if (c->set.air)
        air(m, c, lr, frames);
    if (c->set.width)
        width(m, c, lr, frames);
}

static void limit(ez2_master *m, ez2_chain *c, float *lr, int frames, int meter)
{
    const double ceiling = kCeiling[c->set.limiter];
    int i;

    if (!c->set.limiter)
        return;
    for (i = 0; i < frames; i++) {
        double l = lr[i * 2], r = lr[i * 2 + 1];
        double p = fabs(l) > fabs(r) ? fabs(l) : fabs(r), want = 0.0, g;

        if (p > 0.5) {
            want = ceiling - 20.0 * log10(p);
            if (want > 0.0)
                want = 0.0;
        }
        /* the top of each wave held to the next, or a bass note would turn
         * its own gain up and down */
        if (want <= c->hold_db || c->hold <= 0) {
            c->hold_db = want;
            c->hold = m->hold_len;
        } else {
            c->hold--;
        }
        want = c->hold_db;
        g = want < c->lim_db ? m->k_lim_att : m->k_lim_rel;
        c->lim_db = g * c->lim_db + (1.0 - g) * want;
        /* AND A SLOW ONE UNDER IT: a loud passage settles at a level, and only
         * what stands out of it moves the quick one */
        g = c->lim_db < c->slow_db ? m->k_slow_att : m->k_slow_rel;
        c->slow_db = g * c->slow_db + (1.0 - g) * c->lim_db;
        want = c->lim_db < c->slow_db ? c->lim_db : c->slow_db;
        g = pow(10.0, want / 20.0);
        lr[i * 2]     = (float)(l * g);
        lr[i * 2 + 1] = (float)(r * g);
        if (meter && want < m->m.limit_gr)
            m->m.limit_gr = want;
    }
}

/* ---- the two chains ------------------------------------------------------- */

#define CHUNK 256

/* `stage` through the chain in force, and while there is a change under way
 * through the one before it too. */
static void both(ez2_master *m, float *lr, int frames,
                 void (*stage)(ez2_master *, ez2_chain *, float *, int, int), int last)
{
    ez2_chain *c = &m->chain[m->now], *was = &m->chain[m->now ^ 1];
    int fade = m->fade;

    while (fade > 0 && frames > 0) {
        float old[CHUNK * 2];
        int n = frames < CHUNK ? frames : CHUNK, i;

        if (n > fade)
            n = fade;
        memcpy(old, lr, (size_t)n * 2 * sizeof *old);
        stage(m, was, old, n, 0);
        stage(m, c, lr, n, m->metering);
        for (i = 0; i < n; i++) {
            float k = (float)(fade - i) / (float)m->fade_len;

            lr[i * 2]     += (old[i * 2] - lr[i * 2]) * k;
            lr[i * 2 + 1] += (old[i * 2 + 1] - lr[i * 2 + 1]) * k;
        }
        fade -= n;
        lr += n * 2;
        frames -= n;
    }
    if (last)
        m->fade = fade;
    if (frames > 0)
        stage(m, c, lr, frames, m->metering);
}

void ez2_master_effects(ez2_master *m, float *lr, int frames)
{
    both(m, lr, frames, effects, 0);
}

void ez2_master_limit(ez2_master *m, float *lr, int frames)
{
    both(m, lr, frames, limit, 1);
}
