/* A movie that stands in for an animated screen: decoded AHEAD, on a thread.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * media/video.h decodes on the caller's thread, which is right for the
 * game's own 256x256 movies. The HD pack's are whole screens at 60 frames a
 * second, so their pictures are decoded, scaled to the size they are shown
 * at and queued by a thread, and the draw only takes the one it needs. The
 * loop costs nothing at the seam: the thread is past it before the draw is.
 *
 * The caller asks by FRAME NUMBER, never by time: a clip's frame is the
 * game's own 60 Hz count, so the movie cannot drift from what surrounds it. */
#ifndef EZ2_MOVIE_H
#define EZ2_MOVIE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_movie ez2_movie;

/* `max_h`: pictures taller than this are scaled down to it (0: never) - a
 * 480-line cabinet then uploads 480 lines. `stacked`: the file's lower half
 * is the upper half's alpha. Returns 0 when it cannot be opened. */
ez2_movie *ez2_movie_open(const char *path, int max_h, int stacked);
void ez2_movie_close(ez2_movie *m);

int    ez2_movie_width(const ez2_movie *m);
int    ez2_movie_height(const ez2_movie *m);
double ez2_movie_aspect(const ez2_movie *m);   /* the file's, unscaled */
double ez2_movie_fps(const ez2_movie *m);

/* The picture for frame `n` of the movie (its own rate). `n` going back is a
 * loop or a restart. A new picture is copied out through `use`, called under
 * no lock: returns 1 when it was, 0 when the last one still stands - `n` has
 * not moved on, or the decoder is late and the old picture holds. The first
 * picture and a jump WAIT, so a screen never opens on nothing. */
int ez2_movie_frame(ez2_movie *m, long n,
                    void (*use)(void *ctx, const unsigned char *rgba), void *ctx);
/* Every call WAITS for the frame it names (1), or keeps the last picture when
 * the decoder is late (0, the default). For a run that no screen paces - a
 * test, the editor's own clock - where frames outrun any decoder and the same
 * frame must be the same picture every time. All movies; set it before play. */
void ez2_movie_exact(int on);
/* How many calls found the decoder late (diagnostics). */
long ez2_movie_late(const ez2_movie *m);

#ifdef __cplusplus
}
#endif
#endif
