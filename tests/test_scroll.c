/* Note placement - the game's tick-based scroll. See ../ez2/scroll.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/scroll.h"
#include "../ez2/speed.h"
#include "../ez2/chart.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_resting_geometry(void)
{
    ez2_scroll s;

    /* The default field: MeasureScale forced to 1.6, the beat at 48, the
       dial at 1.00x and no chart multiplier. */
    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT,
                    ez2_scroll_target(100, 1.0f));

    check(fabsf(ez2_scroll_offset(&s, 1.0, 0.0, 1.0f, 1.0f) - 1.6f) < 1e-4f,
          "one chart tick is 1.6 pixels - MeasureScale, whole");
    check(fabsf(ez2_scroll_offset(&s, 48.0, 0.0, 1.0f, 1.0f) - 76.8f) < 1e-3f,
          "so a beat is 76.8 and a measure 307.2");
    check(fabsf(ez2_scroll_offset(&s, 192.0, 0.0, 1.0f, 1.0f) - 307.2f) < 1e-2f,
          "...which is the measure");

    /* A note already past the line reads negative, so y comes out BELOW the
       judgement line and the caller can clip it. */
    check(ez2_scroll_offset(&s, 0.0, 10.0, 1.0f, 1.0f) < 0.0f,
          "a note past the cursor is behind the line, not in front of it");
    check(fabsf(ez2_scroll_y(&s, 400.0f, 48.0, 0.0, 1.0f, 1.0f)
                - (400.0f - 76.8f)) < 1e-3f,
          "y is the judgement line minus the distance");
    check(ez2_scroll_y(&s, 400.0f, 0.0, 0.0, 1.0f, 1.0f) == 400.0f,
          "and a note ON the cursor sits exactly on the line");
}

static void test_dial(void)
{
    ez2_scroll s;

    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT,
                    ez2_scroll_target(250, 1.0f));
    check(fabsf(ez2_scroll_offset(&s, 48.0, 0.0, 1.0f, 1.0f) - 76.8f * 2.5f)
          < 1e-2f, "250%% puts a beat at 2.5 times its resting height");

    /* THE CHART'S OWN MULTIPLIER - on-disk record type 6, event kind 7. It
       multiplies the dial, so a chart can double its own scroll. */
    check(fabsf(ez2_scroll_target(100, 2.0f) - 2.0f) < 1e-6f &&
          fabsf(ez2_scroll_target(250, 2.0f) - 5.0f) < 1e-6f,
          "the chart's scroll multiplier scales the dial, it does not "
          "replace it");
}

static void test_chase(void)
{
    ez2_scroll s;
    float first, second;
    int i;

    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 1.0f);

    /* A speed change EASES: a tenth of the gap a tick, not a jump. */
    ez2_scroll_tick(&s, 2.0f);
    first = s.rate;
    check(fabsf(first - 1.1f) < 1e-5f,
          "one tick of a 1.0 -> 2.0 change moves a tenth of the way");
    ez2_scroll_tick(&s, 2.0f);
    second = s.rate;
    check(second > first && second < 2.0f, "and keeps closing, never past");
    check(fabsf(second - 1.19f) < 1e-4f, "geometrically - 1.19 on tick two");

    for (i = 0; i < 200; i++)
        ez2_scroll_tick(&s, 2.0f);
    check(fabsf(s.rate - 2.0f) < 1e-3f, "and arrives");

    /* NO SNAP. The original has only a `d != 0` guard, so the rate
       approaches asymptotically rather than latching - reproduced. */
    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 1.0f);
    ez2_scroll_tick(&s, 1.0f);
    check(s.rate == 1.0f, "a zero gap leaves the rate exactly alone");
}

static void test_randomisers(void)
{
    ez2_scroll s;
    float plain, noted, laned;

    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 1.0f);
    plain = ez2_scroll_offset(&s, 48.0, 0.0, 1.0f, 1.0f);
    noted = ez2_scroll_offset(&s, 48.0, 0.0, 2.0f, 1.0f);
    laned = ez2_scroll_offset(&s, 48.0, 0.0, 1.0f, 2.5f);

    check(fabsf(noted - plain * 2.0f) < 1e-3f,
          "SlotState.rate scales one NOTE's distance (randomizeHits, 1..2)");
    check(fabsf(laned - plain * 2.5f) < 1e-3f,
          "and the lane factor scales a whole LANE's (resetLanes, 0.5..2.5)");
}

/* THE POINT OF THE WHOLE CHANGE: a tempo change moves the arrival time, not
   the spacing. A time-based field does the opposite, and that was the port's
   model until 2026-08-30. */
static void test_bpm_change_keeps_spacing(void)
{
    ez2_scroll s;
    float a, b;

    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 1.0f);

    /* Two notes a beat apart are 76.8px apart wherever they sit, and the
       tempo never enters this function at all - which IS the finding. */
    a = ez2_scroll_offset(&s, 48.0, 0.0, 1.0f, 1.0f);
    b = ez2_scroll_offset(&s, 4848.0, 4800.0, 1.0f, 1.0f);
    check(fabsf(a - b) < 1e-3f,
          "a beat is a beat - the same pixels in a fast section and a slow "
          "one, which is what makes this the game's model and not a clock's");
}

/* The fractional cursor the scroll needs: without it the field steps 1.6px
   at a time. Built here against a real two-tempo chart. */
static void test_fractional_cursor(void)
{
    ez2_chart c;
    ez2_tempo t;
    ez2_note  notes[2];
    ez2_track tr;
    double at0, at_half, at_one;

    memset(&c, 0, sizeof c);
    memset(&tr, 0, sizeof tr);
    memset(notes, 0, sizeof notes);
    /* 120 BPM from tick 0, 240 BPM from tick 192 (one measure in). */
    notes[0].tick = 0;   notes[0].type = EZ2_NOTE_BPM; notes[0].bpm = 120.0f;
    notes[1].tick = 192; notes[1].type = EZ2_NOTE_BPM; notes[1].bpm = 240.0f;
    tr.notes = notes; tr.note_count = 2;
    c.tracks = &tr; c.track_count = 1;
    c.ticks_per_measure = 192; c.bpm = 120.0f;

    if (ez2_tempo_build(&c, &t) != 0) {
        check(0, "the two-tempo fixture builds");
        return;
    }

    /* At 120 BPM a beat is 500ms and a beat is 48 ticks. */
    at0     = ez2_tempo_tick_at_ms_f(&t, 0.0, 192);
    at_half = ez2_tempo_tick_at_ms_f(&t, 250.0, 192);
    at_one  = ez2_tempo_tick_at_ms_f(&t, 500.0, 192);
    check(fabs(at0) < 1e-6, "the cursor starts at tick 0");
    check(fabs(at_half - 24.0) < 1e-6,
          "and half a beat in reads 24.0, not 24 - the fraction survives");
    check(fabs(at_one - 48.0) < 1e-6, "a whole beat is 48");

    /* Past the tempo change the ticks come twice as fast. */
    check(fabs(ez2_tempo_tick_at_ms_f(&t, 2000.0 + 250.0, 192) - (192 + 48.0))
          < 1e-6,
          "and after the 240 BPM change a quarter-second is a whole beat");

    /* Negative extrapolates rather than clamping, so a lead-in shows the
       opening notes above the line instead of stacked on it. */
    check(ez2_tempo_tick_at_ms_f(&t, -500.0, 192) < -47.9,
          "a lead-in reads NEGATIVE ticks - the integer form clamps, this "
          "one extrapolates");
    check(ez2_tempo_tick_at_ms(&t, -500.0, 192) == 0,
          "while the integer form still clamps, for the hold machine");

    ez2_tempo_free(&t);
}

/* THE PROPERTY THAT KEEPS THE FIELD HONEST. Judgement runs on
   milliseconds and the draw runs on ticks, so the two must agree about when
   a note reaches the line - otherwise the picture says KOOL while the
   scorer says early. They agree because the cursor is the exact inverse of
   the note's own timestamp: p->time_ms is ez2_tempo_ms(p->tick), and
   now_tick is ez2_tempo_tick_at_ms_f(now). Checked here across a tempo
   change, where a round trip has the most to go wrong. */
static void test_draw_and_judge_agree(void)
{
    ez2_chart c;
    ez2_tempo t;
    ez2_note  notes[3];
    ez2_track tr;
    ez2_scroll s;
    unsigned int ticks[6] = { 0, 47, 96, 192, 193, 1000 };
    int i, worst_ok = 1;

    memset(&c, 0, sizeof c);
    memset(&tr, 0, sizeof tr);
    memset(notes, 0, sizeof notes);
    notes[0].tick = 0;   notes[0].type = EZ2_NOTE_BPM; notes[0].bpm = 120.0f;
    notes[1].tick = 192; notes[1].type = EZ2_NOTE_BPM; notes[1].bpm = 237.5f;
    notes[2].tick = 900; notes[2].type = EZ2_NOTE_BPM; notes[2].bpm =  88.0f;
    tr.notes = notes; tr.note_count = 3;
    c.tracks = &tr; c.track_count = 1;
    c.ticks_per_measure = 192; c.bpm = 120.0f;

    if (ez2_tempo_build(&c, &t) != 0) {
        check(0, "the three-tempo fixture builds");
        return;
    }
    ez2_scroll_init(&s, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 2.5f);

    for (i = 0; i < 6; i++) {
        double ms  = ez2_tempo_ms(&t, ticks[i], 192);
        double cur = ez2_tempo_tick_at_ms_f(&t, ms, 192);
        float  y   = ez2_scroll_y(&s, 400.0f, (double)ticks[i], cur,
                                  1.0f, 1.0f);

        if (fabs(cur - (double)ticks[i]) > 1e-6 || fabsf(y - 400.0f) > 1e-3f)
            worst_ok = 0;
    }
    check(worst_ok,
          "at the millisecond judgement calls a note due, the draw has it "
          "exactly on the line - across two tempo changes");

    /* And the sign is right on both sides of it. */
    {
        double ms = ez2_tempo_ms(&t, 192, 192);
        double early = ez2_tempo_tick_at_ms_f(&t, ms - 30.0, 192);
        double late  = ez2_tempo_tick_at_ms_f(&t, ms + 30.0, 192);

        check(ez2_scroll_y(&s, 400.0f, 192.0, early, 1.0f, 1.0f) < 400.0f,
              "a note not yet due is ABOVE the line");
        check(ez2_scroll_y(&s, 400.0f, 192.0, late, 1.0f, 1.0f) > 400.0f,
              "and one already past is below it");
    }

    ez2_tempo_free(&t);
}

/* STOPS: the field stands still through one and goes on from there. */
static void test_stops(void)
{
    static const char ini[] =
        "[General]\r\nLevel = 5\r\n100 = 7\r\n\r\n[Stops]\r\n; a comment\r\n"
        "400 = 50 ; later one first\r\n192 = 96\r\n200 = 8\r\n420=40\r\nrubbish\r\n9 = 0\r\n"
        "[Other]\r\n10 = 10\r\n";
    ez2_stops s;
    ez2_scroll f;
    double t, last = -1.0;
    int still = 1, i;

    check(ez2_stops_parse(ini, sizeof ini - 1, &s) == 3,
          "stops: only their own section, in order, one inside another once");
    check(s.count == 3 && s.at[0].tick == 192 && s.at[0].length == 96 &&
          s.at[2].tick == 450 && s.at[2].length == 10,
          "  and one that runs past another keeps what is left of it");
    check(ez2_stops_view(&s, -20.0) == -20.0 && ez2_stops_view(&s, 192.0) == 192.0,
          "  up to a stop a tick is where it says, before the song too");
    check(ez2_stops_view(&s, 200.5) == 192.0 && ez2_stops_view(&s, 288.0) == 192.0,
          "  through it nothing moves");
    check(ez2_stops_view(&s, 300.0) == 204.0 && ez2_stops_view(&s, 500.0) == 344.0,
          "  and after it everything is that much nearer");
    for (t = 0.0; t < 600.0; t += 0.25) {
        double v = ez2_stops_view(&s, t);
        if (v < last) still = 0;
        last = v;
    }
    check(still, "  the field never goes back");
    for (i = 0; i < 500; i++)
        if (ez2_stops_view(&s, ez2_stops_tick(&s, (double)i)) != (double)i) break;
    check(i == 500 && ez2_stops_tick(&s, 192.0) == 192.0 && ez2_stops_tick(&s, 204.0) == 300.0,
          "  and the way back is the way there");
    ez2_scroll_init(&f, EZ2_SCROLL_MEASURE_SCALE, EZ2_SCROLL_BEAT, 1.0f);
    check(ez2_scroll_y(&f, 400.0f, ez2_stops_view(&s, 300.0), ez2_stops_view(&s, 192.0), 1.0f, 1.0f) ==
          ez2_scroll_y(&f, 400.0f, ez2_stops_view(&s, 300.0), ez2_stops_view(&s, 287.0), 1.0f, 1.0f),
          "  so a note waits at one height");
    ez2_stops_free(&s);
    check(ez2_stops_parse("[General]\nLevel = 1\n", 20, &s) == 0 && s.at == 0 &&
          ez2_stops_view(&s, 777.0) == 777.0 && ez2_stops_tick(&s, 777.0) == 777.0,
          "  and a chart without any is untouched");
}

int main(void)
{
    test_resting_geometry();
    test_dial();
    test_chase();
    test_randomisers();
    test_bpm_change_keeps_spacing();
    test_fractional_cursor();
    test_draw_and_judge_agree();
    test_stops();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
