/* ez2play/ahead.c - the song select's songs, read while the list moves.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * What a song brings when the cursor lands on it came from the disk between
 * two frames: its preview, three and a half megabytes, forty milliseconds and
 * up to half a second on a hard disk; its folder, for the charts. Here a
 * thread reads them. The discs go the texture prefetch's way (select.c).
 *
 *   the preview  asked for once the cursor rests a moment, taken when the
 *                game's own dwell is over and it is there;
 *   the charts   of the songs round the cursor, looked for and forgotten: the
 *                system remembers the folders, and the select's own look costs
 *                no disk;
 *   the pairs    which difficulties of the cursor's song two players can play
 *                side by side (ez2/chartpair.h): every chart of it is read and
 *                compared, twenty milliseconds and more;
 *   the tempo    of the cursor's chart from its first note to its last
 *                (ez2/bpmline.h).
 *
 * Off with warm.c's (a counted run, --fast): the select then loads as it did. */
#include "ez2play.h"
#include "../../ez2/bpmline.h"
#include "../../ez2/chartpair.h"
#include "../../ez2/thread.h"

typedef struct AheadJob {
    struct AheadJob *prev;              /* told to stop; this one's thread joins it */
    ez2_thread      th;
    int             stop, done;         /* under g_ahead.mu */
    char            root[1024];
    char            path[2048];         /* the preview, under the root if `rel` */
    int             rel;
    EzSoundData    *snd;
    char            mode[32];
    ez2_song_entry *song;               /* whose charts */
    int             n;
    char          (*tier)[1024];        /* a song's charts, "" where it has none */
    ez2_mode        layout;
    unsigned char   fits[EZ2_SONGDB_STEPS][EZ2_SONGDB_STEPS];
    char            chart[1024];        /* whose tempo */
    ez2_bpmline     line;
} AheadJob;

static struct {
    int       on;
    ez2_mutex mu;
    AheadJob *preview, *charts, *pairs, *tempo; /* the last of each started */
} g_ahead;

static int ahead_flag(const int *flag)
{
    int v;

    ez2_mutex_lock(&g_ahead.mu);
    v = *flag;
    ez2_mutex_unlock(&g_ahead.mu);
    return v;
}

static void ahead_set(int *flag)
{
    ez2_mutex_lock(&g_ahead.mu);
    *flag = 1;
    ez2_mutex_unlock(&g_ahead.mu);
}

static int ahead_stopped(void *job)
{
    if (!g_ahead.on)
        return 0;
    return ahead_flag(&((AheadJob *)job)->stop);
}

static void ahead_free(AheadJob *j)
{
    ezSoundDataFree(j->snd);
    free(j->song);
    free(j->tier);
    free(j);
}

static void ahead_match(AheadJob *j)
{
    ez2_chart c[EZ2_SONGDB_STEPS];
    ez2_ezi e[EZ2_SONGDB_STEPS];
    int have[EZ2_SONGDB_STEPS] = { 0 }, lanes[EZ2_MAX_LANES], n, a, b;

    n = ez2_mode_lanes(j->layout, lanes, EZ2_MAX_LANES);
    for (a = 0; a < EZ2_SONGDB_STEPS && !ahead_stopped(j); a++)
        have[a] = j->tier[a][0] && chart_sounds(j->tier[a], g_game_exe, &c[a], &e[a]);
    for (a = 0; a < EZ2_SONGDB_STEPS; a++) {
        j->fits[a][a] = 1;
        for (b = a + 1; b < EZ2_SONGDB_STEPS && !ahead_stopped(j); b++)
            if (have[a] && have[b]) {
                ez2_chart_pair p;

                ez2_chart_pair_match(&c[a], &e[a], &c[b], &e[b], lanes, n, 0, &p);
                j->fits[a][b] = j->fits[b][a] = (unsigned char)p.fits;
            }
    }
    for (a = 0; a < EZ2_SONGDB_STEPS; a++)
        if (have[a]) {
            ez2_chart_free(&c[a]);
            ez2_ezi_free(&e[a]);
        }
}

static void ahead_line(AheadJob *j)
{
    int lanes[EZ2_MAX_LANES], n = ez2_mode_lanes(j->layout, lanes, EZ2_MAX_LANES);
    size_t size = 0;
    unsigned char *bytes = ez2_file_read_decrypted(j->chart, g_game_exe, EZ2_KEY_EZ, &size);
    ez2_chart c;

    if (bytes && !ahead_stopped(j) && ez2_chart_parse(bytes, size, &c) == EZ2_CHART_OK) {
        ez2_bpmline_make(&c, lanes, n, &j->line);
        ez2_chart_free(&c);
    }
    free(bytes);
}

static int ahead_run(void *arg)
{
    AheadJob *j = (AheadJob *)arg;
    int i;

    if (j->prev) {
        ez2_thread_join(&j->prev->th);
        ahead_free(j->prev);
        j->prev = 0;
    }
    if (j->path[0] && !ahead_stopped(j)) {
        char at[2048];

        if (!j->rel)
            j->snd = ezSoundRead(j->path, ahead_stopped, j);
        else if (ez2_vfs_resolve(j->root, j->path, at, sizeof at))
            j->snd = ezSoundRead(at, ahead_stopped, j);
    }
    for (i = 0; i < j->n && !ahead_stopped(j); i++) {
        ez2_song_chart out[EZ2_SONGDB_STEPS];

        ez2_songdb_charts(j->root, &j->song[i], j->mode, 1, out, EZ2_SONGDB_STEPS);
    }
    if (j->tier)
        ahead_match(j);
    if (j->chart[0] && !ahead_stopped(j))
        ahead_line(j);
    ahead_set(&j->done);
    return 0;
}

static void ahead_end(AheadJob **at)
{
    if (!*at)
        return;
    ahead_set(&(*at)->stop);
    ez2_thread_join(&(*at)->th);        /* which has joined those before it */
    ahead_free(*at);
    *at = 0;
}

/* Both, now: the select is left, or what they read is about to change. */
void ahead_stop(void)
{
    ahead_end(&g_ahead.preview);
    ahead_end(&g_ahead.charts);
    ahead_end(&g_ahead.pairs);
    ahead_end(&g_ahead.tempo);
}

void ahead_on(int on)
{
    if (on && !g_ahead.on) {
        if (g_ahead.pairs) {            /* one worked out without a thread */
            ahead_free(g_ahead.pairs);
            g_ahead.pairs = 0;
        }
        if (g_ahead.tempo) {
            ahead_free(g_ahead.tempo);
            g_ahead.tempo = 0;
        }
        g_ahead.on = ez2_mutex_init(&g_ahead.mu) == 0;
        if (g_ahead.on)
            ez2_before_change_set(EZ2_READER_SONGS, ahead_stop);
    } else if (!on && g_ahead.on) {
        ahead_stop();
        ez2_before_change_set(EZ2_READER_SONGS, 0);
        ez2_mutex_free(&g_ahead.mu);
        g_ahead.on = 0;
    }
}

/* In the place of the last, which stops; nothing waits for it to. */
static int ahead_go(AheadJob **at, AheadJob *j)
{
    j->prev = *at;
    if (j->prev)
        ahead_set(&j->prev->stop);
    if (ez2_thread_start(&j->th, ahead_run, j) == 0) {
        *at = j;
        return 1;
    }
    j->prev = 0;
    ahead_free(j);
    ahead_end(at);
    return 0;
}

/* `path` whole, or with a root under it. 0 when nobody will read it. */
int ahead_preview(const char *root, const char *path)
{
    AheadJob *j = g_ahead.on ? (AheadJob *)calloc(1, sizeof *j) : 0;

    if (!j)
        return 0;
    snprintf(j->root, sizeof j->root, "%s", root ? root : "");
    snprintf(j->path, sizeof j->path, "%s", path);
    j->rel = root != 0;
    return ahead_go(&g_ahead.preview, j);
}

/* The cursor has moved: what is being read is for nothing. */
void ahead_preview_drop(void)
{
    if (g_ahead.preview)
        ahead_set(&g_ahead.preview->stop);
}

/* 1 with the preview asked for last in `*out` (0: it has none), 0 while it is
 * being read, -1 when nobody reads it: load it yourself. */
int ahead_preview_take(EzSound **out)
{
    AheadJob *j = g_ahead.preview;

    *out = 0;
    if (!j || ahead_flag(&j->stop))
        return -1;
    if (!ahead_flag(&j->done))
        return 0;
    *out = ezSoundFromData(j->snd);
    j->snd = 0;
    ahead_end(&g_ahead.preview);
    return 1;
}

/* The folders of `n` songs, the first first. */
void ahead_charts(const char *root, const char *mode_name, const ez2_song_entry *const *e, int n)
{
    AheadJob *j = g_ahead.on && root && n > 0 ? (AheadJob *)calloc(1, sizeof *j) : 0;

    if (!j)
        return;
    j->song = (ez2_song_entry *)malloc((size_t)n * sizeof *j->song);
    if (!j->song) {
        free(j);
        return;
    }
    for (j->n = 0; j->n < n; j->n++)
        j->song[j->n] = *e[j->n];
    snprintf(j->root, sizeof j->root, "%s", root);
    snprintf(j->mode, sizeof j->mode, "%s", mode_name);
    ahead_go(&g_ahead.charts, j);
}

/* The charts of one song, by tier; then which go together. `wait` for it: 1
 * with the answer, 0 while it is being worked out, -1 when nobody asked. With no thread to ask it is
 * worked out here and now. */
void ahead_pairs(const char tier[EZ2_SONGDB_STEPS][1024], ez2_mode layout)
{
    AheadJob *j = (AheadJob *)calloc(1, sizeof *j);

    if (j)
        j->tier = (char (*)[1024])malloc(sizeof(char[EZ2_SONGDB_STEPS][1024]));
    if (!j || !j->tier) {
        free(j);
        return;
    }
    memcpy(j->tier, tier, sizeof(char[EZ2_SONGDB_STEPS][1024]));
    j->layout = layout;
    ez2_file_prime_keys(g_game_exe);    /* not from two threads at once */
    if (g_ahead.on) {
        ahead_go(&g_ahead.pairs, j);
        return;
    }
    if (g_ahead.pairs)
        ahead_free(g_ahead.pairs);
    ahead_match(j);
    j->done = 1;
    g_ahead.pairs = j;
}

int ahead_pairs_take(unsigned char fits[EZ2_SONGDB_STEPS][EZ2_SONGDB_STEPS], int wait)
{
    AheadJob *j = g_ahead.pairs;

    if (!j)
        return -1;
    if (g_ahead.on) {
        if (!wait && !ahead_flag(&j->done))
            return 0;
        ez2_thread_join(&j->th);
    }
    memcpy(fits, j->fits, sizeof j->fits);
    ahead_free(j);
    g_ahead.pairs = 0;
    return 1;
}

/* One chart's tempo, as the pairs are asked for and taken. */
void ahead_tempo(const char *path, ez2_mode mode)
{
    AheadJob *j = (AheadJob *)calloc(1, sizeof *j);

    if (!j)
        return;
    snprintf(j->chart, sizeof j->chart, "%s", path);
    j->layout = mode;
    ez2_file_prime_keys(g_game_exe);
    if (g_ahead.on) {
        ahead_go(&g_ahead.tempo, j);
        return;
    }
    if (g_ahead.tempo)
        ahead_free(g_ahead.tempo);
    ahead_line(j);
    j->done = 1;
    g_ahead.tempo = j;
}

int ahead_tempo_take(ez2_bpmline *out)
{
    AheadJob *j = g_ahead.tempo;

    if (!j)
        return -1;
    if (g_ahead.on) {
        if (!ahead_flag(&j->done))
            return 0;
        ez2_thread_join(&j->th);
    }
    *out = j->line;
    ahead_free(j);
    g_ahead.tempo = 0;
    return 1;
}
