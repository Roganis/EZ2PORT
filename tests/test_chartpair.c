/* test_chartpair.c - two charts of one song, side by side (ez2/chartpair.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/chartpair.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    failed += !ok;
}

/* tracks 0..5: 3 and 4 are the keys. One note a beat, note i sounding number
 * `base + i`, on track `where[i]`. */
static void make(ez2_chart *c, const char *where, int base, float bpm)
{
    int i, n = (int)strlen(where);

    memset(c, 0, sizeof *c);
    c->version = 8;
    c->ticks_per_measure = 192;
    c->bpm = c->bpm2 = bpm;
    c->track_count = 6;
    c->tracks = (ez2_track *)calloc(6, sizeof *c->tracks);
    for (i = 0; i < 6; i++)
        c->tracks[i].notes = (ez2_note *)calloc((size_t)n, sizeof(ez2_note));
    for (i = 0; i < n; i++) {
        ez2_track *t = &c->tracks[where[i] - '0'];
        ez2_note *q = &t->notes[t->note_count++];

        q->tick = (unsigned)i * 48u;
        q->type = EZ2_NOTE_NOTE;
        q->key_index = (unsigned short)(base + i);
        q->velocity = 127;
    }
}

static void table(ez2_ezi *e, int base, int n, const char *fmt)
{
    int i;

    e->count = n;
    e->entries = (ez2_ezi_entry *)calloc((size_t)n, sizeof *e->entries);
    for (i = 0; i < n; i++) {
        e->entries[i].note = base + i;
        snprintf(e->entries[i].name, sizeof e->entries[i].name, fmt, i);
    }
}

static int sounding(const ez2_chart *c, int track)
{
    int j, n = 0;

    for (j = 0; j < c->tracks[track].note_count; j++)
        n += c->tracks[track].notes[j].type == EZ2_NOTE_NOTE;
    return n;
}

int main(void)
{
    static const int lanes[2] = { 3, 4 };
    ez2_chart a, b;
    ez2_ezi ea, eb;
    ez2_chart_pair p;
    int i, j, right = 1;

    /* the harder chart presses two sounds the first leaves to play by
     * themselves, and leaves one it presses; its names differ in case */
    make(&a, "3222243222", 1, 120);
    make(&b, "3322442222", 1, 120);
    table(&ea, 1, 10, "s%d.wav");
    table(&eb, 1, 10, "S%d.WAV");
    ez2_chart_pair_match(&a, &ea, &b, &eb, lanes, 2, 0, &p);
    check(p.fits && p.shared == 20 && p.sounds == 20, "the same sounds fit");
    check(p.taken == 2 && sounding(&a, 2) == 7, "asked only: nothing is taken");
    ez2_chart_pair_match(&a, &ea, &b, &eb, lanes, 2, 1, &p);
    check(sounding(&a, 2) == 5, "2P's keys are out of the backing");
    check(sounding(&a, 3) == 2 && sounding(&a, 4) == 1, "1P's own notes stay");
    check(a.tracks[2].note_count == 7 && a.tracks[2].notes[6].tick == 9 * 48,
          "the records stay where they were");
    ez2_chart_pair_merge(&ea, &b, &eb);
    check(ea.count == 10 && b.tracks[3].notes[1].key_index == 2,
          "one table for both: nothing to add");
    ez2_chart_free(&b);
    ez2_ezi_free(&eb);

    /* the same sounds under other numbers, one of them only the second's */
    make(&b, "3322442222", 5, 120);
    table(&eb, 5, 10, "s%d.wav");
    strcpy(eb.entries[9].name, "own.wav");
    ez2_chart_pair_merge(&ea, &b, &eb);
    check(ea.count == 11, "a sample of its own is added");
    for (i = 0; i < 6; i++)
        for (j = 0; j < b.tracks[i].note_count; j++) {
            const ez2_ezi_entry *e = ez2_ezi_lookup(&ea, b.tracks[i].notes[j].key_index);
            char want[16];

            snprintf(want, sizeof want, "s%u.wav", b.tracks[i].notes[j].tick / 48);
            if (!e || strcmp(e->name, b.tracks[i].notes[j].tick == 9 * 48 ? "own.wav" : want))
                right = 0;
        }
    check(right, "every note still names its own sound");
    check(!strcmp(ez2_ezi_lookup(&ea, 5)->name, "s4.wav"), "the first's numbers stand");
    ez2_chart_free(&b);

    /* what does not go together */
    make(&b, "3322442222", 5, 121);
    ez2_chart_pair_match(&a, &ea, &b, &eb, lanes, 2, 1, &p);
    check(!p.fits && p.drift_ms > EZ2_PAIR_DRIFT, "another tempo does not fit");
    ez2_chart_free(&b);
    make(&b, "3322442222", 5, 120);
    for (i = 0; i < 10; i++)
        snprintf(eb.entries[i].name, sizeof eb.entries[i].name, i < 6 ? "o%d.wav" : "s%d.wav", i);
    ez2_chart_pair_match(&a, &ea, &b, &eb, lanes, 2, 1, &p);
    check(!p.fits && p.taken == 0, "another arrangement does not fit");
    ez2_chart_free(&a);
    ez2_chart_free(&b);
    ez2_ezi_free(&ea);
    ez2_ezi_free(&eb);
    return failed != 0;
}
