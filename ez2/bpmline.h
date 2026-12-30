/* A chart's tempo as its player meets it: from the first note to the last.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PORT'S OWN, for the song select: the notes fall by the tempo, so a player who
 * knows its changes can choose a speed for them. Most charts have none. Of those that
 * do, nearly all have a dozen moves or fewer, which a line shows; the few others have
 * from two to four dozen, and what helps is which tempos the song is played at most.
 *
 * What nobody sees is not counted: a change under a fiftieth, a tempo gone within
 * two frames (the charts' "warps", 999999 BPM and the like), and all there is before
 * the first note and after the last. */
#ifndef EZ2_BPMLINE_H
#define EZ2_BPMLINE_H

#include "chart.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_BPMLINE_MAX   96    /* stretches */
#define EZ2_BPMLINE_MOVES 12    /* the most a line has; a quick slide is one */
#define EZ2_BPMLINE_TOP   3

enum { EZ2_BPMLINE_NONE, EZ2_BPMLINE_LINE, EZ2_BPMLINE_TOPS };

typedef struct ez2_bpmline {
    int    kind;
    double seconds;                     /* first note to last */
    int    n, moves;
    struct { float at, bpm; } seg[EZ2_BPMLINE_MAX];     /* from `at` seconds on */
    int    tops;                        /* the tempos by how long they last, longest first */
    struct { float bpm, part; } top[EZ2_BPMLINE_TOP];   /* `part` of the whole, 0..1 */
} ez2_bpmline;

/* `lanes`: the tracks played (ez2_mode_lanes). */
void ez2_bpmline_make(const ez2_chart *c, const int *lanes, int n_lanes, ez2_bpmline *out);

#ifdef __cplusplus
}
#endif

#endif
