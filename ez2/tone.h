/* The effector's BASS BOOST and TREBLE BOOST - the tone shelves.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ---- what the original does -----------------------------------------------
 *
 * Effector keys 6/7 (the panel's FX1/FX2) flip option words 0x1b/0x1c
 * (`g_bassBoostOn` 0x1b2e980, `g_trebleBoostOn` 0x1b2e988) and send the
 * director commands 0x1b/0x1c (../../src/effectorinput.cpp). The director's
 * sink (../../src/ez2djkeys.cpp, and the Catch copy in catchkeys.cpp) does
 * nothing to the audio itself: it writes a raw level into a WinMM MIXER
 * control on the speakers line and lets the sound card do the rest -
 *
 *     BASS    (addControl(0, 1))  off 0x5938  on 0x85d4   "BASS BOOST: %s"
 *     TREBLE  (addControl(0, 2))  off 0xaaaa  on 0xc293   "TREBLE BOOST: %s"
 *
 * The off levels are also what the app's startup s2 @0x4184f0 writes, and the
 * stage constructor puts both back there through the pan mapper @0x420360 at
 * its centre (0x80). Nothing else touches them, so a boost left on lasts
 * until the next stage starts. Only a card with tone controls on its mixer -
 * the cabinet's SoundBlaster Live! (EMU10K1) - ever made a sound of it.
 *
 * ---- what the port does -----------------------------------------------------
 *
 * 2EZConfig's "WASAPI Audio EQ" (2EZConfig-V2 src/2ez-dll/audio-eq) fakes
 * those mixer controls and puts a shelf filter on the final mix instead. This
 * is that EQ, moved into the port's own mixer: the same shelves (a low shelf
 * at 320 Hz, a high shelf at 5 kHz, first order by default, second order on
 * request), the same mixer-units-to-dB mapping and the same gain multiplier.
 *
 * ONE DELIBERATE DIFFERENCE. 2EZConfig anchors its 0 dB at 2nd Trax's own
 * off levels (bass 19065, treble 43690). This game's bass off is 0x5938 =
 * 22840, so under 2EZConfig the bass is never quite flat (+0.98 dB with the
 * boost off). The port keeps OFF exactly flat - the filters are out of the
 * chain - and makes ON exactly what 2EZConfig plays: bass +3.92 dB, treble
 * +3.36 dB at a gain of 1.
 *
 * Nothing here knows about threads or devices: ez2_tone is the filter state
 * one mixer owns. platform/common/ezaudio.c runs it on the summed mix.
 */
#ifndef EZ2_TONE_H
#define EZ2_TONE_H

#ifdef __cplusplus
extern "C" {
#endif

/* The levels the director writes (see above), in mixer units 0..65535. */
#define EZ2_TONE_BASS_OFF    0x5938
#define EZ2_TONE_BASS_ON     0x85d4
#define EZ2_TONE_TREBLE_OFF  0xaaaa
#define EZ2_TONE_TREBLE_ON   0xc293

/* 2EZConfig's shelf corners and its +/-12 dB (the EMU10K1's range). */
#define EZ2_TONE_BASS_HZ     320.0
#define EZ2_TONE_TREBLE_HZ   5000.0

/* 2EZConfig's mixer-units-to-dB mapping (mixer_hook.cpp mapBassToDb /
 * mapTrebleToDb), gain multiplier 1: linear from -12 dB at 0 to 0 dB at its
 * anchor, then to +12 dB at 65535. */
double ez2_tone_bass_db(unsigned value);
double ez2_tone_treble_db(unsigned value);

/* What the two boost flags sound like, in dB, with `gain` the strength
 * multiplier (2EZConfig's "Gain Multiplier", clamped 0..3). Off is 0. */
void ez2_tone_boosts(int bass_on, int treble_on, double gain,
                     double *bass_db, double *treble_db);

/* One shelf, Transposed Direct Form II. A first-order shelf leaves b2/a2 0. */
typedef struct ez2_biquad {
    double b0, b1, b2, a1, a2;
} ez2_biquad;

void ez2_shelf_low(ez2_biquad *f, double rate, double hz, double db, int steep);
void ez2_shelf_high(ez2_biquad *f, double rate, double hz, double db, int steep);

typedef struct ez2_tone {
    double rate;
    int    steep;               /* 0 = 6 dB/oct (2EZConfig's default), 1 = 12 */
    double bass_db, treble_db;  /* where the shelves stand now */
    double bass_to, treble_to;  /* where they are going */
    ez2_biquad bass, treble;
    double z[2][2][2];          /* [band][channel][slot] */
    int    live;                /* 0 = flat and out of the chain */
} ez2_tone;

void ez2_tone_init(ez2_tone *t, double rate, int steep);
/* Where the shelves should go. They glide there over ~20 ms rather than
 * jump, so a press mid-song is a swell and not a click. */
void ez2_tone_set(ez2_tone *t, double bass_db, double treble_db);
/* In place, `frames` interleaved stereo frames. Flat costs nothing. */
void ez2_tone_process(ez2_tone *t, float *lr, int frames);

#ifdef __cplusplus
}
#endif

#endif
