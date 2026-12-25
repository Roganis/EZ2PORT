/* chartpair.h - two charts of one song, played side by side.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The original's two players share one chart. The port lets 2P play another
 * difficulty of the song, and what makes that work is how the charts of a song
 * are made: each is the whole arrangement, note for note, and a difficulty only
 * says which of its sounds a player has to press and which play by themselves.
 * Over the library's 3684 pairs that is so for nine in ten; the rest have
 * another tempo map or another arrangement, and are two songs to the ear.
 *
 * So: the backing is the first chart's, less what the second player presses.
 * What the first player presses is no backing of the first chart to begin with.
 */
#ifndef EZ2_CHARTPAIR_H
#define EZ2_CHARTPAIR_H

#include "chart.h"
#include "ezi.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_PAIR_MS     3.0     /* the same sound, the same moment */
#define EZ2_PAIR_DRIFT  5.0     /* how far apart the two clocks may run */
#define EZ2_PAIR_SHARED 80      /* percent of the sounds both must have */

typedef struct ez2_chart_pair {
    int    sounds;      /* both charts' together */
    int    shared;      /* of them, those with a partner in the other */
    int    taken;       /* backing of `a` that `b`'s player presses */
    double drift_ms;    /* the clocks' largest difference; < 0: other units */
    int    fits;
} ez2_chart_pair;

/* `lanes` are the tracks a player presses, the same on both charts. With
 * `take`, and only when the two fit, the backing notes of `a` that are keys of
 * `b` become records without a sound (EZ2_NOTE_MARK): they keep their tick, so
 * the chart ends where it did. Before any note order is applied. */
void ez2_chart_pair_match(ez2_chart *a, const ez2_ezi *ea,
                          const ez2_chart *b, const ez2_ezi *eb,
                          const int *lanes, int lane_count, int take,
                          ez2_chart_pair *out);

/* One sample table for both: `a` gains `b`'s samples it has not, under free
 * numbers, and `b`'s notes are renumbered to it. Two charts of a song sit in
 * one folder, so a name means the same file in both. 0, or -1 (no memory, no
 * free number) with `a` and `b` as they were. */
int  ez2_chart_pair_merge(ez2_ezi *a, ez2_chart *b, const ez2_ezi *eb);

#ifdef __cplusplus
}
#endif

#endif
