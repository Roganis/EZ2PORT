/* test_bpmline.c - a chart's tempo for the song select (ez2/bpmline.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/bpmline.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failed;

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    failed += !ok;
}

static ez2_note  g_note[2][400];
static ez2_track g_track[2];
static ez2_chart g_chart;

/* Track 0 has the tempos, track 1 the notes. At 120 BPM a second is 96 ticks. */
static void start(float bpm, unsigned first, unsigned last)
{
    memset(g_note, 0, sizeof g_note);
    memset(g_track, 0, sizeof g_track);
    memset(&g_chart, 0, sizeof g_chart);
    g_chart.ticks_per_measure = 192;
    g_chart.bpm = bpm;
    g_chart.track_count = 2;
    g_chart.tracks = g_track;
    g_track[0].notes = g_note[0];
    g_track[1].notes = g_note[1];
    g_track[1].note_count = 2;
    g_note[1][0].type = g_note[1][1].type = EZ2_NOTE_NOTE;
    g_note[1][0].tick = first;
    g_note[1][1].tick = last;
    g_note[1][0].length = g_note[1][1].length = 6;
}

static void tempo(unsigned tick, float bpm)
{
    ez2_note *n = &g_note[0][g_track[0].note_count++];

    n->type = EZ2_NOTE_BPM;
    n->tick = tick;
    n->bpm = bpm;
}

int main(void)
{
    const int lane[1] = { 1 };
    ez2_bpmline b;
    int i;

    start(120, 0, 9600);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_NONE && fabs(b.seconds - 100.0) < 0.2, "one tempo: nothing to show");

    tempo(960, 121);
    tempo(1920, 999999);
    tempo(2880, 120);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_NONE, "nor for a hundredth more, or a warp");

    start(120, 960, 4800);
    tempo(0, 60);
    tempo(480, 120);
    tempo(1920, 240);
    tempo(3840, 120);
    tempo(5760, 30);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_LINE && b.n == 3 && b.moves == 2 && b.seg[0].at == 0.0f && b.seg[0].bpm == 120.0f &&
          fabsf(b.seg[1].at - 10.0f) < 0.01f && b.seg[1].bpm == 240.0f && fabsf(b.seg[2].at - 20.0f) < 0.01f,
          "from the first note to the last: 120, 240, 120");
    check(b.tops == 2 && b.top[0].bpm == 120.0f && fabsf(b.top[0].part - 2.0f / 3.0f) < 0.01f && b.top[1].bpm == 240.0f,
          "...and 120 for two thirds of it");

    start(100, 0, 9600);
    for (i = 0; i < 20; i++)
        tempo(4800u + (unsigned)i * 48u, 105.0f + 5.0f * (float)i);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_LINE && b.n == 21 && b.moves == 1, "a slide of twenty steps is one move");

    start(100, 0, 9600);
    for (i = 0; i < 20; i++)
        tempo(480u * (unsigned)(i + 1) - 96u, i % 4 == 3 ? 50.0f : i & 1 ? 100.0f : 200.0f);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_TOPS && b.tops == 3 && b.top[0].part >= b.top[1].part && b.top[1].part >= b.top[2].part &&
          fabsf(b.top[0].part + b.top[1].part + b.top[2].part - 1.0f) < 0.01f, "too many: the tempos, the longest first");

    start(100, 0, 9600);
    for (i = 0; i < 300; i++)
        tempo(30u * (unsigned)(i + 1), i & 1 ? 100.0f : 200.0f);
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_TOPS && b.n == EZ2_BPMLINE_MAX && b.tops == 2, "hundreds of them stay in their room");

    g_track[1].note_count = 0;
    ez2_bpmline_make(&g_chart, lane, 1, &b);
    check(b.kind == EZ2_BPMLINE_NONE, "no notes, no line");
    printf("test_bpmline: %s\n", failed ? "FAILED" : "PASSED");
    return failed != 0;
}
