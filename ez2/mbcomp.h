/* A gentle three-band compressor on the summed mix - optional, off by default.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHAT IT IS FOR, AND WHAT IT IS NOT. Songs are brought to one LEVEL by the
 * loudness levelling (ez2/loudness.h): a measured, per-chart gain, set before
 * the song starts. That is the part that fixes "this bank is quiet". This is
 * the polish after it: within a song, the quiet stretches lifted toward the
 * loud ones and a thin mix made a little denser - per band, so a kick does not
 * pull the cymbals down with it. It changes how every song sounds, which is
 * why it is a setting (`Compressor`) and off unless asked.
 *
 * THE RULES IT KEEPS, because this is a rhythm game:
 *
 *   NO LOOK-AHEAD. A look-ahead compressor delays the signal to see a peak
 *   coming; here that is latency on every keysound (../LATENCY.md). The
 *   detector reacts to what it has, so a hit's first milliseconds pass at
 *   the old gain - its attack, which is the player's feedback, survives.
 *
 *   LINKED. One gain per band for both channels, so the image does not move
 *   when one side is louder.
 *
 *   TRANSPARENT AT REST. The bands are cut by Linkwitz-Riley crossovers (two
 *   cascaded Butterworth sections, 24 dB/oct), whose low and high halves are
 *   in phase and sum flat; the low band is passed through the upper split's
 *   own pair as well, so all three line up. Under the threshold the output
 *   is the input's magnitude exactly (an all-pass in phase, which is not
 *   heard).
 *
 *   BEFORE THE TONE SHELVES. FX1/FX2's boosts (ez2/tone.h) come after it in
 *   the mixer, so the compressor does not push back a bass boost the player
 *   pressed for.
 *
 * The detector is a peak detector feeding a soft-knee gain computer whose
 * output is smoothed in dB - the "smooth, decoupled" design of Giannoulis,
 * Massberg and Reiss (JAES 2012). Levels are those of the raw voice sum, in
 * dBFS (1.0 = full scale), the same scale ez2render --loudness measures.
 */
#ifndef EZ2_MBCOMP_H
#define EZ2_MBCOMP_H

#include "tone.h"     /* ez2_biquad */

#ifdef __cplusplus
extern "C" {
#endif

/* Compressor = off | light | firm | punch | heavy */
enum {
    EZ2_COMP_OFF = 0,
    EZ2_COMP_LIGHT,
    EZ2_COMP_FIRM,
    EZ2_COMP_PUNCH,     /* slow to act: the hit through, what follows it held */
    EZ2_COMP_HEAVY,     /* for a room that must stay quiet */
    EZ2_COMP_PRESETS
};

#define EZ2_COMP_BANDS 3

/* The crossovers: low | 200 Hz | mid | 2.5 kHz | high. */
#define EZ2_COMP_SPLIT_LOW   200.0
#define EZ2_COMP_SPLIT_HIGH  2500.0

/* One band's curve and timing. */
typedef struct ez2_comp_band {
    double threshold_db;   /* dBFS on the band's peak */
    double ratio;          /* 2 = every 2 dB over gives 1 */
    double knee_db;        /* width of the soft knee */
    double attack_ms;
    double release_ms;
} ez2_comp_band;

/* A Linkwitz-Riley half: two identical Butterworth sections in series, with
 * their state for two channels. */
typedef struct ez2_lr4 {
    ez2_biquad c;
    double z[2][2][2];     /* [section][channel][slot] */
} ez2_lr4;

typedef struct ez2_mbcomp {
    double rate;
    int    preset;                       /* EZ2_COMP_* */
    ez2_lr4 lp1, hp1;                    /* the low split */
    ez2_lr4 lp2, hp2;                    /* the high split, on what is above */
    ez2_lr4 aplp, aphp;                  /* the high split again, on the low band */
    ez2_comp_band band[EZ2_COMP_BANDS];
    double att[EZ2_COMP_BANDS], rel[EZ2_COMP_BANDS];   /* smoothing coefficients */
    double gr_db[EZ2_COMP_BANDS];        /* each band's gain change now, <= 0 */
    double makeup;                       /* linear, after the bands are summed */
    double *least_db;                    /* a meter's, or null: each band's gain where
                                          * it is under the one there */
} ez2_mbcomp;

/* That half alone, for the master chain (master.h): `high` or low. */
void   ez2_lr4_init(ez2_lr4 *f, double rate, double hz, int high);
double ez2_lr4_run(ez2_lr4 *f, int ch, double x);

/* A preset's bands and makeup (dB). OFF returns 0 and fills nothing. */
int  ez2_comp_preset(int preset, ez2_comp_band band[EZ2_COMP_BANDS],
                     double *makeup_db);

/* The static curve: the gain change, in dB (<= 0), for a level `x_db`. */
double ez2_comp_curve(const ez2_comp_band *b, double x_db);

/* Set up for `rate` and `preset`; the filters and detectors start at rest.
 * Calling it again with another preset is how a setting changes. */
void ez2_mbcomp_init(ez2_mbcomp *m, double rate, int preset);

/* In place, `frames` interleaved stereo frames. OFF costs nothing and
 * touches nothing. */
void ez2_mbcomp_process(ez2_mbcomp *m, float *lr, int frames);

#ifdef __cplusplus
}
#endif

#endif
