/* A chart's tempo, for its player - see bpmline.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "bpmline.h"

#include <stdlib.h>
#include <string.h>

#define UNSEEN 0.03                     /* seconds */
#define SLIDE  2.0                      /* steps nearer than this, all one way, are one move */

static int near(float a, float b) { return a > b * 0.98f && a < b * 1.02f; }

typedef struct { float bpm; double len; } Sum;

static int longest(const void *a, const void *b)
{
    const Sum *x = (const Sum *)a, *y = (const Sum *)b;

    return x->len != y->len ? (x->len < y->len ? 1 : -1) : (x->bpm < y->bpm) - (x->bpm > y->bpm);
}

static void tops(const ez2_tempo *t, const double *at, double from, double to, ez2_bpmline *out)
{
    Sum *sum = (Sum *)calloc((size_t)t->count, sizeof *sum);
    int i, k, n = 0;

    if (!sum)
        return;
    for (i = 0; i < t->count; i++) {
        const double a = at[i] > from ? at[i] : from, b = i + 1 < t->count && at[i + 1] < to ? at[i + 1] : to;

        if (b <= a)
            continue;
        for (k = 0; k < n && !(sum[k].bpm > t->points[i].bpm * 0.995f && sum[k].bpm < t->points[i].bpm * 1.005f); k++)
            ;
        if (k == n)
            sum[n++].bpm = t->points[i].bpm;
        sum[k].len += b - a;
    }
    qsort(sum, (size_t)n, sizeof *sum, longest);
    for (k = 0; k < n && k < EZ2_BPMLINE_TOP; k++) {
        out->top[k].bpm = sum[k].bpm;
        out->top[k].part = (float)(sum[k].len / (to - from));
    }
    out->tops = k;
    free(sum);
}

void ez2_bpmline_make(const ez2_chart *c, const int *lanes, int n_lanes, ez2_bpmline *out)
{
    unsigned first = ~0u, last = 0;
    ez2_tempo t;
    double *at, from, to, step = 0.0;
    int i, j, way = 0, many = 0;

    memset(out, 0, sizeof *out);
    for (i = 0; i < n_lanes; i++) {
        const ez2_track *k = lanes[i] >= 0 && lanes[i] < c->track_count ? &c->tracks[lanes[i]] : 0;

        for (j = 0; k && j < k->note_count; j++)
            if (k->notes[j].type == EZ2_NOTE_NOTE) {
                const unsigned a = k->notes[j].tick, b = a + ez2_note_hold_ticks(&k->notes[j]);

                first = a < first ? a : first;
                last = b > last ? b : last;
            }
    }
    if (last <= first || ez2_tempo_build(c, &t))
        return;
    at = (double *)malloc((size_t)t.count * sizeof *at);
    if (!at) {
        ez2_tempo_free(&t);
        return;
    }
    for (at[0] = 0.0, i = 1; i < t.count; i++)
        at[i] = at[i - 1] + (double)(t.points[i].tick - t.points[i - 1].tick) * 240.0 /
                                ((double)(c->ticks_per_measure ? c->ticks_per_measure : 192) * t.points[i - 1].bpm);
    from = ez2_tempo_seconds(&t, first, c->ticks_per_measure);
    to = ez2_tempo_seconds(&t, last, c->ticks_per_measure);
    out->seconds = to - from;
    for (i = 0; i < t.count && to > from; i++) {
        const double a = at[i] > from ? at[i] : from, b = i + 1 < t.count && at[i + 1] < to ? at[i + 1] : to;
        const float bpm = t.points[i].bpm;

        if (b - a < UNSEEN || (out->n && near(bpm, out->seg[out->n - 1].bpm)))
            continue;
        if (out->n) {
            const int up = bpm > out->seg[out->n - 1].bpm ? 1 : -1;

            if (up != way || a - step > SLIDE)
                out->moves++;
            way = up;
            step = a;
        }
        if (out->n == EZ2_BPMLINE_MAX) {
            many = 1;
            break;
        }
        out->seg[out->n].at = out->n ? (float)(a - from) : 0.0f;
        out->seg[out->n++].bpm = bpm;
    }
    if (out->n > 1) {
        tops(&t, at, from, to, out);
        if (out->tops)
            out->kind = many || out->moves > EZ2_BPMLINE_MOVES ? EZ2_BPMLINE_TOPS : EZ2_BPMLINE_LINE;
    }
    free(at);
    ez2_tempo_free(&t);
}
