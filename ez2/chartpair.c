/* chartpair.c - two charts of one song, played side by side.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "chartpair.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    double      ms;
    const char *name;
    ez2_note   *note;
    int         key;            /* on one of the lanes */
    int         used;
} Sound;

static int same_name(const char *a, const char *b)
{
    while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b))
        a++, b++;
    return tolower((unsigned char)*a) == tolower((unsigned char)*b);
}

static int by_time(const void *x, const void *y)
{
    const Sound *a = (const Sound *)x, *b = (const Sound *)y;

    if (a->ms != b->ms)
        return a->ms < b->ms ? -1 : 1;
    return a->note < b->note ? -1 : a->note > b->note;
}

/* number -> entry, the last line of a repeated number standing (play.c) */
static const ez2_ezi_entry **index_of(const ez2_ezi *e)
{
    const ez2_ezi_entry **t =
        (const ez2_ezi_entry **)calloc(EZ2_EZI_SLOTS, sizeof *t);
    int i;

    for (i = 0; t && i < e->count; i++)
        if (e->entries[i].note >= 0 && e->entries[i].note < EZ2_EZI_SLOTS)
            t[e->entries[i].note] = &e->entries[i];
    return t;
}

/* Every note that sounds, in time order. -1 out of memory. */
static int sounds_of(const ez2_chart *c, const ez2_ezi *e, const ez2_tempo *t,
                     const int *lanes, int lane_count, Sound **out)
{
    const ez2_ezi_entry **names = index_of(e);
    int k, j, l, n = 0, cap = 1;
    Sound *s;

    for (k = 0; k < c->track_count; k++)
        cap += c->tracks[k].note_count;
    s = (Sound *)malloc((size_t)cap * sizeof *s);
    if (!names || !s) {
        free((void *)names);
        free(s);
        return -1;
    }
    for (k = 0; k < c->track_count; k++) {
        int key = 0;

        for (l = 0; l < lane_count; l++)
            key |= lanes[l] == k;
        for (j = 0; j < c->tracks[k].note_count; j++) {
            ez2_note *q = &c->tracks[k].notes[j];

            if (q->type != EZ2_NOTE_NOTE || !names[q->key_index])
                continue;
            s[n].ms   = ez2_tempo_ms(t, q->tick, c->ticks_per_measure);
            s[n].name = names[q->key_index]->name;
            s[n].note = q;
            s[n].key  = key;
            s[n].used = 0;
            n++;
        }
    }
    free((void *)names);
    qsort(s, (size_t)n, sizeof *s, by_time);
    *out = s;
    return n;
}

static unsigned last_tick(const ez2_chart *c)
{
    unsigned last = 0;
    int k, j;

    for (k = 0; k < c->track_count; k++)
        for (j = 0; j < c->tracks[k].note_count; j++)
            if (c->tracks[k].notes[j].type == EZ2_NOTE_NOTE &&
                c->tracks[k].notes[j].tick > last)
                last = c->tracks[k].notes[j].tick;
    return last;
}

void ez2_chart_pair_match(ez2_chart *a, const ez2_ezi *ea,
                          const ez2_chart *b, const ez2_ezi *eb,
                          const int *lanes, int lane_count, int take,
                          ez2_chart_pair *out)
{
    static const int kPass[2] = { 1, 0 };
    ez2_tempo ta, tb;
    Sound *sa = 0, *sb = 0;
    int na, nb, i, j, p, from;
    unsigned end, end_b, tick;

    memset(out, 0, sizeof *out);
    if (!a->ticks_per_measure || a->ticks_per_measure != b->ticks_per_measure) {
        out->drift_ms = -1.0;
        return;
    }
    ez2_tempo_build(a, &ta);
    ez2_tempo_build(b, &tb);
    end   = last_tick(a);
    end_b = last_tick(b);
    if (end_b > end)
        end = end_b;
    for (tick = 0; tick <= end; tick += a->ticks_per_measure / 4 ? a->ticks_per_measure / 4 : 1) {
        double d = ez2_tempo_ms(&ta, tick, a->ticks_per_measure) -
                   ez2_tempo_ms(&tb, tick, b->ticks_per_measure);

        if (d < 0) d = -d;
        if (d > out->drift_ms) out->drift_ms = d;
        if (d > 1.0e6)
            break;
    }
    na = sounds_of(a, ea, &ta, lanes, lane_count, &sa);
    nb = na < 0 ? -1 : sounds_of(b, eb, &tb, lanes, lane_count, &sb);
    if (nb >= 0) {
        /* 2P's KEYS CHOOSE FIRST: where one sound is struck twice at once, the
         * backing to go silent is the one a key has. */
        for (p = 0; p < 2; p++)
            for (i = 0, from = 0; i < nb; i++) {
                int best = -1;

                while (from < na && sa[from].ms < sb[i].ms - EZ2_PAIR_MS)
                    from++;
                if (sb[i].key != kPass[p])
                    continue;
                for (j = from; j < na && sa[j].ms <= sb[i].ms + EZ2_PAIR_MS; j++)
                    if (!sa[j].used && same_name(sa[j].name, sb[i].name) &&
                        (best < 0 || (sa[j].key == sb[i].key &&
                                      sa[best].key != sb[i].key)))
                        best = j;
                if (best < 0)
                    continue;
                sa[best].used = 1 + sb[i].key;
                out->shared += 2;
            }
        out->sounds = na + nb;
        out->fits = out->sounds > 0 && out->drift_ms <= EZ2_PAIR_DRIFT &&
                    (long)out->shared * 100 >= (long)out->sounds * EZ2_PAIR_SHARED;
        for (i = 0; i < na; i++)
            if (!sa[i].key && sa[i].used == 2) {
                out->taken++;
                if (take && out->fits)
                    sa[i].note->type = EZ2_NOTE_MARK;
            }
    }
    free(sa);
    free(sb);
}

int ez2_chart_pair_merge(ez2_ezi *a, ez2_chart *b, const ez2_ezi *eb)
{
    const ez2_ezi_entry **ia = index_of(a), **ib = index_of(eb);
    int *to = (int *)malloc(EZ2_EZI_SLOTS * sizeof *to);
    ez2_ezi_entry *more = 0;
    int i, j, k, add = 0, next = 0, rc = -1;

    if (!ia || !ib || !to)
        goto out;
    for (i = 0; i < EZ2_EZI_SLOTS; i++) {
        to[i] = i;
        if (!ib[i])
            continue;
        if (ia[i] && same_name(ia[i]->name, ib[i]->name))
            continue;
        to[i] = -1;
        for (j = 0; j < a->count && to[i] < 0; j++)
            if (a->entries[j].note >= 0 && a->entries[j].note < EZ2_EZI_SLOTS &&
                ia[a->entries[j].note] == &a->entries[j] &&
                same_name(a->entries[j].name, ib[i]->name))
                to[i] = a->entries[j].note;
        add += to[i] < 0;
    }
    if (add) {
        more = (ez2_ezi_entry *)malloc((size_t)(a->count + add) * sizeof *more);
        if (!more)
            goto out;
        if (a->count)
            memcpy(more, a->entries, (size_t)a->count * sizeof *more);
        for (i = 0, k = a->count; i < EZ2_EZI_SLOTS; i++) {
            if (to[i] >= 0)
                continue;
            /* from the top: a number neither table names */
            for (; next < EZ2_EZI_SLOTS; next++)
                if (!ia[EZ2_EZI_SLOTS - 1 - next] && !ib[EZ2_EZI_SLOTS - 1 - next])
                    break;
            if (next >= EZ2_EZI_SLOTS) {
                free(more);
                goto out;
            }
            more[k] = *ib[i];
            more[k].note = to[i] = EZ2_EZI_SLOTS - 1 - next++;
            k++;
        }
        free(a->entries);
        a->entries = more;
        a->count   = k;
    }
    for (i = 0; i < b->track_count; i++)
        for (j = 0; j < b->tracks[i].note_count; j++)
            if (b->tracks[i].notes[j].type == EZ2_NOTE_NOTE)
                b->tracks[i].notes[j].key_index =
                    (unsigned short)to[b->tracks[i].notes[j].key_index];
    rc = 0;
out:
    free((void *)ia);
    free((void *)ib);
    free(to);
    return rc;
}
