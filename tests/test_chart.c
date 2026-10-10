/* Tests for the EZFF chart parser.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Charts are in the "must be exact" column, so these tests are the tightest in
 * the port: they pin the record layout of BOTH width families and the full
 * note-type table from NoteConvert @0x410ef0 (../../src/note.cpp, MATCHED).
 *
 * Self-contained - every chart here is built by this file.
 */
#include "../ez2/chart.h"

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

static unsigned char buf[4096];
static size_t at;

static void put8(unsigned v)  { buf[at++] = (unsigned char)v; }
static void put16(unsigned v) { put8(v); put8(v >> 8); }
static void put32(unsigned v) { put16(v); put16(v >> 16); }
static void putf(float f)     { unsigned u; memcpy(&u, &f, 4); put32(u); }

static void put_header(int version, const char *name, float bpm, int tracks,
                       unsigned total)
{
    size_t start = at;
    memcpy(buf + at, "EZFF", 4); at += 4;
    put8(0);
    put8((unsigned)version);
    memset(buf + at, 0, 0x40);
    memcpy(buf + at, name, strlen(name));  at += 0x40;   /* name  at 0x06 */
    memset(buf + at, 0, 0x40);
    memcpy(buf + at, "second", 6);         at += 0x40;   /* name2 at 0x46 */
    put16(192);                                          /* 0x86 */
    putf(bpm);                                           /* 0x88 */
    put16((unsigned)tracks);                             /* 0x8c */
    put32(total);                                        /* 0x8e */
    putf(0.0f);                                          /* 0x92 */
    if (at - start != 0x96) {
        printf("FAIL: fixture header is %zu bytes, not 0x96\n", at - start);
        failures++;
    }
}

/* A record is a fixed width and the fields do not fill it: NoteConvert
 * @0x410ef0 reads a v8 note only up to +0x0b, so byte +0x0c is unused padding.
 * These two keep the fixtures honest about that. */
static size_t rec_start;
static void rec_begin(unsigned tick, unsigned type)
{
    rec_start = at;
    put32(tick);
    put8(type);
}
static void rec_end(int version)
{
    size_t want = (size_t)ez2_chart_record_size(version);
    while (at - rec_start < want)
        put8(0);
    if (at - rec_start != want) {
        printf("FAIL: fixture record is %zu bytes, not %zu\n",
               at - rec_start, want);
        failures++;
    }
}

static void put_track(const char *name, unsigned ticks, unsigned bytes)
{
    memcpy(buf + at, "EZTR", 4); at += 4;
    put16(0);
    memset(buf + at, 0, 0x40);
    memcpy(buf + at, name, strlen(name)); at += 0x40;
    put32(ticks);
    put32(bytes);
}

/* ---- record widths ------------------------------------------------------ */

static void test_record_sizes(void)
{
    check(ez2_chart_record_size(4) == 10, "v4 records are 10 bytes");
    check(ez2_chart_record_size(5) == 11, "v5 records are 11 bytes");
    check(ez2_chart_record_size(6) == 11, "v6 records are 11 bytes");
    check(ez2_chart_record_size(7) == 13, "v7 records are 13 bytes");
    check(ez2_chart_record_size(8) == 13, "v8 records are 13 bytes");
    check(ez2_chart_record_size(3) == 0 && ez2_chart_record_size(9) == 0,
          "an unknown version has no record size");
}

/* v8: the key index is a u16 at +5, which pushes velocity/pan/unk to +7..+9
 * and the length to +10. */
static void test_v8_note(void)
{
    ez2_chart c;

    at = 0;
    put_header(8, "chart-v8", 125.0f, 1, 19584);
    put_track("lane0", 19584, 13 * 2);
    /* a tap */
    rec_begin(480, 1); put16(300); put8(100); put8(0); put8(0); put16(6);
    rec_end(8);
    /* a hold of 96 ticks */
    rec_begin(960, 1); put16(7); put8(127); put8(64); put8(0); put16(6 + 96);
    rec_end(8);

    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_OK, "v8 chart parses");
    check(c.version == 8 && strcmp(c.name, "chart-v8") == 0, "header name");
    check(strcmp(c.name2, "second") == 0,
          "the SECOND 64-byte name at 0x46 exists - the prior RE omits it");
    check(c.bpm == 125.0f && c.ticks_per_measure == 192, "bpm and ticks/measure");
    check(c.track_count == 1 && c.total_ticks == 19584, "track count, total ticks");

    if (c.track_count == 1 && c.tracks[0].note_count == 2) {
        ez2_note *a = &c.tracks[0].notes[0];
        ez2_note *b = &c.tracks[0].notes[1];
        check(strcmp(c.tracks[0].name, "lane0") == 0, "track name");
        check(a->tick == 480 && a->type == EZ2_NOTE_NOTE, "note tick and type");
        check(a->key_index == 300,
              "v8 key index is a u16 - values above 255 are why v7 widened it");
        check(a->velocity == 100 && a->pan == 0, "velocity and pan");
        check(ez2_note_hold_ticks(a) == 0, "length 6 is a tap, not a hold");
        check(b->key_index == 7 && b->velocity == 127 && b->pan == 64,
              "the defaults - full velocity, centre pan");
        check(ez2_note_hold_ticks(b) == 96,
              "length is biased by 6: a hold lasts length - 6 ticks");
    } else {
        check(0, "v8 track contents");
    }
    ez2_chart_free(&c);
}

/* v6: the key index is a u8 at +5 and the length a u16 at +9.
 *
 * THE REGRESSION THIS GUARDS. Reading a v8 chart at the v6 offsets picks up
 * the length byte shifted into the high half - 6 becomes 0x0600 = 1536 - so
 * every note turns into an endless hold. Both widths are pinned here so a
 * single-branch mistake cannot pass. */
static void test_v6_note(void)
{
    ez2_chart c;

    at = 0;
    put_header(6, "chart-v6", 150.0f, 1, 100);
    put_track("lane0", 100, 11);
    rec_begin(240, 1); put8(9); put8(120); put8(32); put8(0); put16(6 + 48);
    rec_end(6);

    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_OK, "v6 chart parses");
    if (c.track_count == 1 && c.tracks[0].note_count == 1) {
        ez2_note *a = &c.tracks[0].notes[0];
        check(a->key_index == 9, "v6 key index is a u8 at +5");
        check(a->velocity == 120 && a->pan == 32, "v6 velocity and pan at +6/+7");
        check(ez2_note_hold_ticks(a) == 48, "v6 length is a u16 at +9");
    } else {
        check(0, "v6 track contents");
    }
    ez2_chart_free(&c);
}

/* The full type table from the matched NoteConvert. The prior RE documents
 * types 1-4 only; the switch has eight arms plus an open-ended tail, and a
 * parser that stops at 4 silently drops events. */
static void test_note_types(void)
{
    ez2_chart c;

    at = 0;
    put_header(8, "types", 100.0f, 1, 0);
    put_track("lane0", 0, 13 * 6);
    rec_begin(0,  EZ2_NOTE_BPM);    putf(174.5f);        rec_end(8);
    rec_begin(10, EZ2_NOTE_VOLUME); put8(42);            rec_end(8);
    rec_begin(20, EZ2_NOTE_BEATS);  put8(4);             rec_end(8);
    rec_begin(30, EZ2_NOTE_MARK);                        rec_end(8);
    rec_begin(40, EZ2_NOTE_T7);     put32(0xdeadbeef);   rec_end(8);
    rec_begin(50, 12); put32(0x11112222); put32(0x33334444); rec_end(8);

    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_OK, "type-table chart parses");
    if (c.track_count == 1 && c.tracks[0].note_count == 6) {
        ez2_note *n = c.tracks[0].notes;
        check(n[0].type == EZ2_NOTE_BPM && n[0].bpm == 174.5f,
              "type 3 carries a float BPM");
        check(n[1].type == EZ2_NOTE_VOLUME && n[1].value == 42,
              "type 2 carries a byte");
        check(n[2].type == EZ2_NOTE_BEATS && n[2].value == 4,
              "type 4 carries beats per measure");
        check(n[3].type == EZ2_NOTE_MARK, "type 5 has no payload");
        check(n[4].type == EZ2_NOTE_T7 && n[4].raw[0] == 0xdeadbeefu,
              "type 7 carries a raw word - the prior RE stops before this");
        check(n[5].type == 12 && n[5].raw[0] == 0x11112222u &&
              n[5].raw[1] == 0x33334444u,
              "types from 8 up carry two raw words");
        check(ez2_note_hold_ticks(&n[0]) == 0,
              "only type 1 can be a hold, whatever its bytes say");
    } else {
        check(0, "type-table track contents");
    }
    ez2_chart_free(&c);
}

static void test_multi_track(void)
{
    ez2_chart c;

    at = 0;
    put_header(8, "multi", 100.0f, 3, 0);
    put_track("a", 0, 13);
    rec_begin(1, 1); put16(1); put8(127); put8(64); put8(0); put16(6);
    rec_end(8);
    put_track("b", 0, 0);                    /* an empty track is normal */
    put_track("c", 0, 13);
    rec_begin(2, 1); put16(2); put8(127); put8(64); put8(0); put16(6);
    rec_end(8);

    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_OK, "multi-track parses");
    if (c.track_count == 3) {
        check(c.tracks[0].note_count == 1 && c.tracks[1].note_count == 0 &&
              c.tracks[2].note_count == 1,
              "an empty track does not break the stride to the next one");
        check(c.tracks[2].notes[0].key_index == 2, "the third track's note");
    } else {
        check(0, "multi-track count");
    }
    ez2_chart_free(&c);
}

static void test_rejection(void)
{
    ez2_chart c;

    at = 0;
    memcpy(buf, "NOPE", 4);
    memset(buf + 4, 0, 0x92);
    at = 0x96;
    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_ERR_MAGIC,
          "a file that is not EZFF is rejected - encrypted input lands here");

    at = 0;
    put_header(3, "old", 100.0f, 0, 0);
    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_ERR_VER,
          "an unknown version is rejected rather than guessed at");

    at = 0;
    put_header(8, "bad", 100.0f, 1, 0);
    memcpy(buf + at, "XXXX", 4); at += 4;
    memset(buf + at, 0, 0x4a); at += 0x4a;
    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_ERR_TRACK,
          "a track header that is not EZTR is rejected");

    at = 0;
    put_header(8, "trunc", 100.0f, 1, 0);
    put_track("a", 0, 9999);                 /* claims far more than is here */
    check(ez2_chart_parse(buf, at, &c) == EZ2_CHART_ERR_TRUNC,
          "a track claiming more data than the file holds is rejected");

    check(ez2_chart_parse(buf, 4, &c) == EZ2_CHART_ERR_SHORT,
          "a file shorter than the header is rejected");
}

/* THE TEMPO MAP, which was three copies until it was one. Two of the three
 * returned milliseconds where the third returned seconds - same arithmetic,
 * three chances to fix a bug in one place and not the others. */
static void test_tempo(void)
{
    ez2_chart c;
    ez2_tempo t;

    /* A chart with no BPM records at all is still a one-point map, which is
     * what lets every caller use the same walk with no special case. */
    memset(&c, 0, sizeof c);
    c.bpm = 150.0f;
    c.ticks_per_measure = 192;
    check(ez2_tempo_build(&c, &t) == EZ2_CHART_OK && t.count == 1,
          "a chart with no BPM changes is a one-point map");
    check(t.points[0].tick == 0 && t.points[0].bpm == 150.0f,
          "carrying the header BPM from tick 0");
    check(ez2_tempo_bpm_at(&t, 99999) == 150.0f,
          "which is in force everywhere");
    check(ez2_tempo_slowest(&t) == 150.0f, "and is the slowest by default");

    /* 192 ticks a measure is 48 a beat, so a beat at 150 BPM is 0.4 s and a
     * measure is 1.6. */
    check(ez2_tempo_seconds(&t, 192, 192) > 1.5999 &&
          ez2_tempo_seconds(&t, 192, 192) < 1.6001,
          "one measure at 150 BPM is 1.6 seconds");
    check(ez2_tempo_ms(&t, 192, 192) > 1599.9 &&
          ez2_tempo_ms(&t, 192, 192) < 1600.1,
          "and ez2_tempo_ms is the same number times a thousand - the unit "
          "split that having three copies produced");
    check(ez2_tempo_seconds(&t, 0, 192) == 0.0, "tick 0 is time 0");
    ez2_tempo_free(&t);

    check(t.points == 0 && t.count == 0, "freeing leaves nothing behind");
    check(ez2_tempo_build(0, &t) < 0, "a null chart is refused");
}

/* A tempo WARP: 5radiomix1p-12yog-piu.ez jumps to 999999 BPM over ticks
 * 3864..4632 with no notes inside. setSpeed @0x40f5c0 takes the value with no
 * clamp (step = 60000 / ((tpm/4) * bpm) ms a tick) and advance @0x4146a0 runs
 * the span's ticks in under a millisecond; the port used to drop every change
 * above 1000 BPM and play the span as 4.8 s of silence. */
static void test_tempo_warp(void)
{
    ez2_chart c;
    ez2_track tr;
    ez2_note n[2];
    ez2_tempo t;
    double a, b;

    memset(&c, 0, sizeof c);
    memset(&tr, 0, sizeof tr);
    memset(n, 0, sizeof n);
    c.bpm = 200.0f;
    c.ticks_per_measure = 192;
    n[0].type = EZ2_NOTE_BPM; n[0].tick = 3864; n[0].bpm = 999999.0f;
    n[1].type = EZ2_NOTE_BPM; n[1].tick = 4632; n[1].bpm = 200.0f;
    tr.note_count = 2;
    tr.notes = n;
    c.track_count = 1;
    c.tracks = &tr;

    check(ez2_tempo_build(&c, &t) == EZ2_CHART_OK && t.count == 3,
          "a 999999 BPM change is kept in the tempo map");
    a = ez2_tempo_ms(&t, 3864, 192);
    b = ez2_tempo_ms(&t, 4632, 192);
    /* 768 ticks at 48 a beat = 16 beats; 16 * 60000 / 999999 = 0.96 ms */
    check(b - a > 0.95 && b - a < 0.97,
          "and its 768 ticks pass in 0.96 ms, not 4800");
    check(a > 3864.0 * 60000.0 / (48.0 * 200.0) - 0.01 &&
          a < 3864.0 * 60000.0 / (48.0 * 200.0) + 0.01,
          "while the time up to the warp is unchanged");
    check(ez2_tempo_tick_at_ms_f(&t, a + 1.0, 192) >= 4632.0,
          "one millisecond after the warp starts, the clock is past it");
    ez2_tempo_free(&t);
}

/* THE MEASURE LINES FOLLOW THE TYPE-4 RECORDS (m42b550): 8backtore's SHD
 * shape - 4/4, then 2/4 from 5760, 1/4 from 7296, 4/4 again from 7488. */
static void test_bar_lines(void)
{
    ez2_note n[4];
    ez2_track tr[2];
    ez2_chart c;
    unsigned *l = 0;
    int k, i, ok;
    static const unsigned beats[4] = { 4, 2, 1, 4 };
    static const unsigned ticks[4] = { 0, 5760, 7296, 7488 };

    memset(n, 0, sizeof n);
    memset(tr, 0, sizeof tr);
    memset(&c, 0, sizeof c);
    for (i = 0; i < 4; i++) {
        n[i].type = EZ2_NOTE_BEATS;
        n[i].tick = ticks[i];
        n[i].value = (unsigned char)beats[i];
    }
    tr[1].notes = n;                     /* on track 1, so none is assumed */
    tr[1].note_count = 4;
    c.ticks_per_measure = 192;
    c.track_count = 2;
    c.tracks = tr;

    k = ez2_chart_bar_lines(&c, 7680, &l);
    check(k == 30 + 16 + 4 + 2, "30 bars of 4, 16 of 2, 4 of 1, then 4/4 to 7680");
    ok = k > 31 && l[0] == 0 && l[29] == 5568 && l[30] == 5760 && l[31] == 5856;
    check(ok, "the 2/4 bars start where the record is, 96 ticks apart");
    ok = k == 52 && l[46] == 7296 && l[49] == 7440 && l[50] == 7488 && l[51] == 7680;
    check(ok, "1/4 bars 48 apart, then 192 again from 7488");
    free(l);

    tr[1].note_count = 0;                /* no record at all: 4/4 */
    k = ez2_chart_bar_lines(&c, 768, &l);
    check(k == 5 && l[4] == 768, "a chart with no record is 4/4");
    free(l);
}

int main(void)
{
    test_bar_lines();
    test_tempo();
    test_tempo_warp();
    test_record_sizes();
    test_v8_note();
    test_v6_note();
    test_note_types();
    test_multi_track();
    test_rejection();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
