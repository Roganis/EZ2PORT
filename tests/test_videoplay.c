/* The movie behind a song (media/videoplay.h): the thread's pictures against
 * the ones the draw would have decoded itself, the end, a rewind, and closing
 * in the middle.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 *   EZ2_ROOT=... test_videoplay [movie]    skips without either */
#include <stdio.h>
#include <stdlib.h>

#include <libavutil/time.h>

#include "ez2/vfs.h"
#include "media/videoplay.h"

#define N 240

static unsigned long sum(const ez2_videoplay *p)
{
    const unsigned char *px = ez2_videoplay_pixels(p);
    long i, n = (long)ez2_videoplay_width(p) * ez2_videoplay_height(p) * 4;
    unsigned long s = 5381;

    for (i = 0; px && i < n; i++)
        s = s * 33 + px[i];
    return px ? s : 0;
}

static ez2_videoplay *open_it(const char *path, int ahead)
{
    ez2_video *v = 0;

    return ez2_video_open_ahead(path, &v) == EZ2_VIDEO_OK ? ez2_videoplay_open(v, ahead) : 0;
}

/* The picture at t, asked until it is there: a test does not wait for 60 Hz. */
static int comes(ez2_videoplay *p, double t, unsigned long is)
{
    int64_t t0 = av_gettime();

    do {
        ez2_videoplay_at(p, t);
        if (sum(p) == is)
            return 1;
        av_usleep(1000);
    } while (av_gettime() - t0 < 5 * 1000000);
    return 0;
}

int main(int argc, char **argv)
{
    static unsigned long ref[N];
    char dir[2048], path[2048];
    const char *root = getenv("EZ2_ROOT");
    ez2_videoplay *p;
    int i, bad = 0, moved = 0;

    if (argc > 1)
        snprintf(path, sizeof path, "%s", argv[1]);
    else if (!root || !ez2_vfs_path(dir, sizeof dir, root, "system", "modeselect", "bg", (const char *)0) ||
             !ez2_vfs_child_ext(dir, ".spv", path, sizeof path)) {
        printf("skipped: no game\n");
        return 0;
    }
    p = open_it(path, 0);
    if (!p) { printf("FAIL %s does not open\n", path); return 1; }
    for (i = 0; i < N; i++) {
        ez2_videoplay_at(p, i / 60.0);
        ref[i] = sum(p);
        moved += i && ref[i] != ref[i - 1];
    }
    ez2_videoplay_close(p);
    if (moved < 10) { printf("FAIL %s stands still\n", path); return 1; }

    p = open_it(path, 1);
    for (i = 0; i < N; i++)
        if (!comes(p, i / 60.0, ref[i])) { printf("FAIL picture %d\n", i); bad++; break; }
    ez2_videoplay_rewind(p);
    if (ez2_videoplay_pixels(p)) { printf("FAIL a picture after a rewind\n"); bad++; }
    for (i = 0; i < 60; i++)
        if (!comes(p, i / 60.0, ref[i])) { printf("FAIL picture %d, second time\n", i); bad++; break; }
    /* past the end the last picture stays */
    for (i = 0; i < 300; i++) { ez2_videoplay_at(p, 1e6); av_usleep(1000); }
    if (!ez2_videoplay_pixels(p)) { printf("FAIL nothing at the end\n"); bad++; }
    ez2_videoplay_close(p);
    for (i = 0; i < 20; i++) {          /* closed at any moment */
        p = open_it(path, 1);
        av_usleep(i * 700);
        if (i & 1) ez2_videoplay_rewind(p);
        ez2_videoplay_close(p);
    }
    printf(bad ? "FAILED\n" : "PASSED, %d pictures\n", moved);
    return bad != 0;
}
