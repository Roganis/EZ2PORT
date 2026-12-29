/* A loudness meter - ITU-R BS.1770-4 / EBU R128 integrated loudness.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHY THE PORT HAS ONE. The banks it imports (DJMAX, BM3, user charts) were
 * mastered for other engines, and the DJM previews came out ~7.5 dB under the
 * game's own (their generator scales to a PEAK, and a dense mix with a sharp
 * kick peaks early). Levelling is done by MEASURING once and storing the
 * number beside the song (the sweep, loudscan.h, writes `<songs root>/loudness.ini`),
 * never by touching a sample: delete the file and every song is as shipped.
 * This is the measurement both halves agree on.
 *
 * THE STANDARD, PLAINLY: the signal goes through the K-weighting (a +4 dB
 * high shelf at ~1.7 kHz, then a ~38 Hz high-pass - two biquads per channel,
 * worked out for any sample rate from the analogue prototypes, so 44.1 kHz
 * and 22.05 kHz charts need no resampling); the mean square of left plus
 * right is taken over 400 ms blocks every 100 ms; blocks under -70 LUFS are
 * dropped (absolute gate), then blocks 10 LU under the mean of the rest
 * (relative gate); what is left, averaged, is the integrated loudness in
 * LUFS. A full-scale 1 kHz sine in both channels reads about +3 LUFS; EBU
 * Tech 3341's -23 dBFS one reads -23.0.
 *
 * Gating is why this and not a plain RMS: a song's quiet intro and its end
 * silence do not drag its figure down, so a song is measured by how loud it
 * is while it plays.
 */
#ifndef EZ2_LOUDNESS_H
#define EZ2_LOUDNESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What a meter that heard nothing (or only silence) reports. */
#define EZ2_LOUD_SILENT (-200.0)

typedef struct ez2_loud {
    double rate;
    double s1[5], s2[5];        /* shelf, high-pass: b0 b1 b2 a1 a2 */
    double z[2][2][2];          /* [stage][channel][slot] */
    size_t sub_frames;          /* frames in a 100 ms sub-block */
    size_t sub_fill;            /* frames in the current one */
    double sub_sum;             /* its weighted square sum, L + R */
    double *subs;               /* every finished sub-block's mean square */
    size_t nsub, capsub;
    double peak;                /* the largest |sample| seen, 1.0 = 0 dBFS */
    size_t frames;              /* everything fed */
} ez2_loud;

/* 0 on success, -1 when the rate is unusable or there is no memory. */
int    ez2_loud_init(ez2_loud *m, double rate);
void   ez2_loud_free(ez2_loud *m);

/* `frames` interleaved stereo frames, full scale 1.0. Not clamped: a mix
 * that runs past 1.0 is measured as it is, and its peak says so. Returns 0,
 * or -1 when the block list cannot grow (the meter stays usable; the rest of
 * the signal is then not counted). */
int    ez2_loud_add(ez2_loud *m, const float *lr, size_t frames);
/* The same for a signal whose full scale is not 1.0: each sample `scale`
 * times what it is (a mix in 16-bit units: 1 / 32768). */
int    ez2_loud_add_scaled(ez2_loud *m, const float *lr, size_t frames, double scale);

/* The integrated loudness in LUFS, or EZ2_LOUD_SILENT. */
double ez2_loud_integrated(const ez2_loud *m);

/* The loudness RANGE in LU (EBU Tech 3342): how far a song's loudness moves,
 * the spread between the 10th and 95th percentile of its 3 s short-term
 * loudness, quiet stretches 20 LU under the mean gated away. A steady track
 * reads ~0-3, a song with real quiet and loud parts 8-15. 0 when there is
 * under 3 s of sound. What the compressor (ez2/mbcomp.h) narrows. */
double ez2_loud_range(const ez2_loud *m);

/* The sample peak in dBFS (may be above 0), or EZ2_LOUD_SILENT. */
double ez2_loud_peak_db(const ez2_loud *m);

/* The K-weighting's two stages for `rate`, as b0 b1 b2 a1 a2 (a0 = 1) - out
 * of the meter so the test can check them against the 48 kHz table the
 * recommendation prints. */
void   ez2_loud_kweight(double rate, double shelf[5], double highpass[5]);

/* ---- the measured library: <songs root>/loudness.ini ----------------------
 *
 * The sweep writes it (loudscan.h: the test menu's MEASURE LOUDNESS, or
 * ez2render --library); playback only reads it. Three sections:
 *
 *     [Reference]  Play = <LUFS>  Preview = <LUFS>   the game's own medians
 *     [Preview]    <song key> = <LUFS> <peak dBFS>
 *     [Play]       <song key>/<chart file> = <LUFS> <peak dBFS>
 *
 * Keys are lower case, a chart's is its folder and file name - which is the
 * same for a shipped song (sound/<key>/) and a user package (<songs>/<key>/),
 * because a package stands in for that folder. One table per process, like
 * ez2/usersongs.h's root: loaded on first use, read again when the file
 * changes (the tool run while the game is up), dropped when it disappears. */

/* Loudness = off | imported | all */
enum {
    EZ2_LOUD_OFF = 0,
    EZ2_LOUD_IMPORTED,     /* user packages only - the game as shipped */
    EZ2_LOUD_ALL,          /* the game's own songs levelled too */
    EZ2_LOUD_MODES
};

#define EZ2_LOUD_KEY 128

/* What settings.ini asks for (ez2/portcfg.h). */
typedef struct ez2_loud_policy {
    int    mode;           /* EZ2_LOUD_* */
    int    target_game;    /* 1: level to [Reference]; 0: to `target` */
    double target;         /* LUFS for play, when not the game's */
    double max_boost;      /* dB a song may be raised, at most */
} ez2_loud_policy;

/* Read `path` into the process table, replacing what was there. Returns the
 * number of entries, 0 for a missing or empty file (the table is then
 * empty, and every song plays as shipped). */
int    ez2_loud_lib_load(const char *path);
/* ez2_loud_lib_load again only when `path` changed since (size and time) or
 * has never been read. Cheap: one stat. */
int    ez2_loud_lib_sync(const char *path);
void   ez2_loud_lib_free(void);

/* A measured entry: 1 and its LUFS and peak, or 0. `preview` picks the
 * section; `key` is matched case-insensitively. */
int    ez2_loud_lib_find(int preview, const char *key, double *lufs, double *peak);
/* [Reference]'s figure, or EZ2_LOUD_SILENT when the file had none. */
double ez2_loud_lib_reference(int preview);

/* The [Play] key for a chart path: its folder's name and its own, "/"
 * between, lower case ("sound/10Anti/5keymix1p-10anti.ez" ->
 * "10anti/5keymix1p-10anti.ez"). Either slash. 0 when there is no folder.
 * `song`, when given, gets the folder name alone - the song key. */
int    ez2_loud_chart_key(const char *chart_path, char *out, size_t n,
                          char *song, size_t song_n);

/* THE RULE: the gain, in dB, that levels `key` under `p` - 0 whenever there
 * is nothing to do (off, a shipped song under `imported`, a key the tool has
 * not measured, a target of the game's with no [Reference]). Otherwise the
 * target less the measured figure, at most `max_boost` up and 24 dB down.
 * An explicit target is for play; a preview's is moved by the game's own
 * gap between its previews and its play, so the two keep the relation the
 * game's mastering has. */
double ez2_loud_trim_db(const ez2_loud_policy *p, int preview, const char *key,
                        int imported);

#ifdef __cplusplus
}
#endif

#endif
