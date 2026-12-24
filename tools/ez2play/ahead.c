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
 *                no disk.
 *
 * Off with warm.c's (a counted run, --fast): the select then loads as it did. */
#include "ez2play.h"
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
} AheadJob;

static struct {
    int       on;
    ez2_mutex mu;
    AheadJob *preview, *charts;         /* the last of each started */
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
    return ahead_flag(&((AheadJob *)job)->stop);
}

static void ahead_free(AheadJob *j)
{
    ezSoundDataFree(j->snd);
    free(j->song);
    free(j);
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
}

void ahead_on(int on)
{
    if (on && !g_ahead.on) {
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
