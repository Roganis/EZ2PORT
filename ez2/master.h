/* The master chain: what the whole mix goes through before the device.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *     the voices' sum
 *       > COMPRESSOR   three bands (mbcomp.h)
 *       > WARMTH       the bass's overtones, so it is heard on a small speaker
 *       > AIR          treble, more of it where there is little
 *       > WIDTH        the sides up, the bass left in the middle
 *       > FX1 / FX2    the player's boosts (tone.h) - the mixer's, not here
 *       > the volume
 *       > LIMITER      the peaks turned down
 *       > the knee     what is still over, rounded (ez2_master_knee)
 *
 * All of it off is the port as it was, to the bit, and costs nothing.
 *
 * WHAT THE LIMITER IS FOR. A keysound mix is not a mastered song: the shipped
 * charts peak some 9 dB over full scale, and what does not fit is rounded off by
 * the knee - distortion. The limiter turns the level down for a moment instead.
 * MEASURED on six shipped charts (2026-12-29), what the output holds that is not
 * the song at another level, in dB under it:
 *
 *                 no limiter       loud          clean
 *     volume 100  -18 .. -31    -30 .. -35    -33 .. -38
 *     volume 60   -30 .. -53    -34 .. -53    -36 .. -48
 *
 * So it is worth having at a high volume, and little at a low one. It costs
 * loudness: 0.3 dB (loud) and 1.5 dB (clean) at 60.
 *
 * NOTHING HERE LOOKS AHEAD, as in the compressor: the sound of a key is not
 * held back by one sample. So the limiter cannot be ready for a hit; its first
 * half millisecond goes to the knee, as it always did, and the body under it
 * is clean.
 *
 * A CHANGE IS A CROSSFADE of 20 ms from the chain that was to the one asked
 * for, so a setting (or the comparison on the test menu's page) never clicks.
 */
#ifndef EZ2_MASTER_H
#define EZ2_MASTER_H

#include "mbcomp.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { EZ2_LIMIT_OFF = 0, EZ2_LIMIT_CLEAN, EZ2_LIMIT_LOUD, EZ2_LIMIT_MODES };
/* warmth, air, width: 0 off, 1 low, 2 medium, 3 high */
#define EZ2_MASTER_AMOUNTS 4

typedef struct ez2_master_set {
    int comp;                   /* EZ2_COMP_* */
    int warmth, air, width;
    int limiter;                /* EZ2_LIMIT_* */
} ez2_master_set;

/* What the meters of a page read: the loudest since they were last taken. */
typedef struct ez2_master_meters {
    double in_peak, out_peak;           /* 1.0 = full scale; the way in at the volume set */
    double in_sum, out_sum;             /* square sums, both channels */
    long   frames;
    double band_gr[EZ2_COMP_BANDS];     /* the most each band was turned down, <= 0 */
    double limit_gr;                    /* the limiter's, <= 0 */
} ez2_master_meters;

typedef struct ez2_chain {
    ez2_master_set set;
    ez2_mbcomp comp;
    ez2_lr4  wlow, whigh;               /* warmth: the bass out, its overtones back */
    double   wtop[2];
    double   air_z[2], air_env;
    double   side_z;
    double   lim_db, slow_db;           /* the limiter's two gains, <= 0 */
    double   hold_db;
    int      hold;
} ez2_chain;

typedef struct ez2_master {
    double    rate;
    ez2_chain chain[2];
    ez2_master_set asked;               /* as it was put */
    int       now;                      /* the chain for it */
    int       fade, fade_len;           /* frames of the other left to go */
    double    k_wtop, k_air, k_side, k_air_att, k_air_rel;
    double    k_lim_att, k_lim_rel, k_slow_att, k_slow_rel;
    int       hold_len;
    int       metering;                 /* the page is up: fill `m` */
    ez2_master_meters m;
} ez2_master;

void ez2_master_init(ez2_master *m, double rate, const ez2_master_set *set);
/* Another setting: heard over the next 20 ms. Nothing when it is the same. */
void ez2_master_change(ez2_master *m, const ez2_master_set *set);

/* In place, `frames` interleaved stereo frames: first everything down to WIDTH,
 * then - after the tone and the volume - the limiter. */
void ez2_master_effects(ez2_master *m, float *lr, int frames);
void ez2_master_limit(ez2_master *m, float *lr, int frames);

/* THE OUTPUT KNEE: unity up to 0.9, then a curve that reaches 1.0 only
 * asymptotically - a peak loses its point, not its shape. */
float ez2_master_knee(float x);

void ez2_master_meters_reset(ez2_master_meters *m);

/* "off" / "clean" / "loud", "off" / "low" / "medium" / "high". */
const char *ez2_limit_name(int mode);
const char *ez2_amount_name(int amount);

#ifdef __cplusplus
}
#endif

#endif
