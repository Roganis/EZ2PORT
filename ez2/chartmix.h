/* A chart's keysounds mixed as the cabinet plays them, offline.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Decrypt, chart, keysound index, samples, tempo map, then the player's own
 * voice model (kezvoice.h) walked over every note and volume record: what
 * comes out is the song as the voices sum it - before the master volume, the
 * output knee, the levelling trim and the compressor. This was ez2render's
 * body; it is here because the loudness sweep (loudscan.h) mixes every chart
 * in the library with it, from ez2render and from the test menu alike, and
 * two copies of a mixer is how the figures would stop agreeing.
 *
 * It is not a player: no judgement, no input, no timing loop. The keysound
 * track is the whole song for EZ2AC - the notes ARE the music.
 *
 * THREADS. Everything a mix touches is its own, so mixes run side by side,
 * with two conditions on the caller: the key tables must already be cached
 * (ez2_file_prime_keys) and the themes must be kept out of the sample
 * lookups (ez2_vfs_game_only), both because of process state in file.c and
 * vfs.c.
 */
#ifndef EZ2_CHARTMIX_H
#define EZ2_CHARTMIX_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_CHARTMIX_RATE 44100

enum {
    EZ2_CHARTMIX_OK = 0,
    EZ2_CHARTMIX_NO_FILE,       /* the chart cannot be read or decrypted */
    EZ2_CHARTMIX_NOT_CHART,
    EZ2_CHARTMIX_NO_INDEX,      /* its .ezi is missing or unreadable */
    EZ2_CHARTMIX_TEMPO,
    EZ2_CHARTMIX_MEMORY,
    EZ2_CHARTMIX_STOPPED        /* `stop` was raised */
};

/* THE CHARTS OF ONE FOLDER SHARE NEARLY EVERYTHING (the loudness sweep mixes
 * them one after another): the same samples, and mostly the same mix - a harder
 * chart puts on the keys what an easier one leaves in the backing, and every
 * note sounds here either way. Handed one of these, a render finds the samples
 * already read, and when what it would mix
 * has been mixed before says which chart that was instead (`same_as`). One
 * thread's; another folder's chart empties it. */
typedef struct ez2_chartmix_song ez2_chartmix_song;
ez2_chartmix_song *ez2_chartmix_song_new(void);
void ez2_chartmix_song_free(ez2_chartmix_song *s);

typedef struct ez2_chartmix_opts {
    double seconds;     /* stop the mix here; 0 for the whole song */
    int    ring;        /* every sample to its own end, no stop at the
                         * chart's last record (m40fd20) - a BGM tail */
    int    check_only;  /* resolve the samples and stop: no mix */
    ez2_chartmix_song *song;    /* or null */
    int    tag;         /* with `song`: this chart's name in it, over 0 */
    /* given, the mix is handed over a piece at a time, in order, and `mix`
     * stays null: a piece fits a core's cache, a whole song does not */
    void (*sink)(void *user, const float *lr, size_t frames);
    void  *sink_user;
    const volatile int *stop;   /* or null: looked at before each sample's file */
} ez2_chartmix_opts;

typedef struct ez2_chartmix {
    float  *mix;        /* interleaved stereo at EZ2_CHARTMIX_RATE in 16-bit
                         * units (32768 = full scale), NOT clamped */
    int     same_as;    /* the tag of the chart that sounds the same, with
                         * `mix` null and the counts this chart's own; or 0 */
    size_t  frames;
    double  seconds;    /* the mix's length */
    long    played;     /* notes that sounded */
    long    unmapped;   /* notes with no sample - silent in the game too */
    long    missing;    /* sample files the index names that are not there */
    long    samples;    /* sample files found */
    char    name[65];   /* the chart's title, EZ2_CHART_NAME */
    int     version;
    double  bpm;
    int     tempo_changes;
} ez2_chartmix;

/* Mix `chart_path`. `exe` is the unpacked executable whose key tables
 * decrypt a shipped chart; a user package's plaintext chart needs none (it
 * may be null). EZ2_CHARTMIX_OK, or what stopped it; `out` is freed with
 * ez2_chartmix_free either way. */
int  ez2_chartmix_render(const char *chart_path, const char *exe,
                         const ez2_chartmix_opts *opts, ez2_chartmix *out);
void ez2_chartmix_free(ez2_chartmix *m);
const char *ez2_chartmix_strerror(int rc);

#ifdef __cplusplus
}
#endif

#endif
