/* Video decoding, for the BGA's `.spv` movies.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ---- why this is a separate library ---------------------------------------
 *
 * `ez2core` has no dependencies, on purpose: it is what keeps the cipher, the
 * chart parser and the scoring testable on a machine with no graphics and no
 * libraries. This is the one thing that cannot be written that way, so it does
 * not live there. `ez2media` is its own target and only the tools that show
 * video link it.
 *
 * ---- what it decodes ------------------------------------------------------
 *
 * `.spv`, which is **ASF carrying Windows Media Video** — not the unknown
 * format the roadmap once called it, and not the Ogg Theora the `.ogv` files
 * beside it suggest. Surveyed across every one in the shipped tree:
 *
 *     container   ASF
 *     codec       wmv3 x112, wmv2 x30, wmv1 x30
 *     size        256x256, all 162 of them
 *     frame rate  30 x86, 24 x41, 60 x34, 29.97 x1
 *     audio       none, in any of them
 *
 * The binary asks for `.spv` ten times and `.ogv` never (`%s\Video\%s\%s.spv`
 * @0x48e27c and eight `bg\*.spv`), so the `.ogv` files are not the game's.
 * WMV1/2/3 is why this needs libavcodec rather than a small decoder: there is
 * no standalone WMV library worth having.
 *
 * ---- the shape of the API -------------------------------------------------
 *
 * A BGA is played FORWARD against the song clock and never scrubbed, so the
 * interface is "advance to time t", not "give me frame n". Decoding forward is
 * what the codec is good at; seeking a WMV backwards is not, and nothing in
 * the game asks for it. `ez2_video_rewind` exists for looping, which the
 * screens' backgrounds do.
 *
 * Pixels come out RGBA8, top-down, which is what the texture seam takes.
 */
#ifndef EZ2_VIDEO_H
#define EZ2_VIDEO_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_video ez2_video;

/* Open and find the video stream. Returns 0, or a negative ez2_video_err. */
int  ez2_video_open(const char *path, ez2_video **out);

/* The same, for a movie that will play behind a song: a thread of its own
 * reads the whole file into memory from the moment it opens, so a busy disk
 * holds up that thread and not the frame. Falls back to ez2_video_open. */
int  ez2_video_open_ahead(const char *path, ez2_video **out);
void ez2_video_close(ez2_video *v);

int         ez2_video_width(const ez2_video *v);
int         ez2_video_height(const ez2_video *v);
double      ez2_video_duration(const ez2_video *v);   /* seconds, 0 if unknown */
double      ez2_video_fps(const ez2_video *v);        /* 0 if unknown */
const char *ez2_video_codec(const ez2_video *v);      /* "wmv3", ... */
/* NEW. The decoder's pixel format ("yuv420p", ...) - what decides whether a
 * theme's movie can be copied as it is (the editor's movie import). */
const char *ez2_video_pixfmt(const ez2_video *v);

/* Decode forward until the current frame covers `t` seconds. Returns 1 if a
 * new frame was decoded, 0 if the current one already covered `t` or the
 * stream ended, negative on error. Asking for a time in the past does NOT
 * rewind - use ez2_video_rewind. */
int ez2_video_advance(ez2_video *v, double t);

/* One frame forward, scaled to w x h, into `out` (w*h*4, RGBA8, top-down);
 * `out` 0 decodes and drops it. With `stacked` the picture's lower half is
 * the upper half's alpha. 1 = got one, 0 = the end, negative = error. For a
 * reader that counts frames (media/movie.h); do not mix with _advance. */
int ez2_video_next(ez2_video *v, unsigned char *out, int w, int h, int stacked);

/* The current frame: width*height*4 bytes, RGBA8, top-down. Null before the
 * first successful advance. */
const unsigned char *ez2_video_pixels(const ez2_video *v);

/* The current frame's presentation time in seconds, or -1 before the first. */
double ez2_video_time(const ez2_video *v);
/* Whether the file gives its pictures times. */
int ez2_video_timed(const ez2_video *v);

/* Back to the start, for a looping background. Returns 0 on success. */
int ez2_video_rewind(ez2_video *v);

enum ez2_video_err {
    EZ2_VIDEO_OK        =  0,
    EZ2_VIDEO_ERR_ARG   = -1,
    EZ2_VIDEO_ERR_OPEN  = -2,   /* not a media file, or unreadable */
    EZ2_VIDEO_ERR_NOVID = -3,   /* opened, but carries no video stream */
    EZ2_VIDEO_ERR_CODEC = -4,   /* no decoder for it */
    EZ2_VIDEO_ERR_MEM   = -5,
    EZ2_VIDEO_ERR_DECODE = -6
};

const char *ez2_video_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_VIDEO_H */
