/* The note-order options — the random lane shuffles.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THIS IS IN THE "MUST BE EXACT" COLUMN (../../docs/PORTING.md 4d), because it
 * decides which lane a note is in: the same chart played with the same inputs
 * diverges if the shuffle does. It consumes ez2_rng, which is exact, and every
 * reduction here is `% n` with the game's modulo bias left intact.
 *
 * Seven passes went into finding this; ../../docs/PORT-ROADMAP.md ("The
 * note-order options") carries the working, the dead ends, and what is still
 * unread. The short version, read from EZ2DJMainGameDirector::pickTwoLanes
 * @0x421680 and the transform @0x421c60..0x421dbc:
 *
 * ---- it is a per-step SWAP of two lanes, not a permutation ----------------
 *
 * Each step draws two lane indices, rejects the draw if it is unusable, and
 * SWAPS the notes of the two lanes' tracks over that step's tick window. The
 * original does the swap as three moves through track 21 as scratch
 * (`move(ta,21); move(tb,ta); move(21,tb)`, all @0x421510). This module swaps
 * directly - the result is identical, and borrowing track 21 is a detail of
 * the original's note storage rather than of the shuffle. See the roadmap on
 * why track 21 is a questionable temporary to imitate.
 *
 * ---- THREE strategies, chosen by mode and two globals --------------------
 *
 *     mode 4 or 8  ->  g_1b2ef38 ? HALF : PLAIN
 *     otherwise    ->  g_1b2ebbc ? INNER : PLAIN
 *
 * with `n` the lane count and `off` a base offset:
 *
 *   PLAIN   first = rand() % n + off,      second = rand() % n
 *   INNER   first = rand() % (n-2) + off,  second = rand() % (n-2) + off
 *   HALF    a = rand() % n,                second = rand() % n / 2,
 *                                          plus n/2 when a >= n/2
 *
 * HALF always lands both picks in the SAME HALF of the keyboard, which is what
 * the option set calls `HRANDOM`. INNER's `n-2` drops two lanes from the draw
 * arithmetically - the same exclusion the veto below does by id, done cheaply
 * for a lane order that keeps the two at the end.
 *
 * ---- the rejections ------------------------------------------------------
 *
 * A draw is rejected when the two lane indices are equal, when their TRACKS are
 * equal, when either lane's control id is vetoed (see ez2_note_order_locked),
 * or when either repeats the previous step's lane. Each rejection decrements a
 * retry counter rather than looping forever, and a step gives up rather than
 * blocking. The shuffle runs at most EZ2_ORDER_STEPS steps per invocation.
 *
 * ---- what is NOT settled -------------------------------------------------
 *
 * Which of the seven option names (MIRROR, MIRROR_A, RANDOM, HRANDOM, MRANDOM,
 * SRANDOM, SWITCH) selects which strategy is still unread - only HRANDOM is
 * tied to behaviour, by HALF's same-half property. So this module offers the
 * strategies by what they DO, and the menu that names them can be wired up
 * once that mapping is read. Nothing here guesses at a name.
 */
#ifndef EZ2_NOTEORDER_H
#define EZ2_NOTEORDER_H

#include "chart.h"
#include "mode.h"
#include "rng.h"

#ifdef __cplusplus
extern "C" {
#endif

/* At most this many swap steps per invocation - `cmp eax,0x10` @0x421dbc. */
#define EZ2_ORDER_STEPS 16

typedef enum ez2_note_order {
    EZ2_ORDER_OFF = 0,
    EZ2_ORDER_PLAIN,   /* both picks over the full lane range */
    EZ2_ORDER_INNER,   /* both picks over n-2, excluding two lanes */
    EZ2_ORDER_HALF     /* both picks in the same half - `HRANDOM` */
} ez2_note_order;

/* A lane's two facts, as the original's 16-byte record holds them: the control
 * id at field +0 (what the veto tests) and the track at field +8 (what the
 * swap moves). Build one with ez2_lane_map_build. */
typedef struct ez2_lane_map {
    int count;
    int track[EZ2_MAX_LANES];
    int control[EZ2_MAX_LANES];
} ez2_lane_map;

/* Fill from a mode's lane set. Control ids are not yet read from the binary,
 * so this leaves them -1 (never vetoed) unless the caller sets them; see
 * ez2_note_order_locked. Returns the lane count, or 0 for a mode with none. */
int ez2_lane_map_build(ez2_mode m, ez2_lane_map *out);

/* Is this control id barred from the shuffle?
 *
 * @0x421490 is a membership test over ids 15..25 that returns 1 for exactly
 * {15, 17, 23, 25}, and pickTwoLanes RETRIES when it returns 1 - so it vetoes
 * rather than selects. Those four fall into two pairs eight apart, which is
 * the 1P/2P symmetry of a per-player id space, and four barred controls
 * splitting 2+2 across the players is scratch and pedal.
 *
 * THAT LAST STEP IS INFERENCE - the id-to-control table has not been read. A
 * caller who knows a lane is scratch or pedal should rely on that instead;
 * this function encodes the ids the binary actually tests. A negative id is
 * never vetoed, which is what an unmapped lane gets. */
int ez2_note_order_locked(int control_id);

/* Shuffle state across steps - the previous step's lanes, which the next step
 * refuses to reuse (`[ebp+0x7c0]`, guarded by `[ebp+0x7bc]`). */
typedef struct ez2_order_state {
    int have_prev;
    int prev_a, prev_b;
} ez2_order_state;

#define EZ2_ORDER_STATE_INIT { 0, -1, -1 }

/* Draw one usable pair of LANE INDICES under `strat`. Returns 1 and writes
 * both indices, or 0 if `retries` draws were all rejected. Does not touch the chart -
 * exposed separately because it is the part that must match the game's rand()
 * sequence call for call, and so is what a differential test drives. */
int ez2_note_order_pick(const ez2_lane_map *lanes, ez2_note_order strat,
                        ez2_rng *rng, const ez2_order_state *st,
                        int retries, int *a, int *b);

/* Swap every note of tracks `ta` and `tb` whose tick is in [lo, hi]. */
void ez2_note_order_swap(ez2_chart *c, int ta, int tb,
                         unsigned int lo, unsigned int hi);

/* One invocation: up to EZ2_ORDER_STEPS pick-and-swap steps over [lo, hi].
 * Updates `st`. Returns how many swaps were actually made. */
int ez2_note_order_apply(ez2_chart *c, const ez2_lane_map *lanes,
                         ez2_note_order strat, ez2_rng *rng,
                         ez2_order_state *st,
                         unsigned int lo, unsigned int hi);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_NOTEORDER_H */
