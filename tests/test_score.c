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
    /* THE KEYS MODES SCORE BY TIER, FLAT. PlayerSlot::commit @0x42e620 adds
     * table[grade] with no combo multiplier in normal mode. */
    check(ez2_score_value(EZ2_J_KOOL) == 300, "a KOOL is worth 300");
    check(ez2_score_value(EZ2_J_COOL) == 150, "a COOL is 150");
    check(ez2_score_value(EZ2_J_GOOD) == 41,  "a GOOD is 41");
    check(ez2_score_value(EZ2_J_FAIL) == 0 && ez2_score_value(EZ2_J_MISS) == 0,
          "and the two bottom tiers score nothing");

    check(ez2_score_max(1) == 300 && ez2_score_max(1364) == 409200,
          "the maximum is FLAT - notes * 300, what rank @0x42e190 divides by");

    /* EZ2CATCH's model, which is what this file used to test as if it were
     * everyone's. Kept because ez2catch is a real mode and because
     * port/oracle checks it against the original's own compiled code. */
    check(ez2_catch_note_value(1) == 250, "Catch's first note is 250");
    check(ez2_catch_note_value(3) == 273,
          "Catch's combo 3 is 273 - TRUNCATED. round(50*log10(3)+250) would "
          "be 274, which is where the prior RE's paraphrase diverges");
    check(ez2_catch_note_value(100) == 350, "and its combo 100 is 350");
    check(ez2_catch_score_max(3) == 250 + 265 + 273,
          "Catch's maximum accumulates that value, note by note");
}

/* ---- judgement windows -------------------------------------------------- */

static void windows(ez2_song_ini *ini, int k, int c, int g, int m)
{
    ez2_song_ini_defaults(ini);
    ini->kool_ticks = k; ini->cool_ticks = c;
    ini->good_ticks = g; ini->miss_ticks = m;
}

/* Every delta below is in TICKS of 1/192 beat, which is what the judge counts
 * (docs/judge-timing.md). Reading them as milliseconds is the mistake this
 * whole unit is here to prevent. */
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

    check(ez2_judge(60.0, &ini)   == EZ2_J_FAIL,
          "the band between GOOD and MISS is FAIL, not MISS - game grade 2, "
          "the +0x1cc counter");
    check(ez2_judge(70.0, &ini)   == EZ2_J_FAIL, "the outer edge still consumes");
    check(ez2_judge(70.1, &ini)   == EZ2_J_NONE,
          "past the MISS window the press is a stray and consumes no note");
    check(ez2_judge(-500.0, &ini) == EZ2_J_NONE, "a far-early press is a stray");

    /* MISS is reachable only through EZ2_JUDGE_UNHIT - a note nobody pressed.
     * The judge core never emits game grade 1. */
    check(EZ2_JUDGE_UNHIT == EZ2_J_MISS,
          "an unpressed note is the only source of a MISS");
}

/* The game numbers its grades worst-first and the port best-first, and the
 * score commit @0x472fc0 pins it: `add [this + 0x1c4 + grade*4], 1`. */
static void test_game_grade_numbering(void)
{
    check(EZ2_GAME_GRADE(EZ2_J_KOOL) == 5 && EZ2_GAME_GRADE(EZ2_J_COOL) == 4 &&
          EZ2_GAME_GRADE(EZ2_J_GOOD) == 3 && EZ2_GAME_GRADE(EZ2_J_FAIL) == 2 &&
          EZ2_GAME_GRADE(EZ2_J_MISS) == 1,
          "game grade = 6 - ez2_judgement, so the counter block at "
          "+0x1c8..+0x1d8 runs MISS, FAIL, GOOD, COOL, KOOL");
}

/* ---- the tick, and what it costs to get it wrong ------------------------- */

static void test_tick_unit(void)
{
    ez2_song_ini ini;

    /* 60000 / (192 * bpm). The doc's table, to the same two places. */
    check(fabs(ez2_tick_ms(120.0) - 2.604) < 0.001, "a tick is 2.60 ms at 120 bpm");
    check(fabs(ez2_tick_ms(150.0) - 2.083) < 0.001, "2.08 ms at 150");
    check(fabs(ez2_tick_ms(200.0) - 1.5625) < 1e-6, "1.56 ms at 200");
    check(fabs(ez2_tick_ms(0.0) - ez2_tick_ms(120.0)) < 1e-9,
          "a chart with no tempo falls back to EzChart::reset's 120");

    /* THE WINDOWS ARE BEAT-RELATIVE, which is the whole point: the same press
     * and the same .ini grade differently on charts of different tempo,
     * because a faster chart packs more ticks into the same millisecond.
     * Defaults, widened, are 9/27/39/75 ticks. */
    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_judge_widening(&ini, 0);

    /* 20 ms = 7.68 ticks at 120 bpm, 12.8 at 200. */
    check(ez2_judge_ms(20.0, 120.0, &ini) == EZ2_J_KOOL &&
          ez2_judge_ms(20.0, 200.0, &ini) == EZ2_J_COOL,
          "a 20 ms press is a KOOL at 120 bpm and only a COOL at 200");

    /* 90 ms = 34.6 ticks at 120 bpm, 57.6 at 200 - across the GOOD edge. */
    check(ez2_judge_ms(90.0, 120.0, &ini) == EZ2_J_GOOD &&
          ez2_judge_ms(90.0, 200.0, &ini) == EZ2_J_FAIL,
          "AND A 90 ms PRESS IS A GOOD AT 120 BPM AND A FAIL AT 200 - a port "
          "that judges in milliseconds plays a different game on every chart "
          "but one");

    /* A tick is 1/192 beat, NOT the .ez file's 1/48. Getting that wrong is a
     * factor of four on every window. */
    check(EZ2_TICKS_PER_BEAT == 192,
          "the judge's tick is the director's rescaled 1/192, not the file's 1/48");
}

static void test_judge_widening(void)
{
    ez2_song_ini ini;

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_judge_widening(&ini, 0);
    check(ini.kool_ticks == 9 && ini.cool_ticks == 27 && ini.good_ticks == 39 &&
          ini.miss_ticks == 75,
          "the game judges with the file's windows +3 (@0x430793), so the "
          "6/24/36/72 defaults are really 9/27/39/75");

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_judge_widening(&ini, 1);
    check(ini.kool_ticks == 7 && ini.miss_ticks == 73,
          "alternate mode (0x1b2eb6c set) widens by +1 instead");

    /* The widening is what makes a dead-centre press KOOL rather than the
     * file's number being the KOOL edge. */
    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_judge_widening(&ini, 0);
    check(ez2_judge(8.0, &ini) == EZ2_J_KOOL,
          "8 ticks out is a KOOL only because of the widening");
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
          "A PERFECT PLAY SCORES EXACTLY THE THEORETICAL MAXIMUM - N KOOLs at "
          "300 against a maximum of N*300. This is the invariant, and it is "
          "what confirmed the flat model against the combo-multiplier reading");
    check(fabs(ez2_score_rate(&s, N) - 100.0) < 1e-9, "and rates 100%");
    check(ez2_score_rank(ez2_score_rate(&s, N)) == 10, "which is S4");
    check(strcmp(ez2_rank_name(10), "S4") == 0, "rank 10 is named S4");
}

/* THE SCORE DEPENDS ON THE TIER - corrected 2026-08-09. This test previously
 * asserted the opposite, because the port was implementing EZ2CATCH's scorer,
 * where the value depends only on the combo. In the keys modes a GOOD-only
 * full combo scores 41/300 of a KOOL-only one, which is a 7x difference and
 * about as far from "tier-independent" as a model can get. */
static void test_score_depends_on_tier(void)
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
    check(kool.score == 200 * 300 && good.score == 200 * 41,
          "a KOOL-only full combo scores 300 a note and a GOOD-only one 41");
    check(kool.score > good.score * 7,
          "so the tier dominates the score - it is not a tie-breaker");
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

    /* AND SO DOES A FAIL. @0x42e747 puts grades 5, 4 and 3 in the
     * combo-increment arm and grades 2 and 1 in the reset arm - both reach
     * @0x42e6fa. This file used to assert the opposite, from Catch's commit
     * @0x472fc0, which is a different director. */
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 10; i++)
        ez2_score_apply(&s, EZ2_J_COOL, &ini);
    ez2_score_apply(&s, EZ2_J_FAIL, &ini);
    check(s.combo == 0, "a FAIL resets the combo as well - grade 2 is in the "
                        "reset arm, not the increment one");
    check(s.max_combo == 10, "with the maximum still remembered");
    check(s.score == 10 * 150, "and it scored nothing");

    /* GOOD stays in the increment arm - it is grouped with COOL and KOOL. */
    ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(s.combo == 1, "a GOOD does not break it");
}

/* A HOLD'S INSTALMENTS ARE SCORED NOTES. The live trace (oracle-30912708,
 * 2026-08-16) shows every one of them as `commit(grade, 1, 1)` through the
 * sink, and the game's own note total counting them; the two-counter model
 * this test used to defend is gone. */
static void test_hold_ticks(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 10; i++) {
        /* A one-beat hold (raw length 48) at 192 to the measure: 3 instalments. */
        ez2_score_hold_press(&s, 0, EZ2_J_KOOL, 48, (unsigned)(i * 96), 0, 192, &ini);
        ez2_score_hold_advance(&s, (unsigned)(i * 96) + 96, &ini);
        ez2_score_hold_advance(&s, (unsigned)(i * 96) + 96, &ini);
        ez2_score_hold_advance(&s, (unsigned)(i * 96) + 96, &ini);
        ez2_score_hold_advance(&s, (unsigned)(i * 96) + 96, &ini);
    }
    check(s.combo == 40, "the head and its three instalments each advance the combo");
    check(s.max_combo == 40, "and the maximum follows");
    check(s.notes == 40, "an instalment IS a note");
    check(s.score == ez2_score_max(40),
          "so a full combo with holds scores the maximum over heads + instalments");
    check(ez2_score_hold_pending(&s) == 0, "and nothing is left owed");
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
    check(fabs(s.gauge - 45.4f) < 1e-4,
          "a MISS drains the .ini's `Fail` rate (-4.8), not its `Miss` rate - "
          "the sink @0x42e620 indexes director+0x308+grade*4 and grade 1 lands "
          "on the slot the parser filled from the file's LAST value");

    ez2_score_init(&s, 50.0f, EZ2_GAUGE_MAX);
    ez2_score_apply(&s, EZ2_J_FAIL, &ini);
    check(fabs(s.gauge - 48.2f) < 1e-4,
          "and a FAIL drains the `Miss` rate (-1.8) - mistiming a note costs "
          "LESS than never touching it, which is the opposite of what this "
          "file claimed before 2026-08-10");

    ez2_score_init(&s, 1.0f, EZ2_GAUGE_MAX);
    ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(s.gauge == 0.0f && s.failed == 1,
          "the gauge floors at zero and the failure is remembered");
    ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.gauge == 0.0f,
          "AND A DEAD GAUGE STAYS DEAD - @0x42e7e6 tests `gauge > 0` before "
          "adding, so no later note lifts it off the floor");

    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 1000; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.gauge == EZ2_GAUGE_MAX,
          "KOOL uses COOL's rate - there is no separate Kool key in the .ini");
}

/* CV2MIX IS ITS OWN MODEL - value table, multiplier, combo rule and ladder. */
static void test_cv2_model(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    check(ez2_cv2_multiplier(0) == 1.0f && ez2_cv2_multiplier(1) == 1.0f,
          "the CV2 multiplier is 1 below combo 2 - mult[0] and mult[1] in the "
          "table @0x4a9160");
    check(ez2_cv2_multiplier(2000) == ez2_cv2_multiplier(1499),
          "and it clamps at 1499 (`cmp eax,0x5dc` @0x42e7a1)");
    /* Four entries checked against the real table, which is game data and is
     * computed rather than copied - see ez2_cv2_multiplier. */
    check(fabs(ez2_cv2_multiplier(2)    - 1.10034f) < 1e-5 &&
          fabs(ez2_cv2_multiplier(3)    - 1.15904f) < 1e-5 &&
          fabs(ez2_cv2_multiplier(100)  - 1.6666670f) < 1e-5 &&
          fabs(ez2_cv2_multiplier(1499) - 2.0586009f) < 1e-5,
          "1 + log10(c)/3 reproduces the shipped table entry for entry");

    check(ez2_cv2_note_value(EZ2_J_KOOL, 0) == 170 &&
          ez2_cv2_note_value(EZ2_J_COOL, 0) == 100 &&
          ez2_cv2_note_value(EZ2_J_GOOD, 0) == 40,
          "the CV2 value table is 170/100/40, not 300/150/41");
    check(ez2_cv2_note_value(EZ2_J_MISS, 5) == 0 &&
          ez2_cv2_note_value(EZ2_J_FAIL, 5) == 0,
          "and the bottom two tiers score nothing under it too");
    /* 170 * 1.10034 = 187.06 -> 187, TRUNCATED. Rounding would give 187 here
     * too, so pick a value where they differ: 100 * 1.15904 = 115.904. */
    check(ez2_cv2_note_value(EZ2_J_COOL, 3) == 115,
          "the multiply is TRUNCATED, not rounded - cvttss2si @0x42e7bc");

    /* GOOD scores but does not build the combo. */
    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_CV2);
    for (i = 0; i < 10; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.combo == 9,
          "ten KOOLs build a combo of NINE - the first hit after a break "
          "assigns count-1 rather than adding (the f1c0 latch @0x42e72e), so "
          "CV2's combo runs one behind. Found by the oracle's sink arm, which "
          "agreed on the score and not on the counter");
    ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(s.combo == 9,
          "and a GOOD scores without advancing it - @0x42e6a7 sends only "
          "grades 5 and 4 to the increment arm");
    check(s.score > 0, "but it did score");
    ez2_score_apply(&s, EZ2_J_FAIL, &ini);
    check(s.combo == 0, "a FAIL still breaks it");
    ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.combo == 0,
          "and the latch is cleared with it, so the next hit restarts at zero "
          "rather than continuing from one");

    /* A full combo is exactly the maximum, which is the invariant that
     * confirms the off-by-one in the combo the score is taken at. */
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_CV2);
    for (i = 0; i < 500; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.score == ez2_cv2_score_max(500),
          "a 500-note full combo scores exactly ez2_cv2_score_max");
    check(fabs(ez2_score_rate(&s, 500) - 100.0) < 1e-9,
          "so the rate is exactly 100%");

    /* AND THE LADDER IS THE HIT RATE, NOT THE SCORE. */
    check(ez2_score_grade(&s, 500) == 6,
          "a CV2 full combo is the top of its SEVEN-step ladder, which is 6");
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_CV2);
    for (i = 0; i < 60; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    for (i = 0; i < 40; i++)
        ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(ez2_score_grade(&s, 100) == 2,
          "60 KOOL and 40 GOOD is a 60% HIT rate - grade 2 - and the ladder "
          "@0x42e1ef selects reads the hits, not the score");

    /* And the two ladders really do disagree - measured rather than guessed:
     * 90 KOOL and 10 GOOD rates 91.61% on the score, which is step 6 of
     * eleven, and 90% on the hits, which is step 5 of seven. */
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_CV2);
    for (i = 0; i < 90; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    for (i = 0; i < 10; i++)
        ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(ez2_score_grade(&s, 100) == 5 &&
          ez2_score_rank(ez2_score_rate(&s, 100)) == 6,
          "the two ladders give different answers for the same CV2 play, "
          "which is what makes the choice of ladder load-bearing");

    /* The mechanism, stated directly so a refactor cannot quietly reroute it. */
    check(ez2_score_grade(&s, 100) == ez2_score_rank_hits(&s, 100),
          "ez2_score_grade IS the hit ladder under the CV2 model...");
    ez2_score_set_model(&s, EZ2_SCORE_KEYS);
    check(ez2_score_grade(&s, 100) ==
              ez2_score_rank(ez2_score_rate(&s, 100)),
          "...and the score ladder under every other one");
}

/* THE FOURTH STATE: a Radio mode (6 or 7) under the mode-select hard option
 * (`g_1b2ea20`, set @0x44d802). The sink's gate at 0x42e638 swaps in the
 * alternate value table and changes NOTHING else - `g_1b2eb6c` stays zero,
 * so no multiplier, keys combo rules, and the eleven-step score ladder
 * against an unconditional notes*300 (@0x42e190). Every rule here is read
 * off matched code, and the oracle's sink arm runs the real sink in this
 * state (g_1b2ea20 + mode 6) against this model. */
static void test_keys_alt_model(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    check(ez2_score_value_alt(EZ2_J_KOOL) == 170 &&
          ez2_score_value_alt(EZ2_J_COOL) == 100 &&
          ez2_score_value_alt(EZ2_J_GOOD) == 40,
          "the hard option's table is {40, 100, 170} - the same constants "
          "CV2 multiplies, added flat here");
    check(ez2_score_value_alt(EZ2_J_FAIL) == 0 &&
          ez2_score_value_alt(EZ2_J_MISS) == 0,
          "and the failing grades still score nothing");

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_KEYS_ALT);
    for (i = 0; i < 100; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.score == 100 * 170,
          "a hundred KOOLs score exactly 100 * 170 - FLAT, no multiplier: "
          "the multiplier branch @0x42e793 tests g_1b2eb6c, which the hard "
          "option does not touch");
    check(s.combo == 100,
          "and the combo is 100, not CV2's 99 - the f1c0 latch is inside "
          "the CV2 arm");

    ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(s.combo == 101,
          "a GOOD advances the combo - @0x42e747 groups grades 5, 4 AND 3, "
          "unlike CV2's @0x42e6a7");
    ez2_score_apply(&s, EZ2_J_FAIL, &ini);
    check(s.combo == 0, "and grade 2 still breaks it - the keys reset arm");

    /* THE POINT OF THE WHOLE STATE: the achievable maximum and the grading
     * denominator DIFFER. The rank @0x42e190 divides by notes*300 whatever
     * table filled the score, so a flawless play reads 56.67% - grade 1 on
     * the eleven-step ladder. Byte-verified end to end (the table and the
     * multiplier gate in the matched sink, the unconditional denominator in
     * the ladder, PORT-ROADMAP Block 1). */
    check(ez2_score_max_for(EZ2_SCORE_KEYS_ALT, 100) == 100 * 300,
          "the grading maximum stays notes * 300");
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_KEYS_ALT);
    for (i = 0; i < 100; i++)
        ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(fabs(ez2_score_rate(&s, 100) - 17000.0 / 30000.0 * 100.0) < 1e-9,
          "so a FLAWLESS play rates 56.67%");
    check(ez2_score_grade(&s, 100) == 1,
          "which on the eleven-step score ladder is grade 1 - a perfect "
          "run capped at E, the oddity the roadmap records; the hit rate "
          "is 100% but the ladder @0x42e1ef selects reads the score");
}

/* THE GAME-OVER RULE DEPENDS ON THE PLAYER COUNT - @0x42ea05 raises on your
 * own zero when you play alone, @0x42e83e only when BOTH players are down.
 * The oracle's 2P sweep runs the matched sink with a real second slot
 * against this rule at every event; this is the cheap always-on version. */
static void test_game_over_rule(void)
{
    ez2_song_ini ini;
    ez2_score a, b;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&a, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_init(&b, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);

    for (i = 0; i < 40; i++)
        ez2_score_apply(&a, EZ2_J_MISS, &ini);
    check(a.failed, "forty misses kill a gauge");
    check(ez2_score_game_over(&a, NULL),
          "alone, that is game over - @0x42ea05 raises on its own zero");
    check(!ez2_score_game_over(&a, &b),
          "with a partner still standing it is NOT - @0x42e83e raises only "
          "when both are down, so a 2P run plays on");
    ez2_score_apply(&a, EZ2_J_KOOL, &ini);
    check(a.score > 0 && a.failed,
          "and the dead player keeps scoring while staying down - the down "
          "state is sticky, as the sink's global flags are");
    for (i = 0; i < 40; i++)
        ez2_score_apply(&b, EZ2_J_MISS, &ini);
    check(ez2_score_game_over(&a, &b),
          "both down is game over");
    check(!ez2_score_game_over(NULL, NULL),
          "and no players is not");
}

/* The gauge-over's counter is the RUN OF COMBO BREAKS (g_1b5f19c): +1 per
 * flagged break @0x42e720, 0 on every flagged combo increment @0x42e78d, and
 * Panel::m429170 raises only on a dead panel with the run at >= 50
 * (0x429322). The oracle's --breaks arm checks the same counter against the
 * original's own sink; this is the part that runs without the VC toolchain. */
static void test_gauge_over_run(void)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    for (i = 0; i < 40; i++)
        ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(s.failed && s.break_run == 40 && !ez2_score_gauge_over(&s),
          "a gauge dead after forty misses is not yet over: the run is 40");
    ez2_score_apply(&s, EZ2_J_KOOL, &ini);
    check(s.break_run == 0,
          "a note landed after the death zeroes the run - the dead player "
          "plays on");
    for (i = 0; i < 49; i++)
        ez2_score_apply(&s, i & 1 ? EZ2_J_FAIL : EZ2_J_MISS, &ini);
    check(!ez2_score_gauge_over(&s), "49 breaks in a row: still playing");
    ez2_score_apply(&s, EZ2_J_FAIL, &ini);
    check(ez2_score_gauge_over(&s),
          "the 50th, of either failing grade, raises the gauge-over");
    ez2_score_commit(&s, EZ2_J_KOOL, 1, 0, &ini);
    check(s.break_run == 50, "a zero-flag hit does not reset the run");

    /* RubyMix: `g_modeIndex == 1` zeroes the run while the latch is clear. */
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    s.ruby = 1;
    for (i = 0; i < 40; i++)
        ez2_score_apply(&s, EZ2_J_MISS, &ini);
    check(s.failed && s.break_run < 40,
          "under RubyMix the run only starts counting at the death "
          "(0x42e710), so forty misses from full leave it short");

    /* CV2: a GOOD neither builds the combo nor resets the run. */
    ez2_score_init(&s, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&s, EZ2_SCORE_CV2);
    for (i = 0; i < 5; i++)
        ez2_score_apply(&s, EZ2_J_MISS, &ini);
    ez2_score_apply(&s, EZ2_J_GOOD, &ini);
    check(s.break_run == 5, "CV2's GOOD leaves the run alone (@0x42e6a7)");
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
    check(ini.kool_ticks == 6 && ini.cool_ticks == 21 && ini.good_ticks == 40 &&
          ini.miss_ticks == 56,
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
    check(ini.kool_ticks == 6 && ini.cool_ticks == 24 && ini.good_ticks == 36 &&
          ini.miss_ticks == 72,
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
        check(p.level == 3 && p.kool_ticks == 6 && p.miss_ticks == 72,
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
    ez2_song_ini_apply_mode_bonus(&ini, 9);
    check(fabs(ini.gauge_kool - 0.25) < 1e-6,
          "14RadioMix gets the same bonus, and KOOL tracks COOL through it");

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_mode_bonus(&ini, 10);
    check(ini.gauge_good == 0.0f && fabs(ini.gauge_cool - 0.2) < 1e-6,
          "EZ2CATCH zeroes the GOOD delta outright (@0x46c2b0) and nothing "
          "else");

    ez2_song_ini_defaults(&ini);
    ez2_song_ini_apply_hard_gauge(&ini);
    check(fabs(ini.gauge_miss + 3.6) < 1e-5 && fabs(ini.gauge_fail + 9.6) < 1e-5,
          "hard gauge doubles the MISS and FAIL drains only");

    /* MeasureScale (@0x420640, finding 16): the field survives only in modes
     * 6..9 and 12, the published value is the file's only in 6..9. */
    {
        float pub;

        ez2_song_ini_defaults(&ini);
        ini.measure_scale = 2.5f;
        pub = ez2_song_ini_apply_measure_scale(&ini, 0);
        check(fabs(ini.measure_scale - 1.6f) < 1e-6 && fabs(pub - 1.6f) < 1e-6,
              "outside the course modes the file's MeasureScale never survives");

        ez2_song_ini_defaults(&ini);
        ini.measure_scale = 2.5f;
        pub = ez2_song_ini_apply_measure_scale(&ini, 7);
        check(fabs(ini.measure_scale - 2.5f) < 1e-6 && fabs(pub - 2.5f) < 1e-6,
              "a course mode keeps and publishes the file's scale");

        ez2_song_ini_defaults(&ini);
        ini.measure_scale = 2.5f;
        pub = ez2_song_ini_apply_measure_scale(&ini, 12);
        check(fabs(ini.measure_scale - 2.5f) < 1e-6 && fabs(pub - 1.6f) < 1e-6,
              "mode 12 keeps its field value but still publishes 1.6 - the "
              "two ladders test different sets on purpose");
    }
}

/* ---- long notes --------------------------------------------------------- */

static void test_long_notes(void)
{
    /* Catch's ladder @0x473660 - kept for counting, not the keys one. */
    check(ez2_catch_hold_divisor(0) == 4, "catch: kind 0 takes the default divisor");
    check(ez2_catch_hold_divisor(1) == 2 && ez2_catch_hold_divisor(2) == 6 &&
          ez2_catch_hold_divisor(3) == 8 && ez2_catch_hold_divisor(4) == 16 &&
          ez2_catch_hold_divisor(5) == 24, "catch: kinds 1..5 select their own");
    check(ez2_catch_hold_ticks(96, 192, 0) == 8, "catch: a half-measure hold ticks 8");

    /* THE KEYS LADDER, @0x42fbf0, in chart ticks at 192 to the measure: the
     * beat is 48, and the default step a quarter of it. */
    check(ez2_hold_step(0, 192, 48) == 12, "kind 0: a quarter of the beat");
    check(ez2_hold_step(1, 192, 48) == 24, "kind 1: half the beat");
    check(ez2_hold_step(2, 192, 48) == 6,  "kind 2: an eighth - NOT catch's sixth");
    check(ez2_hold_step(3, 192, 48) == 3,  "kind 3: a sixteenth - NOT catch's eighth");
    check(ez2_hold_step(4, 192, 48) == 48 && ez2_hold_step(5, 192, 200) == 200,
          "kinds 4 and 5: the note's own length");
    check(ez2_hold_step(6, 192, 48) == 12 && ez2_hold_step(20, 192, 48) == 12,
          "kinds 6 and 13+: the quarter again");
    check(ez2_hold_step(7, 192, 48) == 0 && ez2_hold_step(12, 192, 48) == 0,
          "kinds 7..12: nothing at all");

    /* THE COUNT IS ONE FEWER THAN THE QUOTIENT, and the trace is the proof:
     * theboy (5KeyMix nm) holds of raw length 48/96/144/192, four/nine/nine/
     * nine of them, paid 4*3 + 9*7 + 9*11 + 9*15 = 309 instalments live. */
    check(ez2_hold_instalments(0, 192, 48, 0) == 3 &&
          ez2_hold_instalments(0, 192, 96, 0) == 7 &&
          ez2_hold_instalments(0, 192, 144, 0) == 11 &&
          ez2_hold_instalments(0, 192, 192, 0) == 15,
          "raw / 12 - 1: the counts the traced stage paid");
    check(4 * ez2_hold_instalments(0, 192, 48, 0) +
          9 * ez2_hold_instalments(0, 192, 96, 0) +
          9 * ez2_hold_instalments(0, 192, 144, 0) +
          9 * ez2_hold_instalments(0, 192, 192, 0) == 309,
          "309 - the number of hold-pump sink calls in oracle-30912708");
    check(ez2_hold_instalments(0, 192, 12, 0) == 1 &&
          ez2_hold_instalments(0, 192, 8, 0) == 1,
          "clamped up to one - even a hold shorter than a step pays once");
    check(ez2_hold_instalments(0, 192, 48, EZ2_HOLD_MIXSTYLE7) == 4,
          "mix style 7 takes the plain quotient");
    check(ez2_hold_instalments(6, 192, 48, 0) == 4,
          "and so does kind 6");
    check(ez2_hold_instalments(4, 192, 100, 0) == 1 &&
          ez2_hold_instalments(5, 192, 100, 0) == 1,
          "kinds 4 and 5: exactly one instalment");
    check(ez2_hold_instalments(9, 192, 100, 0) == 0, "kinds 7..12: none");

    /* THE GAME'S OWN COUNTER @0x42f2d0 - the total the maximum divides by. */
    check(ez2_note_counted(0, 192, 0, 0) == 1 && ez2_note_counted(0, 192, 6, 0) == 1,
          "a tap counts one, whether its length field says 0 or 6");
    check(ez2_note_counted(0, 192, 192, 0) == 16,
          "a four-beat hold counts its head and fifteen instalments");
    check(ez2_note_counted(3, 192, 48, 0) == 16,
          "kind 3: a sixteenth-of-a-beat step - fifteen for one beat");
    check(ez2_note_counted(4, 192, 96, 0) == 1 + 63,
          "kind 4 counts beat/32 steps here even though the machine pays ONE");
    check(ez2_note_counted(6, 192, 192, 0) == 2,
          "kind 6 counts exactly one instalment - the one the pump pays");
    check(ez2_note_counted(9, 192, 192, 0) == 0 && ez2_note_counted(12, 192, 6, 0) == 0,
          "kinds 9..12 count nothing, not even the head");
    check(ez2_note_counted(7, 192, 192, 0) == 1,
          "kinds 7 and 8 count the head and no instalments");
    check(ez2_note_counted(0, 192, 192, EZ2_HOLD_MIXSTYLE7) == 1 &&
          ez2_note_counted(6, 192, 192, EZ2_HOLD_MIXSTYLE7) == 2,
          "under mix style 7 only a kind-6 hold adds its one");
    check(4 * ez2_note_counted(0, 192, 48, 0) + 9 * ez2_note_counted(0, 192, 96, 0) +
          9 * ez2_note_counted(0, 192, 144, 0) + 9 * ez2_note_counted(0, 192, 192, 0) +
          (242 - 31) == 551,
          "theboy: 242 heads + 309 instalments = the 551 the game reported");
}

/* THE TWO MODELS ARE NOT VARIANTS OF ONE FORMULA, and until EZ2CATCH became
 * playable nothing chose between them - so catch charts were scored as keys.
 * These two invariants are what say the choice is wired up. */
static void test_models(void)
{
    ez2_song_ini ini;
    ez2_score k, c;
    int i;
    const long notes = 400;

    ez2_song_ini_defaults(&ini);

    ez2_score_init(&k, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_init(&c, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_set_model(&c, EZ2_SCORE_CATCH);

    check(ez2_score_model_of(&k) == EZ2_SCORE_KEYS,
          "a score defaults to the keys model - twelve of thirteen modes");
    check(ez2_score_model_of(&c) == EZ2_SCORE_CATCH, "and catch can be asked for");

    for (i = 0; i < notes; i++) {
        ez2_score_apply(&k, EZ2_J_KOOL, &ini);
        ez2_score_apply(&c, EZ2_J_KOOL, &ini);
    }

    check(k.score == ez2_score_max_for(EZ2_SCORE_KEYS, notes),
          "a full combo scores exactly the keys maximum");
    check(c.score == ez2_score_max_for(EZ2_SCORE_CATCH, notes),
          "and exactly the catch maximum under the catch model - which is the "
          "invariant that says the per-note value uses the combo AFTER it is "
          "incremented");
    check(k.score != c.score,
          "and the two really are different numbers, not one scaled");
    check(ez2_score_rate(&k, notes) == 100.0 &&
          ez2_score_rate(&c, notes) == 100.0,
          "each reads 100%% against its OWN maximum");
}

/* THE HOLD STATE MACHINE - the pump @0x42f880 while held, the tick @0x42f4e0
 * while released - one lane at a time, in chart ticks. */
static void test_hold_payout(void)
{
    ez2_song_ini ini;
    ez2_score a, b, c;
    float before;

    ez2_song_ini_defaults(&ini);

    /* A four-beat hold at tick 768: raw 192, step 12, fifteen instalments,
     * the first due after tick 780. */
    ez2_score_init(&a, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_hold_press(&a, 0, EZ2_J_COOL, 192, 768, 0, 192, &ini);
    check(a.combo == 1 && a.counts[EZ2_J_COOL] == 1 &&
          ez2_score_hold_pending(&a) == 15,
          "the head commits as judged, and fifteen instalments are owed");

    ez2_score_hold_advance(&a, 780, &ini);
    check(a.combo == 1, "nothing is due until the song is PAST start + step");
    ez2_score_hold_advance(&a, 781, &ini);
    check(a.combo == 2 && a.counts[EZ2_J_KOOL] == 1,
          "the first instalment pays at tick 781 - as KOOL: a COOL head is "
          "promoted before the hold starts");
    ez2_score_hold_advance(&a, 800, &ini);
    check(a.combo == 3, "one payment per frame at most - the due time walks a step");
    ez2_score_hold_advance(&a, 810, &ini);
    ez2_score_hold_advance(&a, 810, &ini);
    check(a.combo == 4, "and a frame that lands before the next due pays nothing");
    while (ez2_score_hold_pending(&a) > 0)
        ez2_score_hold_advance(&a, 2000, &ini);
    check(a.combo == 16 && a.notes == 16 && a.counts[EZ2_J_KOOL] == 15,
          "held to the end: head + 15, all KOOL");
    ez2_score_hold_advance(&a, 5000, &ini);
    check(a.combo == 16, "with nothing further afterwards - a finished hold stays finished");

    /* The same hold, let go after three instalments: the rest tick out as
     * FAILs, one per step, and the first breaks the combo. */
    ez2_score_init(&b, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_hold_press(&b, 0, EZ2_J_KOOL, 192, 768, 0, 192, &ini);
    ez2_score_hold_advance(&b, 781, &ini);
    ez2_score_hold_advance(&b, 793, &ini);
    ez2_score_hold_advance(&b, 805, &ini);
    check(b.combo == 4, "three instalments in");
    ez2_score_hold_set_held(&b, 0, 0);
    ez2_score_hold_advance(&b, 806, &ini);
    check(b.combo == 4 && b.counts[EZ2_J_FAIL] == 0,
          "letting go pays nothing until the next instalment falls due");
    before = b.gauge;
    ez2_score_hold_advance(&b, 817, &ini);
    check(b.combo == 0 && b.counts[EZ2_J_FAIL] == 1 && b.gauge < before,
          "then the instalment pays FAIL: combo broken, the .ini's Miss rate drained");
    check(b.max_combo == 4, "the max combo stops where the hold was let go");

    /* Re-holding restores the lane to GOOD - on the first pump call, with
     * no payment - and the instalments after that pay GOOD. */
    ez2_score_hold_set_held(&b, 0, 1);
    ez2_score_hold_advance(&b, 818, &ini);
    check(b.counts[EZ2_J_GOOD] == 0 && b.combo == 0,
          "the restoring call pays nothing");
    ez2_score_hold_advance(&b, 829, &ini);
    check(b.counts[EZ2_J_GOOD] == 1 && b.combo == 1,
          "and the next due instalment pays GOOD - not KOOL, not FAIL");
    while (ez2_score_hold_pending(&b) > 0)
        ez2_score_hold_advance(&b, 2000, &ini);
    check(b.notes == 16, "fifteen instalments were paid one way or another");

    /* Kind 6 pays only its last instalment, and only if the lane is KOOL. */
    ez2_score_init(&c, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_hold_press(&c, 2, EZ2_J_KOOL, 48, 0, 6, 192, &ini);
    check(ez2_score_hold_pending(&c) == 4, "kind 6: raw / step, no -1");
    ez2_score_hold_advance(&c, 13, &ini);
    ez2_score_hold_advance(&c, 25, &ini);
    ez2_score_hold_advance(&c, 37, &ini);
    check(c.combo == 1, "the first three instalments pay nothing");
    ez2_score_hold_advance(&c, 49, &ini);
    check(c.combo == 2 && c.counts[EZ2_J_KOOL] == 2 && ez2_score_hold_pending(&c) == 0,
          "the last one pays KOOL and the hold ends");

    /* A hold nobody pressed: MISS at the head, MISS per instalment while the
     * key stays up - and holding it late recovers GOOD from the next one. */
    ez2_score_init(&c, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_hold_press(&c, 4, EZ2_J_MISS, 48, 0, 0, 192, &ini);
    ez2_score_hold_set_held(&c, 4, 0);
    check(c.counts[EZ2_J_MISS] == 1 && ez2_score_hold_pending(&c) == 3,
          "an unhit hold commits MISS and starts its hold at MISS");
    ez2_score_hold_advance(&c, 13, &ini);
    check(c.counts[EZ2_J_MISS] == 2, "the first instalment ticks out as MISS");
    ez2_score_hold_set_held(&c, 4, 1);
    ez2_score_hold_advance(&c, 14, &ini);
    ez2_score_hold_advance(&c, 25, &ini);
    check(c.counts[EZ2_J_MISS] == 2 && c.counts[EZ2_J_GOOD] == 1,
          "holding it late restores GOOD and the next instalment pays GOOD");

    /* Kind 6 starts a hold only for a KOOL (or COOL) head. */
    ez2_score_init(&c, EZ2_GAUGE_MAX, EZ2_GAUGE_MAX);
    ez2_score_hold_press(&c, 5, EZ2_J_GOOD, 48, 0, 6, 192, &ini);
    check(c.counts[EZ2_J_GOOD] == 1 && ez2_score_hold_pending(&c) == 0,
          "kind 6 with a GOOD head: paid, no hold");
    ez2_score_hold_press(&c, 6, EZ2_J_COOL, 48, 0, 6, 192, &ini);
    check(ez2_score_hold_pending(&c) == 4 && c.holds[6].grade == 5,
          "kind 6 with a COOL head: a hold at KOOL");

    /* Kinds 7..12 commit NOTHING (J3): @0x42fd90 returns at 0x42fe26,
     * before its first write - no head, no hold. This test used to assert
     * that the head committed. */
    ez2_score_hold_press(&c, 3, EZ2_J_KOOL, 48, 0, 9, 192, &ini);
    check(ez2_score_hold_pending(&c) == 4 && c.combo == 2 &&
          c.counts[EZ2_J_KOOL] == 0,
          "kind 9: the head does not commit and no hold starts");
    check(!ez2_note_commits(7, 0) && !ez2_note_commits(12, 0) &&
          ez2_note_commits(6, 0) && ez2_note_commits(13, 0),
          "the band is 7..12 (`cmp al,7; jb; cmp al,0xc; jbe`)");
    check(ez2_note_commits(9, EZ2_HOLD_MIXSTYLE7),
          "and StreetMix1st's half has no such test (0x42fe16)");
    ez2_score_hold_press(&c, 9999, EZ2_J_KOOL, 48, 0, 0, 192, &ini);
    check(ez2_score_hold_pending(&c) == 4, "and a lane off the end changes nothing");
}

/* J1 - the wrong-key rule, m4265b0 @0x4265b0 through EzChart::search
 * @0x412020 with filter 1 (NoteConvert @0x410ef0 gives every note, tap or
 * hold, record kind 1). */
typedef struct { int track; double start, win; } stray_rec;

static int stray_get(const void *ctx, int i, int *track, double *start,
                     double *win)
{
    const stray_rec *r = (const stray_rec *)ctx;

    if (r[i].track < 0)
        return 0;
    *track = r[i].track;
    *start = r[i].start;
    *win   = r[i].win;
    return 1;
}

static void test_wrong_key(void)
{
    /* track 11's note at 1000 ms is a LONG NOTE's head - the list carries
     * no length because the rule never reads one. */
    static const stray_rec notes[] = {
        { 11, 1000.0, 50.0 }, { 10, 2000.0, 50.0 }, { -1, 0, 0 }
    };
    static const int group[] = { 10, 11, 12, 13, 14 };

    check(ez2_judge_stray(stray_get, notes, 10, group, 5, 1010.0, 50.0),
          "a stray press beside a long note's head is a FAIL: filter 1 is "
          "the note kind, holds included (the port skipped them)");
    check(!ez2_judge_stray(stray_get, notes, 11, group, 5, 1010.0, 50.0),
          "the pressed track's own note is skipped (`id == i`)");
    check(!ez2_judge_stray(stray_get, notes, 10, group, 5, 1050.0, 50.0) &&
          !ez2_judge_stray(stray_get, notes, 10, group, 5, 950.0, 50.0),
          "the window is open at both ends: `start > now - early`, "
          "`start < now + late`");
    check(ez2_judge_stray(stray_get, notes, 10, group, 5, 951.0, 50.0),
          "and one tick inside it counts");
    {
        static const int other[] = { 12, 13 };
        check(!ez2_judge_stray(stray_get, notes, 12, other, 2, 1010.0, 50.0),
              "a track outside the JudgmentLink group never counts");
    }
}

/* J2 - ALL COMBO is the stage record's maxCombo against its note total
 * (resultctor.cpp:1182-1226), GOOD + COOL + KOOL in the radio four. */
static void test_all_combo(void)
{
    ez2_score s;

    memset(&s, 0, sizeof s);
    s.counts[EZ2_J_KOOL] = 90;
    s.counts[EZ2_J_COOL] = 10;
    s.max_combo = 100;
    check(ez2_score_all_combo(&s, 100, 0),
          "maxCombo == notes is ALL COMBO (rec->f20 == rec->notes)");
    s.max_combo = 60;
    check(!ez2_score_all_combo(&s, 100, 0),
          "and NO MISS AND NO FAIL IS NOT ENOUGH: a combo that fell short of "
          "the total (the port's old test said yes here)");
    check(ez2_score_all_combo(&s, 100, 1),
          "the radio four count grades instead - GOOD + COOL + KOOL == notes "
          "(rec->f10 + f14 + f18)");
    s.counts[EZ2_J_FAIL] = 1;
    s.counts[EZ2_J_KOOL] = 89;
    check(!ez2_score_all_combo(&s, 100, 1),
          "and a FAIL there leaves the sum one short");
    memset(&s, 0, sizeof s);
    check(ez2_score_all_combo(&s, 0, 0),
          "a stage of no notes compares 0 with 0 - the ctor has no notes > 0 "
          "guard");
}

int main(void)
{
    test_hold_payout();
    test_models();
    test_note_value();
    test_judge();
    test_game_grade_numbering();
    test_tick_unit();
    test_judge_widening();
    test_perfect_play();
    test_score_depends_on_tier();
    test_combo_break();
    test_hold_ticks();
    test_gauge();
    test_cv2_model();
    test_keys_alt_model();
    test_game_over_rule();
    test_gauge_over_run();
    test_rank_ladders();
    test_song_ini();
    test_song_ini_defaults();
    test_ini_modifiers();
    test_long_notes();
    test_wrong_key();
    test_all_combo();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
