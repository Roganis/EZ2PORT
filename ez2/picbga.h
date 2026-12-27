/* A background made of pictures: BMS's own kind, three tracks of picture
 * changes over the song.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A bmson names its background as events on three lists: `bga_events` (the
 * picture itself), `layer_events` (drawn over it, see-through) and
 * `poor_events` (shown in place of both for a moment after a miss). The
 * importers write them to a package as `ez2bga.txt`, named by song.ini's
 * `[Bga] Pictures`:
 *
 *     picture 1 ez2bga0001.png     a file of the package, and its number
 *     base  1234 1                 from 1234 ms: picture 1
 *     layer 1234 2
 *     miss  0 3
 *
 * Number 0, or one no `picture` line has, takes the track's picture away.
 * This half is the file and the clock; scene/bga.c draws it. */
#ifndef EZ2_PICBGA_H
#define EZ2_PICBGA_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { EZ2_PICBGA_BASE, EZ2_PICBGA_LAYER, EZ2_PICBGA_MISS, EZ2_PICBGA_TRACKS };

/* how long a miss shows its picture */
#define EZ2_PICBGA_MISS_SECONDS 0.5

typedef struct { int id; char file[256]; } ez2_picbga_pic;
typedef struct { double at; int pic, order; } ez2_picbga_event;  /* pic: index, -1 = none */

typedef struct {
    ez2_picbga_pic   *pic;
    int               npic;
    ez2_picbga_event *ev[EZ2_PICBGA_TRACKS];     /* by time */
    int               nev[EZ2_PICBGA_TRACKS];
} ez2_picbga;

/* 1 when the text has at least one event that shows a picture. */
int  ez2_picbga_parse(const char *text, size_t n, ez2_picbga *out);
void ez2_picbga_free(ez2_picbga *p);

/* The track's event in force at `seconds`, or -1 before its first. */
int  ez2_picbga_at(const ez2_picbga *p, int track, double seconds);

/* 1 for a file name that is a movie's / a still picture's. */
int  ez2_picbga_is_movie(const char *file);
int  ez2_picbga_is_picture(const char *file);

#ifdef __cplusplus
}
#endif

#endif
