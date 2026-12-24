/* See media/movie.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include <stdlib.h>
#include <string.h>

#include <libavformat/avformat.h>
#include <libavutil/time.h>

#include "ez2/thread.h"
#include "media/movie.h"
#include "media/video.h"

#define SLOTS 5
#define JUMP  45            /* further ahead than this is a jump, not a skip */

typedef struct { unsigned char *px; long at; int full; } Slot;

struct ez2_movie {
    ez2_video *vid;
    ez2_thread th;
    ez2_mutex  mu;
    int    w, h, stacked;
    double aspect, fps;

    /* under mu. `at` counts pictures without end: the k-th loop's frame n is
     * k * total + n, so a wrap is one step like any other. */
    Slot   slot[SLOTS];
    int    head, count;     /* head: the oldest */
    long   seek;            /* >= 0: start again from here (frame of the file) */
    int    stop, dead;
    long   total;           /* the file's frames; 0 until its end was seen */

    /* the caller's side */
    long   base, last, shown, late;
    int    seeking;         /* a jump was asked for and has not landed */
};

static int g_exact;

void ez2_movie_exact(int on) { g_exact = on; }

static void *movie_free(ez2_movie *m)
{
    int i;

    for (i = 0; i < SLOTS; i++)
        free(m->slot[i].px);
    ez2_video_close(m->vid);
    free(m);
    return 0;
}

static int movie_run(void *arg)
{
    ez2_movie *m = (ez2_movie *)arg;
    long at = 0, in_file = 0, from = 0;
    int empty = 0;

    for (;;) {
        Slot *s = 0;
        int rc;

        ez2_mutex_lock(&m->mu);
        if (m->stop) {
            ez2_mutex_unlock(&m->mu);
            return 0;
        }
        if (m->seek >= 0) {
            from = m->seek;
            m->seek = -1;
            m->count = 0;
            ez2_mutex_unlock(&m->mu);
            /* forward from the start: exact, whatever the key frames are */
            if (in_file > 0 && ez2_video_rewind(m->vid) != EZ2_VIDEO_OK)
                break;
            at = in_file = 0;
            continue;
        }
        if (m->count < SLOTS)
            s = &m->slot[(m->head + m->count) % SLOTS];
        ez2_mutex_unlock(&m->mu);
        if (s == 0) {
            av_usleep(1500);
            continue;
        }
        rc = ez2_video_next(m->vid, at < from ? 0 : s->px, m->w, m->h, m->stacked);
        if (rc < 0)
            break;
        if (rc == 0) {                          /* the end: round again */
            if (in_file == 0 || ++empty > 2)
                break;
            ez2_mutex_lock(&m->mu);
            m->total = in_file;
            ez2_mutex_unlock(&m->mu);
            in_file = 0;
            if (ez2_video_rewind(m->vid) != EZ2_VIDEO_OK)
                break;
            continue;
        }
        empty = 0;
        in_file++;
        if (at++ < from)
            continue;
        ez2_mutex_lock(&m->mu);
        if (m->seek < 0) {
            s->at = at - 1;
            m->count++;
        }
        ez2_mutex_unlock(&m->mu);
    }
    ez2_mutex_lock(&m->mu);
    m->dead = 1;
    ez2_mutex_unlock(&m->mu);
    return 0;
}

ez2_movie *ez2_movie_open(const char *path, int max_h, int stacked)
{
    ez2_movie *m = (ez2_movie *)calloc(1, sizeof *m);
    int i, w, h;

    if (m == 0)
        return 0;
    if (ez2_video_open_ahead(path, &m->vid) != EZ2_VIDEO_OK) {
        free(m);
        return 0;
    }
    w = ez2_video_width(m->vid);
    h = ez2_video_height(m->vid) / (stacked ? 2 : 1);
    m->fps = ez2_video_fps(m->vid);
    if (h <= 0 || m->fps <= 0.0)
        return (ez2_movie *)movie_free(m);
    m->aspect = (double)w / h;
    if (max_h > 0 && h > max_h) {
        w = (int)(m->aspect * max_h + 0.5);
        h = max_h;
    }
    m->w = w;
    m->h = h;
    m->stacked = stacked;
    m->seek = -1;
    m->shown = -1;
    for (i = 0; i < SLOTS; i++) {
        m->slot[i].px = (unsigned char *)malloc((size_t)w * h * 4);
        if (m->slot[i].px == 0)
            return (ez2_movie *)movie_free(m);
    }
    if (ez2_mutex_init(&m->mu) != 0)
        return (ez2_movie *)movie_free(m);
    if (ez2_thread_start(&m->th, movie_run, m) != 0) {
        ez2_mutex_free(&m->mu);
        return (ez2_movie *)movie_free(m);
    }
    return m;
}

void ez2_movie_close(ez2_movie *m)
{
    if (m == 0)
        return;
    ez2_mutex_lock(&m->mu);
    m->stop = 1;
    ez2_mutex_unlock(&m->mu);
    ez2_thread_join(&m->th);
    ez2_mutex_free(&m->mu);
    movie_free(m);
}

int    ez2_movie_width(const ez2_movie *m)  { return m ? m->w : 0; }
int    ez2_movie_height(const ez2_movie *m) { return m ? m->h : 0; }
double ez2_movie_aspect(const ez2_movie *m) { return m ? m->aspect : 0.0; }
double ez2_movie_fps(const ez2_movie *m)    { return m ? m->fps : 0.0; }
long   ez2_movie_late(const ez2_movie *m)   { return m ? m->late : 0; }

int ez2_movie_frame(ez2_movie *m, long n,
                    void (*use)(void *ctx, const unsigned char *rgba), void *ctx)
{
    long want;
    int waits = 0, wait_for = g_exact;

    if (m == 0 || n < 0)
        return 0;
    ez2_mutex_lock(&m->mu);
    want = m->base + n;
    if (m->shown >= 0 && n < m->last) {
        /* Round again. The end was seen long before the draw got there; the
         * last frames may have been skipped, which moves `want` on past them
         * and drops them. */
        if (m->total > 0 && m->last - n > m->total / 2) {
            m->base += m->total;
            want = m->base + n;
        } else {
            want = -1;                          /* a restart */
        }
    }
    if (m->seeking && n >= m->last && n <= m->last + JUMP) {
        /* still on its way there (a slow machine): asking again would only
         * send it back to the start */
        want = m->base + n;
        wait_for = 1;
    } else if (m->shown < 0 || want < 0 || want > m->shown + JUMP) {
        if (m->shown >= 0 || n > 0) {
            m->seek = m->total > 0 ? n % m->total : n;
            m->count = 0;
            m->seeking = 1;
        }
        m->base = 0;
        if (m->total > 0)
            m->base = m->seek >= 0 ? m->seek - n : 0;
        want = m->base + n;
        m->shown = -1;
        wait_for = 1;
    }
    m->last = n;
    for (;;) {
        while (m->count > 1 && m->slot[(m->head + 1) % SLOTS].at <= want) {
            m->head = (m->head + 1) % SLOTS;
            m->count--;
        }
        if (m->count > 0 && m->seek < 0 && m->slot[m->head].at <= want &&
            (!wait_for || m->slot[m->head].at == want || m->count == SLOTS))
            break;
        if (!wait_for || m->dead || ++waits > 3000) {
            if (m->shown < want)
                m->late++;
            ez2_mutex_unlock(&m->mu);
            return 0;
        }
        ez2_mutex_unlock(&m->mu);
        av_usleep(1000);
        ez2_mutex_lock(&m->mu);
    }
    {
        Slot *s = &m->slot[m->head];
        long at = s->at;

        ez2_mutex_unlock(&m->mu);
        /* the slot is ours until it is dropped: the thread writes only past
         * `count`, and only this side moves `head` */
        if (at == m->shown)
            return 0;
        use(ctx, s->px);
        if (at < want)
            m->late++;
        m->shown = at;
        m->seeking = 0;
        return 1;
    }
}
