/* See media/videoplay.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include <stdlib.h>
#include <string.h>

#include <libavutil/time.h>

#include "ez2/thread.h"
#include "media/videoplay.h"

#define SLOTS  6
#define BEHIND 0.1      /* seconds late before pictures are skipped */

typedef struct { unsigned char *px; double at; } Slot;

struct ez2_videoplay {
    ez2_video *vid;             /* the thread's, once there is one */
    int        w, h, ahead;
    ez2_thread th;
    ez2_mutex  mu;

    /* under mu */
    Slot   slot[SLOTS];
    int    head, count;         /* head: the oldest, the one shown if `held` */
    int    held;
    double need;                /* the time last asked for */
    int    rewind, stop;
};

static int play_run(void *arg)
{
    ez2_videoplay *p = (ez2_videoplay *)arg;
    int ended = 0, errors = 0;

    for (;;) {
        Slot *s = 0;
        double need, now;
        int rc;

        ez2_mutex_lock(&p->mu);
        if (p->stop) {
            ez2_mutex_unlock(&p->mu);
            return 0;
        }
        if (p->rewind) {
            p->rewind = 0;
            ez2_mutex_unlock(&p->mu);
            ended = ez2_video_rewind(p->vid) != EZ2_VIDEO_OK;
            errors = 0;
            continue;
        }
        if (!ended && p->count < SLOTS)
            s = &p->slot[(p->head + p->count) % SLOTS];
        need = p->need;
        ez2_mutex_unlock(&p->mu);
        if (s == 0) {
            av_usleep(1500);
            continue;
        }
        /* the next picture, or past what is already too late to show */
        now = ez2_video_time(p->vid);
        rc = ez2_video_advance(p->vid, now < 0.0 ? 0.0
                                     : need - now > BEHIND ? need : now + 1e-6);
        if (rc <= 0) {          /* the end - or a bad packet, and on to the next */
            ended = rc == 0 || ++errors > 1000;
            continue;
        }
        errors = 0;
        memcpy(s->px, ez2_video_pixels(p->vid), (size_t)p->w * p->h * 4);
        s->at = ez2_video_time(p->vid);
        ez2_mutex_lock(&p->mu);
        if (!p->rewind)
            p->count++;
        ez2_mutex_unlock(&p->mu);
    }
}

static void slots_free(ez2_videoplay *p)
{
    int i;

    for (i = 0; i < SLOTS; i++) {
        free(p->slot[i].px);
        p->slot[i].px = 0;
    }
}

ez2_videoplay *ez2_videoplay_open(ez2_video *v, int ahead)
{
    ez2_videoplay *p;
    int i;

    if (v == 0)
        return 0;
    p = (ez2_videoplay *)calloc(1, sizeof *p);
    if (p == 0) {
        ez2_video_close(v);
        return 0;
    }
    p->vid = v;
    p->w = ez2_video_width(v);
    p->h = ez2_video_height(v);
    /* with no times in the file a picture is a call, which only a call can say */
    if (!ahead || !ez2_video_timed(v))
        return p;
    for (i = 0; i < SLOTS; i++)
        if ((p->slot[i].px = (unsigned char *)malloc((size_t)p->w * p->h * 4)) == 0)
            break;
    if (i == SLOTS && ez2_mutex_init(&p->mu) == 0) {
        p->ahead = ez2_thread_start(&p->th, play_run, p) == 0;
        if (!p->ahead)
            ez2_mutex_free(&p->mu);
    }
    if (!p->ahead)
        slots_free(p);
    return p;
}

void ez2_videoplay_close(ez2_videoplay *p)
{
    if (p == 0)
        return;
    if (p->ahead) {
        ez2_mutex_lock(&p->mu);
        p->stop = 1;
        ez2_mutex_unlock(&p->mu);
        ez2_thread_join(&p->th);
        ez2_mutex_free(&p->mu);
    }
    slots_free(p);
    ez2_video_close(p->vid);
    free(p);
}

int ez2_videoplay_at(ez2_videoplay *p, double t)
{
    int got = 0;

    if (p == 0)
        return EZ2_VIDEO_ERR_ARG;
    if (!p->ahead)
        return ez2_video_advance(p->vid, t);
    ez2_mutex_lock(&p->mu);
    p->need = t;
    while (p->count > p->held && (!p->held || p->slot[p->head].at < t)) {
        if (p->held) {
            p->head = (p->head + 1) % SLOTS;
            p->count--;
        }
        p->held = got = 1;
    }
    ez2_mutex_unlock(&p->mu);
    return got;
}

const unsigned char *ez2_videoplay_pixels(const ez2_videoplay *p)
{
    if (p == 0)
        return 0;
    /* `head` and `held` are only ever moved by this side */
    return !p->ahead ? ez2_video_pixels(p->vid) : p->held ? p->slot[p->head].px : 0;
}

int ez2_videoplay_width(const ez2_videoplay *p)  { return p ? p->w : 0; }
int ez2_videoplay_height(const ez2_videoplay *p) { return p ? p->h : 0; }

void ez2_videoplay_rewind(ez2_videoplay *p)
{
    if (p == 0)
        return;
    if (!p->ahead) {
        ez2_video_rewind(p->vid);
        return;
    }
    ez2_mutex_lock(&p->mu);
    p->rewind = 1;
    p->count = p->held = 0;
    p->need = 0.0;
    ez2_mutex_unlock(&p->mu);
}
