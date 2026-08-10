/* The note-order options. See noteorder.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "noteorder.h"

#include <stdlib.h>
#include <string.h>

int ez2_lane_map_build(ez2_mode m, ez2_lane_map *out)
{
    int i, n;

    if (!out)
        return 0;
    memset(out, 0, sizeof *out);
    n = ez2_mode_lanes(m, out->track, EZ2_MAX_LANES);
    out->count = n;
    for (i = 0; i < n; i++)
        out->control[i] = -1;      /* unmapped - never vetoed */
    return n;
}

int ez2_note_order_locked(int control_id)
{
    /* @0x421490's byte-index table, exactly: ids 15..25, 1 for four of them,
     * 0 for the rest and for anything outside the range. */
    switch (control_id) {
    case 15: case 17: case 23: case 25:
        return 1;
    default:
        return 0;
    }
}

int ez2_note_order_pick(const ez2_lane_map *lanes, ez2_note_order strat,
                        ez2_rng *rng, const ez2_order_state *st,
                        int retries, int *a, int *b)
{
    int n, try_;

    if (!lanes || !rng || !a || !b || strat == EZ2_ORDER_OFF)
        return 0;
    n = lanes->count;
    if (n < 2)
        return 0;

    for (try_ = 0; try_ < retries; try_++) {
        int x, y;

        switch (strat) {
        case EZ2_ORDER_INNER:
            /* rand() % (n-2) twice. With n == 2 there is nothing to draw. */
            if (n - 2 < 1)
                return 0;
            x = ez2_rng_below(rng, n - 2);
            y = ez2_rng_below(rng, n - 2);
            break;
        case EZ2_ORDER_HALF:
            /* The second pick is drawn from the lower half and pushed into
             * the upper one exactly when the first is already there, so both
             * always land in the same half. */
            x = ez2_rng_below(rng, n);
            y = ez2_rng_below(rng, n) / 2;
            if (x >= n / 2)
                y += n / 2;
            break;
        default:
            x = ez2_rng_below(rng, n);
            y = ez2_rng_below(rng, n);
            break;
        }

        if (x < 0 || x >= n || y < 0 || y >= n)
            continue;
        if (x == y)
            continue;
        if (lanes->track[x] == lanes->track[y])
            continue;
        if (ez2_note_order_locked(lanes->control[x]) ||
            ez2_note_order_locked(lanes->control[y]))
            continue;
        if (st && st->have_prev &&
            (st->prev_a == x || st->prev_a == y ||
             st->prev_b == x || st->prev_b == y))
            continue;

        *a = x;
        *b = y;
        return 1;
    }
    return 0;
}

void ez2_note_order_swap(ez2_chart *c, int ta, int tb,
                         unsigned int lo, unsigned int hi)
{
    ez2_track *A, *B;
    int i;

    if (!c || ta == tb)
        return;
    if (ta < 0 || tb < 0 || ta >= c->track_count || tb >= c->track_count)
        return;

    A = &c->tracks[ta];
    B = &c->tracks[tb];

    /* The original does this as three moves through track 21 as scratch, which
     * exchanges the two windows WHOLESALE - a note whose counterpart track is
     * empty at that tick still moves. Swapping matched pairs in place would
     * silently drop exactly those, so build both tracks anew:
     *
     *     newA = A[tick < lo] ++ B[window] ++ A[tick > hi]
     *
     * and the mirror for B. Notes are stored tick-ordered, and every note of
     * the middle run lies inside [lo, hi], so each result is ordered by
     * construction with no merge needed. */
    {
        int awin = 0, bwin = 0, na, nb, k;
        ez2_note *newA, *newB;

        for (i = 0; i < A->note_count; i++)
            awin += (A->notes[i].tick >= lo && A->notes[i].tick <= hi);
        for (i = 0; i < B->note_count; i++)
            bwin += (B->notes[i].tick >= lo && B->notes[i].tick <= hi);
        if (awin == 0 && bwin == 0)
            return;

        na = A->note_count - awin + bwin;
        nb = B->note_count - bwin + awin;

        /* Never shrink to nothing: a zero-size malloc may return null, which
         * is indistinguishable here from a real failure. */
        newA = (ez2_note *)malloc((na ? (size_t)na : 1) * sizeof *newA);
        newB = (ez2_note *)malloc((nb ? (size_t)nb : 1) * sizeof *newB);
        if (!newA || !newB) {      /* leave the chart untouched */
            free(newA);
            free(newB);
            return;
        }

        k = 0;
        for (i = 0; i < A->note_count; i++)
            if (A->notes[i].tick < lo) newA[k++] = A->notes[i];
        for (i = 0; i < B->note_count; i++)
            if (B->notes[i].tick >= lo && B->notes[i].tick <= hi)
                newA[k++] = B->notes[i];
        for (i = 0; i < A->note_count; i++)
            if (A->notes[i].tick > hi) newA[k++] = A->notes[i];

        k = 0;
        for (i = 0; i < B->note_count; i++)
            if (B->notes[i].tick < lo) newB[k++] = B->notes[i];
        for (i = 0; i < A->note_count; i++)
            if (A->notes[i].tick >= lo && A->notes[i].tick <= hi)
                newB[k++] = A->notes[i];
        for (i = 0; i < B->note_count; i++)
            if (B->notes[i].tick > hi) newB[k++] = B->notes[i];

        free(A->notes);
        free(B->notes);
        A->notes = newA; A->note_count = na;
        B->notes = newB; B->note_count = nb;
    }
}

int ez2_note_order_apply(ez2_chart *c, const ez2_lane_map *lanes,
                         ez2_note_order strat, ez2_rng *rng,
                         ez2_order_state *st, unsigned int lo, unsigned int hi)
{
    int step, swaps = 0;

    if (!c || !lanes || !rng || strat == EZ2_ORDER_OFF)
        return 0;

    for (step = 0; step < EZ2_ORDER_STEPS; step++) {
        int a, b;

        if (!ez2_note_order_pick(lanes, strat, rng, st, EZ2_ORDER_STEPS,
                                 &a, &b))
            break;
        ez2_note_order_swap(c, lanes->track[a], lanes->track[b], lo, hi);
        swaps++;
        if (st) {
            st->have_prev = 1;
            st->prev_a = a;
            st->prev_b = b;
        }
    }
    return swaps;
}
