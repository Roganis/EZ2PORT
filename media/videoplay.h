/* A movie behind a song: ez2_video_advance, off the frame's thread.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The first picture costs a decoder's whole pipeline and a key frame several
 * times its neighbours. On a cabinet's processor either is a refresh missed,
 * so with `ahead` a thread decodes and queues them and the draw only takes
 * the one its time asks for. Without it every call decodes where it stands:
 * the same picture for the same calls, which a tool or a test wants.
 *
 * media/movie.h is the other one, for the HD pack: by frame number, looping. */
#ifndef EZ2_VIDEOPLAY_H
#define EZ2_VIDEOPLAY_H

#include "video.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_videoplay ez2_videoplay;

/* Takes `v` over, and closes it if this fails (0). */
ez2_videoplay *ez2_videoplay_open(ez2_video *v, int ahead);
void ez2_videoplay_close(ez2_videoplay *p);

/* The first picture at or after `t` seconds, or the latest there is: 1 when it
 * is a new one, 0 when the last still stands, negative on an error. */
int ez2_videoplay_at(ez2_videoplay *p, double t);
/* That picture, RGBA8, good until the next call of _at; 0 before the first. */
const unsigned char *ez2_videoplay_pixels(const ez2_videoplay *p);
int ez2_videoplay_width(const ez2_videoplay *p);
int ez2_videoplay_height(const ez2_videoplay *p);
/* From the start again. The last picture goes. */
void ez2_videoplay_rewind(ez2_videoplay *p);

#ifdef __cplusplus
}
#endif
#endif
