/* Tests for judgement, scoring, combo and the groove gauge.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * These are the strictest tests in the port, because this is the "must be
 * exact" column: a replay of the same chart with the same inputs has to
 * produce the same numbers as the original. Self-contained - no game data.
 */
#include "../ez2/score.h"
#include "../ez2/songini.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* ---- the per-note score ------------------------------------------------- */

/* The exact values matter more than the formula's shape: they are what pin
 * TRUNCATION against the prior RE's `round()`. */
static void test_note_value(void)
{
    check(ez2_score_note_value(1) == 250, "the first note is worth exactly 250");
    check(ez2_score_note_value(2) == 265, "combo 2 is 265");
    check(ez2_score_note_value(3) == 273,
          "combo 3 is 273 - TRUNCATED. round(50*log10(3)+250) would be 274, "
          "which is where the prior RE's paraphrase diverges");
    check(ez2_score_note_value(10) == 300, "combo 10 is 300");
    check(ez2_score_note_value(100) == 350, "combo 100 is 350");
    check(ez2_score_note_value(0) == 0, "combo 0 scores nothing");

    check(ez2_score_max(1) == 250, "the maximum over one note is 250");
    check(ez2_score_max(3) == 250 + 265 + 273,
          "the maximum is the same value accumulated, not notes * 300");
}

/* ---- judgement windows -------------------------------------------------- */

static void windows(ez2_song_ini *ini, int k, int c, int g, int m)
{
    ez2_song_ini_defaults(ini);
    ini->kool_ms = k; ini->cool_ms = c; ini->good_ms = g; ini->miss_ms = m;
}

static void test_judge(void)
{
    ez2_song_ini ini;

    windows(&ini, 6, 24, 50, 70);

    check(ez2_judge(0.0, &ini)    == EZ2_J_KOOL, "dead on is KOOL");
    check(ez2_judge(6.0, &ini)    == EZ2_J_KOOL, "the KOOL edge is inclusive");
    check(ez2_judge(-6.0, &ini)   == EZ2_J_KOOL, "early and late are symmetric");
    check(ez2_judge(6.5, &ini)    == EZ2_J_COOL, "just past KOOL is COOL");
    check(ez2_judge(-24.0, &ini)  == EZ2_J_COOL, "the COOL edge");
    check(ez2_judge(30.0, &ini)   == EZ2_J_GOOD, "inside GOOD");
    check(ez2_judge(50.0, &ini)   == EZ2_J_GOOD, "the GOOD edge");

    check(ez2_judge(60.0, &ini)   == EZ2_J_MISS,
          "between GOOD and MISS is a real MISS, not a soft late - this is the "
          "band that makes off-beat mashing cost combo and gauge");
    check(ez2_judge(70.0, &ini)   == EZ2_J_MISS, "the MISS edge still consumes");
    check(ez2_judge(70.1, &ini)   == EZ2_J_NONE,
          "past the MISS window the press is a stray and consumes no note");
    check(ez2_judge(-500.0, &ini) == EZ2_J_NONE, "a far-early press is a stray");
}

/* ---- combo, score and the gauge ----------------------------------------- */

static void test_perfect_play(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;
    const int N = 500;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < N; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);

    check(s.counts[EZ2_J_KOOL] == N, "every note tallied");
    check(s.combo == N && s.max_combo == N, "combo ran the whole way");
    check(s.score == ez2_score_max(N),
          "A PERFECT PLAY SCORES EXACTLY THE THEORETICAL MAXIMUM. This is the "
          "invariant that ties the play formula to rank()'s divisor");
    check(fabs(ez2_score_rate(&s, N) - 100.0) < 1e-9, "and rates 100%");
    check(ez2_score_rank(ez2_score_rate(&s, N)) == 10, "which is S4");
    check(strcmp(ez2_rank_name(10), "S4") == 0, "rank 10 is named S4");
}

/* The score depends ONLY on the combo, never on which tier was hit. A
 * GOOD-only full combo scores the same as a KOOL-only one. That is not an
 * oversight: tiers differentiate the GAUGE and the second ladder, which is
 * exactly why a second ladder exists. */
static void test_score_is_tier_independent(void)
{
    ez2_song_ini ini;
    ez2_score kool, good;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&kool, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_init(&good, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 200; i++) {
        ez2_score_apply(&kool, EZ2_J_KOOL, &ini);
        ez2_score_apply(&good, EZ2_J_GOOD, &ini);
    }
    check(kool.score == good.score,
          "a GOOD-only full combo scores the same as a KOOL-only one");
    check(ez2_score_rank_hits(&kool, 200) == 6 &&
          ez2_score_rank_hits(&good, 200) == 0,
          "the hit-percentage ladder is what tells them apart");
}

static void test_combo_break(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);

    for (i = 0; i < 10; i++)
        ez2_score_apply(&s, EZ2_J_COOL, &ini);
    ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(s.combo == 0, "a MISS resets the combo");
    check(s.max_combo == 10, "but the maximum is remembered");

    ez2_score_apply(&s, EZ2_J_COOL, &ini);
    check(s.combo == 1, "and the next hit starts again from one");
    check(s.notes == 12, "every resolved note counts toward the total");
}

/* Hold ticks advance the DISPLAY combo only. Merging them into the scoring
 * combo pushes a real full-combo play to 101.02%, which is how the two
 * counters came to be separate. */
static void test_hold_ticks(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 10; i++) {
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
        ez2_score_add_hold_ticks(&s, 4);
    }
    check(s.combo == 10, "hold ticks do NOT advance the scoring combo");
    check(s.display_combo == 50, "they do advance the displayed one");
    check(s.max_combo == 50, "and the maximum follows the displayed one");
    check(s.score == ez2_score_max(10),
          "so a full combo with holds still scores exactly the maximum");
    check(s.notes == 10, "and a tick is not a note");
}

static void test_gauge(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);   /* COOL +0.2, GOOD +0.1, MISS -1.8 */

    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_apply(&s, EZ2_J_COOL, &ini);
    check(s.gauge == EZ2_GAUGE_MAX, "the gauge is clamped at its ceiling");

    ez2_score_init(&s, 50.0f, EZ2_GAUGE_MAX);
    ez2_score_apply(&s, EZ2_J_COOL, &ini);
    check(fabs(s.gauge - 50.2f) < 1e-4, "a COOL adds its rate");
    ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(fabs(s.gauge - 48.4f) < 1e-4, "a MISS drains its rate");

    ez2_score_init(&s, 1.0f, EZ2_GAUGE_MAX);
    ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(s.gauge == 0.0f && s.failed == 1,
          "the gauge floors at zero and the failure is remembered");

    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 1000; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.gauge == EZ2_GAUGE_MAX,
          "KOOL uses COOL's rate - there is no separate Kool key in the .ini");
}

static void test_rank_ladders(void)
{
    check(ez2_score_rank(100.0) == 10 && ez2_score_rank(99.9) == 9,
          "the score ladder's top step is exactly 100%");
    check(ez2_score_rank(85.0) == 5 && ez2_score_rank(84.9) == 4,
          "an A needs 85%");
    check(ez2_score_rank(49.9) == 0, "below 50% is an F");
    check(strcmp(ez2_rank_name(0), "F") == 0 &&
          strcmp(ez2_rank_name(6), "S") == 0, "the ladder names");
}

/* ---- the per-chart .ini ------------------------------------------------- */

static void test_song_ini(void)
{
    static const char text[] =
        "[General]\r\n"
        "Level = 12\r\n"
        "MeasureScale = 1.6\r\n"
        "\r\n"
        "[JudgmentDelta]\r\n"
        "Kool = 6\r\n"
        "Cool = 21\r\n"
        "Good = 40\r\n"
        "Miss = 56\r\n"
        "\r\n"
        "[GaugeUpDownRate]\r\n"
        "Cool = 0.3\r\n"
        "Good = 0.2\r\n"
        "Miss = -1.8\r\n"
        "Fail = -4.5\r\n";
    ez2_song_ini ini;

    check(ez2_song_ini_parse(text, sizeof text - 1, &ini) == EZ2_SONG_INI_OK,
          "a per-chart .ini parses");
    check(ini.level == 12 && fabs(ini.measure_scale - 1.6) < 1e-5,
          "[General]");
    check(ini.kool_ms == 6 && ini.cool_ms == 21 && ini.good_ms == 40 &&
          ini.miss_ms == 56,
          "the windows come from the FILE - they are per-chart data, and these "
          "are a real chart's, different from the code defaults");
    check(fabs(ini.gauge_cool - 0.3) < 1e-5 && fabs(ini.gauge_miss + 1.8) < 1e-5,
          "[GaugeUpDownRate]");
    check(fabs(ini.gauge_kool - ini.gauge_cool) < 1e-6,
          "KOOL's gauge rate mirrors COOL's - the .ini has no Kool key and "
          "the section parser @0x4206e0 copies it");
    check(ini.had_general && ini.had_judgment && ini.had_gauge,
          "all three sections were seen");
}

static void test_song_ini_defaults(void)
{
    ez2_song_ini ini;

    ez2_song_ini_defaults(&ini);
    check(ini.level == 99, "a missing file means Level 99");
    check(ini.kool_ms == 6 && ini.cool_ms == 24 && ini.good_ms == 36 &&
          ini.miss_ms == 72,
          "the code defaults are 72/36/24/6 in Miss/Good/Cool/Kool order");
    check(fabs(ini.gauge_cool - 0.2) < 1e-6 && fabs(ini.gauge_good - 0.1) < 1e-6 &&
          fabs(ini.gauge_miss + 1.8) < 1e-6 && fabs(ini.gauge_fail + 4.8) < 1e-6,
          "and the default gauge rates");

    /* A file that exists but omits a section keeps the defaults. The original
     * would read uninitialised memory there; every shipped .ini has both
     * sections, so the path never fires on real data. */
    {
        static const char partial[] = "[General]\nLevel = 3\n";
        ez2_song_ini p;
        ez2_song_ini_parse(partial, sizeof partial - 1, &p);
        check(p.level == 3 && p.kool_ms == 6 && p.miss_ms == 72,
              "a partial .ini keeps the defaults for what it omits");
    }
}

static void test_ini_modifiers(void)
{
    ez2_song_ini ini;

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_mode_bonus(&ini, 5);
    check(fabs(ini.gauge_cool - 0.25) < 1e-6 && fabs(ini.gauge_good - 0.12) < 1e-6,
          "SpaceMix (mode 5) adds +0.05 COOL and +0.02 GOOD");

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_mode_bonus(&ini, 1);
    check(fabs(ini.gauge_cool - 0.2) < 1e-6, "other modes get no bonus");

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_hard_gauge(&ini);
    check(fabs(ini.gauge_miss + 3.6) < 1e-5 && fabs(ini.gauge_fail + 9.6) < 1e-5,
          "hard gauge doubles the MISS and FAIL drains only");
}

/* ---- long notes --------------------------------------------------------- */

static void test_long_notes(void)
{
    check(ez2_long_note_divisor(0) == 4, "sub-type 0 takes the default divisor");
    check(ez2_long_note_divisor(1) == 2 && ez2_long_note_divisor(2) == 6 &&
          ez2_long_note_divisor(3) == 8 && ez2_long_note_divisor(4) == 16 &&
          ez2_long_note_divisor(5) == 24, "sub-types 1..5 select their own");
    check(ez2_long_note_divisor(6) == 4 && ez2_long_note_divisor(20) == 4,
          "6 and 20 - the two non-zero sub-types that actually ship - fall "
          "back to the default, so only the single sub-type 3 note in the "
          "whole game gets a different grid");

    /* 192 ticks a measure, 4 beats a measure, default divisor 4 -> a tick
     * every 12 chart ticks. */
    check(ez2_long_note_ticks(96, 192, 0) == 8, "a half-measure hold ticks 8");
    check(ez2_long_note_ticks(96, 192, 3) == 16, "sub-type 3 ticks twice as often");
    check(ez2_long_note_ticks(0, 192, 0) == 0, "a zero-length hold ticks not at all");
}

int main(void)
{
    test_note_value();
    test_judge();
    test_perfect_play();
    test_score_is_tier_independent();
    test_combo_break();
    test_hold_ticks();
    test_gauge();
    test_rank_ladders();
    test_song_ini();
    test_song_ini_defaults();
    test_ini_modifiers();
    test_long_notes();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
