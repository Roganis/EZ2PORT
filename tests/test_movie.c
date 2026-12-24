/* The pack's movie reader (media/movie.h) against a plain decode of the same
 * file: every frame in order, across the loop, after a jump and a restart.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   EZ2_ROOT=... test_movie      any movie of the game's does; skips without */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavutil/time.h>

#include "ez2/vfs.h"
#include "media/movie.h"
#include "media/video.h"

#define KEEP 160

static unsigned long g_sum;
static int g_bad;

static unsigned long sum(const unsigned char *p, int w, int h)
{
    unsigned long s = 5381;
    long i;

    for (i = 0; i < (long)w * h * 4; i++)
        s = s * 33 + p[i];
    return s;
}

static int g_w, g_h;
static void take(void *ctx, const unsigned char *px) { (void)ctx; g_sum = sum(px, g_w, g_h); }

/* the picture for frame n, waiting for a decoder that is not there yet: the
 * test runs far faster than sixty a second */
static unsigned long *g_ref;
static long g_total;

static void want(ez2_movie *m, long n, unsigned long is, const char *what)
{
    int tries;
    int64_t t0 = av_gettime();

    for (tries = 0; g_sum != is && av_gettime() - t0 < 10 * 1000000; tries++) {
        if (tries)
            av_usleep(1000);        /* less is no wait at all on Windows */
        ez2_movie_frame(m, n, take, 0);
    }
    if (g_sum != is) {
        long i, at = -1;

        for (i = 0; i < g_total; i++)
            if (g_ref[i] == g_sum)
                at = i;
        printf("FAIL %s: frame %ld is frame %ld's picture after %.1f s\n", what, n, at,
               (double)(av_gettime() - t0) / 1e6);
        g_bad++;
    }
}

int main(void)
{
    const char *root = getenv("EZ2_ROOT");
    char path[2048];
    unsigned long *ref;
    unsigned char *px;
    ez2_video *v;
    ez2_movie *m;
    long n = 0, i, total;
    int max_h, same = 0;

    if (!root || !ez2_vfs_resolve(root, "system\\modeselect\\bg\\Modeselect_BG.spv", path, sizeof path)) {
        puts("test_movie: no EZ2_ROOT, skipped");
        return 77;
    }
    for (max_h = 0; max_h <= 128; max_h += 128) {
        if (ez2_video_open(path, &v) != EZ2_VIDEO_OK)
            return 1;
        m = ez2_movie_open(path, max_h, 0);
        if (!m)
            return 1;
        g_w = ez2_movie_width(m);
        g_h = ez2_movie_height(m);
        px = (unsigned char *)malloc((size_t)g_w * g_h * 4);
        ref = (unsigned long *)calloc(100000, sizeof *ref);
        for (n = 0; n < 100000 && ez2_video_next(v, px, g_w, g_h, 0) == 1; n++) {
            ref[n] = sum(px, g_w, g_h);
            same += n > 0 && ref[n] == ref[n - 1];
        }
        total = n;
        g_ref = ref;
        g_total = total;
        ez2_video_close(v);
        for (i = 0; i < KEEP; i++)
            want(m, i, ref[i], "in order");
        want(m, 700, ref[700], "a jump");
        for (i = 701; i < 760; i++)
            want(m, i, ref[i], "after the jump");
        want(m, 3, ref[3], "a restart");
        want(m, total - 40, ref[total - 40], "near the end");
        for (i = total - 39; i < total; i++)
            want(m, i, ref[i], "to the end");
        for (i = 0; i < 60; i++)
            want(m, i, ref[i], "round again");
        for (i = 0; i < 40; i++)
            want(m, i, ref[i], "a restart after the loop");
        /* exact: one call a frame, as fast as they go, and each is right -
         * over a jump, the end and the start again */
        ez2_movie_exact(1);
        for (i = 0; i < 400; i++) {
            long f = i < 200 ? i : (total - 300 + i) % total;

            ez2_movie_frame(m, f, take, 0);
            if (g_sum != ref[f]) {
                printf("FAIL exact: frame %ld is another's picture\n", f);
                g_bad++;
                break;
            }
        }
        ez2_movie_exact(0);
        ez2_movie_close(m);
        printf("%dx%d: %ld frames read\n", g_w, g_h, total);
        free(px);
        free(ref);
    }
    printf("test_movie: %s (%d repeated pictures in the file)\n", g_bad ? "FAILED" : "ok", same);
    return g_bad != 0;
}
