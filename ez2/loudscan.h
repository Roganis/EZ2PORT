/* The loudness sweep: every chart and preview measured, `loudness.ini` written.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHAT IT IS FOR. The banks the port imports were mastered for other
 * engines: the DJM previews sit ~8 dB under the game's own, and the game
 * itself spans 20 dB and more from song to song. The port levels them by a
 * GAIN it works out at playback (loudness.h, ez2_loud_trim_db), so nothing on
 * disk is ever rewritten - this only measures, and what it writes is a list
 * of numbers. Delete `loudness.ini` and every song plays exactly as shipped.
 *
 * It was tools/loudness.py, which ran ez2render once per file. It is here so
 * the test menu can run it (PORT SETTINGS > SOUND > MEASURE LOUDNESS) on a
 * cabinet that has no Python, and ez2render --library is its command line.
 *
 * WHAT IS MEASURED. Every chart as the game mixes it (chartmix.h: the voice
 * model the player uses, every note played, the raw sum before the master
 * volume and the output knee - so the figure does not depend on the Volume
 * setting) and every preview file, in integrated loudness (BS.1770 / EBU
 * R128, LUFS - loudness.h) with the sample peak. Samples are looked up in
 * the game tree, never a theme's copy.
 *
 * PER CHART, NOT PER SONG. A shipped song folder holds more than one piece of
 * music: `10anti/5radiomix1p-10anti-rd1.ez` is a remix with its own
 * keysounds, `7streetmix1p-10antidot-shd.ez` another song again. So a chart
 * is measured and stored on its own, under the key the port asks for it by.
 *
 * THE FILE, `<songs root>/loudness.ini` (beside categories.ini):
 *
 *     [Reference]  Play = <LUFS>  Preview = <LUFS>   the game's own medians
 *     [Preview]    <key> = <LUFS> <peak dBFS>
 *     [Play]       <key>/<chart>.ez = <LUFS> <peak dBFS>
 *
 * Keys and file names are lower case. A user package of the same key as a
 * shipped song replaces it, as it does in the game, so only the package is
 * measured. The Reference lines are what "sound like the game" means.
 *
 * THE CACHE. Results are kept by path, file size and time in a cache file
 * (the caller names it; the port and ez2render use the settings folder's
 * `loudness.cache`), so a run after importing songs measures only what is
 * new, and a run stopped half way goes on from where it was.
 *
 * MOST CHARTS ARE A MIX ALREADY MEASURED. A folder's charts are handed to one
 * worker together: it reads their samples once, and a chart whose playbacks are
 * another's - the easier and the harder chart of a song sound the same when
 * every note is played - takes that one's figures (chartmix.h). Two charts in
 * three of the shipped library.
 *
 * The game's data is the user's: nothing this reads or writes belongs in the
 * repository.
 */
#ifndef EZ2_LOUDSCAN_H
#define EZ2_LOUDSCAN_H

#include "thread.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { EZ2_LJ_TODO = 0, EZ2_LJ_DONE, EZ2_LJ_FAILED };

typedef struct ez2_loud_job {
    int        preview;        /* 0 a chart ([Play]), 1 a preview */
    int        game;           /* a shipped file: sets [Reference] */
    int        state;          /* EZ2_LJ_* */
    char       key[160];       /* the store key, lower case */
    char       bank[16];       /* "EZ2", or the package's Category */
    char      *path;
    long long  size, mtime;
    double     lufs, peak, seconds;
    long       notes, unmapped, missing;
} ez2_loud_job;

/* A job just finished: `finished` of `todo` this run. */
typedef void (*ez2_loud_scan_cb)(const ez2_loud_job *j, int finished, int todo,
                                 void *user);

typedef struct ez2_loud_scan {
    ez2_loud_job *job;
    int           n, cap;
    int           cached;      /* jobs the cache answered */

    /* while it runs: read them through ez2_loud_scan_progress */
    int           todo, finished, failed;
    volatile int  cancel;      /* set it to stop after the files in hand */
    ez2_loud_scan_cb on_job;   /* called on a worker, under the lock */
    void         *on_job_user;

    /* the run's own */
    char          exe[1024];
    int           have_exe, next, threads, running, active;
    struct ez2_loud_group *group;       /* the jobs by folder; `next` is one of these */
    int           ngroup;
    char          last[160];
    ez2_mutex     lock;
    ez2_thread    worker[64];
} ez2_loud_scan;

void ez2_loud_scan_init(ez2_loud_scan *s);
void ez2_loud_scan_free(ez2_loud_scan *s);

/* The jobs: every user package under `songs_root` (its charts and its
 * preview), then the shipped songs under `game_root` - the `.ez` files of
 * `sound/<key>/` and the `.ssf` files of `system/preview/` - that no package
 * replaces. Either root may be null. `exe` is the unpacked executable the
 * shipped charts need; without one they are left out (a package's charts are
 * plaintext, and the previews are plain sound files). `only`, when given, is a comma-separated list of song keys.
 * Returns how many jobs. */
int  ez2_loud_scan_collect(ez2_loud_scan *s, const char *game_root,
                           const char *songs_root, const char *exe,
                           const char *only);

/* Mark every job whose file the cache measured at its present size and time
 * as done. Returns how many. A missing or foreign file is an empty cache. */
int  ez2_loud_scan_cache_load(ez2_loud_scan *s, const char *path);
/* Write every result to the cache (the old file's entries for files this
 * scan did not cover are kept). 1 on success. */
int  ez2_loud_scan_cache_save(ez2_loud_scan *s, const char *path);

/* Measure the jobs still to do on `threads` workers (0: one per core), and
 * return at once; 0 on success. ez2_loud_scan_wait joins them. */
int  ez2_loud_scan_start(ez2_loud_scan *s, int threads);
void ez2_loud_scan_wait(ez2_loud_scan *s);
/* 1 while a worker is still at it - after the last job, or after a stop
 * once each has finished the file in its hands, it is 0. */
int  ez2_loud_scan_busy(ez2_loud_scan *s);
/* How far it is: jobs finished this run, out of `todo`, the last one's key. */
void ez2_loud_scan_progress(ez2_loud_scan *s, int *finished, int *todo,
                            int *failed, char *last, int last_n);

/* The game's own medians - [Reference] - or -6 when no shipped file was
 * measured. Returns 1 when they come from the game. */
int  ez2_loud_scan_reference(const ez2_loud_scan *s, double *play, double *preview);

/* loudness.ini, written whole (through a temporary file). Returns the number
 * of entries, -1 when it could not be written. */
int  ez2_loud_scan_write(const ez2_loud_scan *s, const char *path);

/* One line of the summary: a bank's charts or previews. */
typedef struct ez2_loud_bank {
    char   bank[16];
    int    preview, n;
    double p10, median, p90, spread;
} ez2_loud_bank;
/* Up to `max` rows, the game's first; returns how many. */
int  ez2_loud_scan_banks(const ez2_loud_scan *s, ez2_loud_bank *out, int max);

/* A measured chart that is missing part of its sound - sample files absent,
 * or over 5% of its notes with no sample - and so reads low. A note with no
 * sample is silent in the game too, and the shipped library has a few in
 * 2,400 charts (median 0.1% of their notes); only a real share is worth a
 * line. */
int  ez2_loud_job_incomplete(const ez2_loud_job *j);
/* A file that measured as silence: it is left out of loudness.ini. */
int  ez2_loud_job_silent(const ez2_loud_job *j);

#ifdef __cplusplus
}
#endif

#endif
