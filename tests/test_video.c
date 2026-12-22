/* The .spv decoder, with no window in the way.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHY THIS EXISTS BESIDE `bga_video`. That test renders a movie frame through
 * the platform layer, which means it needs a display, and on a headless box -
 * a build machine, CI, or the WINDOWS cross build under wine, where SDL cannot
 * reach a video driver at all - it skips. So until now nothing checked the
 * DECODER anywhere those run, and the decoder is the half with a library
 * behind it and the half most likely to be missing or misconfigured.
 *
 * This needs no window, no GL and no audio: open a file, decode forward, look
 * at the pixels. It is how the Windows build's video path was verified without
 * a Windows machine.
 *
 * Point EZ2_SPV at a movie, or EZ2_ROOT at the game and it finds one. Skips
 * (77) with neither, and when the build has no ffmpeg.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef EZ2_HAVE_VIDEO
int main(void)
{
    printf("SKIP: built without ffmpeg, so there is no decoder to test\n");
    return 77;
}
#else

#include "../media/video.h"
#include "../ez2/vfs.h"

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* The first .spv under <root>/video/<something>/. Any one will do - what is
 * being tested is the decoder, not a particular movie - so this takes the
 * first rather than naming one, and prints which it took. */
static int find_a_movie(const char *root, char *out, size_t n)
{
    char videodir[1024];
    char dirs[64][1024];
    int count, i;

    if (!ez2_vfs_child(root, "video", videodir, sizeof videodir))
        return 0;

    /* ez2_vfs_children_ext lists FILES by extension; the movies are one
     * directory down, so walk the song folders and ask each for its .spv. */
    count = ez2_vfs_children_ext(videodir, "", &dirs[0][0], sizeof dirs[0], 64);
    for (i = 0; i < count; i++)
        if (ez2_vfs_child_ext(dirs[i], ".spv", out, n))
            return 1;
    return 0;
}

int main(void)
{
    const char *path = getenv("EZ2_SPV");
    const char *root = getenv("EZ2_ROOT");
    char found[1024];
    ez2_video *v = 0;
    const unsigned char *px;
    int rc, w, h, i, nonzero = 0;
    double t0;

    if (!path && root && find_a_movie(root, found, sizeof found))
        path = found;
    if (!path) {
        printf("SKIP: set EZ2_SPV to a movie, or EZ2_ROOT to the game\n");
        return 77;
    }
    printf("      %s\n", path);

    rc = ez2_video_open(path, &v);
    check(rc == EZ2_VIDEO_OK && v != 0,
          "an .spv opens - ASF carrying WMV, which is the one thing in the "
          "port that needs a codec library");
    if (rc != EZ2_VIDEO_OK || !v) {
        printf("      %s\n", ez2_video_strerror(rc));
        printf("FAILED\n");
        return 1;
    }

    w = ez2_video_width(v);
    h = ez2_video_height(v);
    printf("      %dx%d %s, %.2f fps, %.2f s\n", w, h, ez2_video_codec(v),
           ez2_video_fps(v), ez2_video_duration(v));

    /* EVERY movie in the shipped tree is 256x256 (media/video.h surveyed all
     * 162), so a size that is not that means the wrong stream was picked. */
    check(w == 256 && h == 256,
          "256x256, which every one of the shipped movies is - a different "
          "size would mean the wrong stream was chosen");

    check(ez2_video_pixels(v) == 0,
          "no pixels before the first advance, rather than a stale buffer");

    rc = ez2_video_advance(v, 0.0);
    check(rc >= 0, "the first frame decodes");
    px = ez2_video_pixels(v);
    check(px != 0, "and there are pixels behind it");

    if (px) {
        /* NOT a checksum - the point is that real image data came out rather
         * than a zeroed buffer, which is what a decoder that opened and then
         * silently did nothing would leave. Alpha is skipped: RGBA from
         * swscale has alpha 255 everywhere, so counting it would pass on a
         * black frame. */
        for (i = 0; i < w * h; i++)
            if (px[i * 4] | px[i * 4 + 1] | px[i * 4 + 2]) {
                nonzero++;
            }
        check(nonzero > w * h / 100,
              "the frame is a picture, not a zeroed buffer - more than 1% of "
              "its pixels are non-black");
    }

    t0 = ez2_video_time(v);
    check(t0 >= 0.0, "the frame carries a presentation time");

    rc = ez2_video_advance(v, 1.0);
    check(rc >= 0 && ez2_video_time(v) >= t0,
          "advancing a second moves forward, and never backwards");

    /* Asking for a time already covered must NOT rewind - the header says so,
     * and a BGA that jittered backwards on a repeated clock read would be a
     * very confusing bug to chase from the screen. */
    {
        double t1 = ez2_video_time(v);

        ez2_video_advance(v, t1 - 0.5);
        check(ez2_video_time(v) == t1,
              "asking for a time already covered holds the frame rather than "
              "seeking backwards");
    }

    check(ez2_video_rewind(v) == 0 && ez2_video_advance(v, 0.0) >= 0,
          "and a rewind puts it back at the start, which is what a looping "
          "screen background needs");

    /* THE READ-AHEAD IS THE SAME MOVIE: every frame of both, side by side,
     * and a rewind through its own seek. */
    {
        ez2_video *a = 0;
        int same = 1, frames = 0;
        double at;

        check(ez2_video_open_ahead(path, &a) == EZ2_VIDEO_OK && a != 0,
              "it opens through the read-ahead");
        ez2_video_rewind(v);
        for (at = 0.0; a && same && at < ez2_video_duration(v); at += 1.0 / 30.0) {
            int r1 = ez2_video_advance(v, at), r2 = ez2_video_advance(a, at);

            same = r1 == r2 && ez2_video_time(v) == ez2_video_time(a) &&
                   memcmp(ez2_video_pixels(v), ez2_video_pixels(a),
                          (size_t)w * (size_t)h * 4) == 0;
            frames++;
        }
        check(same && frames > 30, "and shows the same picture at every step to the end");
        check(ez2_video_rewind(a) == 0 && ez2_video_advance(a, 0.0) >= 0 &&
              ez2_video_time(a) == t0, "and rewinds");
        ez2_video_close(a);
        /* closed while the file is still coming in */
        if (ez2_video_open_ahead(path, &a) == EZ2_VIDEO_OK)
            ez2_video_close(a);
        a = 0;
        check(ez2_video_open_ahead("/no/such/movie.spv", &a) != EZ2_VIDEO_OK && a == 0,
              "a movie that is not there fails cleanly");
    }

    ez2_video_close(v);
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
#endif
