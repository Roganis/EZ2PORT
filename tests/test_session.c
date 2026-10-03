/* The mode runner's flow.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every assertion here traces to a branch in EZ2AC::runClubMix @0x417670 (see
 * ../../wip/runclubmix.cpp), not to what a rhythm game "should" do.
 */
#include "../ez2/session.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* Drive a session with a fixed policy and record the steps it asked for. */
typedef struct script {
    int  quit_at_round;     /* -1 for never */
    int  game_code;
    int  fail_from_round;   /* -1 for never */
    int  result_game_over;
} script;

static int run(const ez2_session_rules *rules, const script *sc,
               ez2_session_step *log, int max, ez2_session_end *end)
{
    ez2_session s;
    int n = 0, guard = 0;

    ez2_session_begin(&s, rules);
    for (;;) {
        ez2_session_step st = ez2_session_next(&s);
        ez2_session_outcome o;

        if (st == EZ2_STEP_DONE)
            break;
        if (++guard > 200)          /* a runner that cannot terminate */
            break;
        if (n < max)
            log[n] = st;
        n++;

        memset(&o, 0, sizeof o);
        switch (st) {
        case EZ2_STEP_SONG_SELECT:
            o.quit = (sc->quit_at_round >= 0 &&
                      ez2_session_stage(&s) - 1 == sc->quit_at_round);
            break;
        case EZ2_STEP_MAIN_GAME:
            o.game_code = sc->game_code;
            o.failed = (sc->fail_from_round >= 0 &&
                        ez2_session_stage(&s) - 1 >= sc->fail_from_round);
            break;
        case EZ2_STEP_RESULT:
            o.result_game_over = sc->result_game_over;
            break;
        default:
            break;
        }
        ez2_session_report(&s, &o);
    }
    *end = ez2_session_result(&s);
    return n;
}

static int count(const ez2_session_step *log, int n, ez2_session_step want)
{
    int i, c = 0;
    for (i = 0; i < n; i++)
        c += (log[i] == want);
    return c;
}

static void test_three_clean_stages(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    ez2_session_rules_default(&r);
    r.listed_entries = 5;              /* suppresses the ranking screen */
    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_STAGE_END;

    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_STAGES_DONE,
          "three clean stages end the session by running out of rounds, not by "
          "any kind of failure");
    check(count(log, n, EZ2_STEP_SONG_SELECT) == 3 &&
          count(log, n, EZ2_STEP_MAIN_GAME) == 3,
          "and it is exactly three of song select and three of the main game - "
          "`round >= 3` @0x417824");
    check(count(log, n, EZ2_STEP_RESULT) == 3,
          "each cleared stage shows its result screen");
    check(count(log, n, EZ2_STEP_GAME_OVER) == 0, "and no game over");
}

static void test_quit_from_song_select(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    ez2_session_rules_default(&r);
    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = 0;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_STAGE_END;

    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_QUIT,
          "backing out of song select ends the session immediately - the "
          "`return 0` @0x41770a");
    check(n == 1 && log[0] == EZ2_STEP_SONG_SELECT,
          "and nothing else runs, not even the game");
}

/* The threshold rule: a failed stage is only game over from a certain round. */
static void test_game_over_threshold(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = 0;            /* fail every stage */
    sc.game_code = EZ2_GAME_STAGE_END;

    ez2_session_rules_default(&r);
    r.game_over_round = 2;
    r.listed_entries = 5;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_GAME_OVER, "failing every stage does end in game over");
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 2,
          "failing stage one is survivable (round 0 < threshold 2), but that "
          "death latches g_1b2efb4 (gamepanels.cpp:2729) and the threshold "
          "drops to 1, so failing stage two ends it: two stages, not three");

    r.game_over_round = 1;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_GAME_OVER && count(log, n, EZ2_STEP_MAIN_GAME) == 2,
          "with the threshold at 1 the same player is thrown out a whole stage "
          "earlier - the `g_1b2efb4` branch @0x417702 is a real difference, "
          "not a detail");
}

/* A failed stage skips its result screen, which is the case the original then
 * reads an uninitialized local in. */
static void test_failed_stage_skips_result(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    ez2_session_rules_default(&r);
    r.game_over_round = 2;             /* so stage 1's failure is survivable */
    r.listed_entries = 5;
    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = 0;
    sc.game_code = EZ2_GAME_STAGE_END;

    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RESULT) == 0,
          "a FAILED stage shows no result screen - `if (c == 0)` @0x4177a5");
    check(end == EZ2_END_GAME_OVER,
          "and the session still reaches game over rather than stalling in the "
          "branch the original leaves indeterminate");
}

static void test_result_can_end_it(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    ez2_session_rules_default(&r);
    r.listed_entries = 5;
    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_STAGE_END;
    sc.result_game_over = 1;

    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_GAME_OVER,
          "the RESULT screen can call game over on its own, without the stage "
          "having been failed");
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 1,
          "and it happens after the first stage");
}

/* THE ONE THAT IS EASY TO GET WRONG: a retry must not consume a stage. */
static void test_retry_does_not_consume_a_stage(void)
{
    ez2_session s;
    ez2_session_rules r;
    int games = 0, guard = 0, retries = 0;

    ez2_session_rules_default(&r);
    r.listed_entries = 5;
    ez2_session_begin(&s, &r);

    for (;;) {
        ez2_session_step st = ez2_session_next(&s);
        ez2_session_outcome o;

        if (st == EZ2_STEP_DONE || ++guard > 200)
            break;
        memset(&o, 0, sizeof o);
        if (st == EZ2_STEP_MAIN_GAME) {
            games++;
            /* Retry the first two games, then play normally. */
            if (retries < 2) { o.game_code = EZ2_GAME_RETRY; retries++; }
            else             { o.game_code = EZ2_GAME_STAGE_END; }
        }
        ez2_session_report(&s, &o);
    }

    check(ez2_session_result(&s) == EZ2_END_STAGES_DONE,
          "a session with retries still ends by running out of rounds");
    check(games == 5,
          "and two retries buy two extra games on top of the three stages - "
          "the `code == 5` arm's `round--` in runClubMix means a retry is "
          "replayed, not spent");
}

static void test_ranking_and_intro_gates(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_STAGE_END;

    ez2_session_rules_default(&r);
    r.listed_entries = 0;                     /* < 2, so ranking is allowed */
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RANKING) == 3,
          "with fewer than two entries listed the ranking screen appears after "
          "every stage");

    r.listed_entries = 2;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RANKING) == 0,
          "two or more listed entries suppress it - `countListA() < 2` "
          "@0x417802");

    r.listed_entries = 0;
    r.suppress_ranking = 1;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RANKING) == 0,
          "and so does the suppress flag, independently");

    /* A FIRST-STAGE DEATH: g_1b2ea34 (sink.cpp:253) skips that round's
       ranking and runs the mode intro instead; the panel's g_1b2efb4 latch
       (gamepanels.cpp:2729) makes the NEXT failure game over. */
    ez2_session_rules_default(&r);
    r.listed_entries = 0;
    sc.fail_from_round = 0;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RESULT) == 0 &&
          count(log, n, EZ2_STEP_RANKING) == 0 &&
          count(log, n, EZ2_STEP_MODE_INTRO) == 1 &&
          end == EZ2_END_GAME_OVER &&
          count(log, n, EZ2_STEP_MAIN_GAME) == 2,
          "dying on stage 1 shows no result and no ranking but the mode "
          "intro, and dying on stage 2 is then game over - the two flags a "
          "first-stage death raises");
    sc.fail_from_round = -1;

    /* CV2Mix's runner: a failed round is skipped without a result and
       without game over, no ranking anywhere, and the session still runs
       its three rounds. */
    ez2_session_rules_default(&r);
    r.listed_entries = 0;
    r.cv2 = 1;
    sc.fail_from_round = 1;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 3 &&
          count(log, n, EZ2_STEP_RESULT) == 1 &&
          count(log, n, EZ2_STEP_RANKING) == 0 &&
          count(log, n, EZ2_STEP_MODE_INTRO) == 0 &&
          end == EZ2_END_STAGES_DONE,
          "CV2: three rounds whatever fails, a result only for a cleared "
          "round, no ranking, no intro - runCv2Mix @0x417a30");
    sc.fail_from_round = -1;

    ez2_session_rules_default(&r);
    r.listed_entries = 0;
    r.rank_at_end_only = 1;
    r.rounds = 4;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_RANKING) == 1 &&
          log[n - 1] == EZ2_STEP_RANKING,
          "a radio course ranks ONCE, after its last stage - "
          "`stage + 1 == stages` @0x416d60 (moderunner.cpp:1124)");
}

/* Quitting mid-play is a PORT ADDITION - a cabinet has no window to close. */
static void test_quit_mid_game(void)
{
    ez2_session s;
    ez2_session_outcome o;

    ez2_session_begin(&s, 0);
    check(ez2_session_next(&s) == EZ2_STEP_SONG_SELECT, "song select first");
    memset(&o, 0, sizeof o);
    ez2_session_report(&s, &o);

    check(ez2_session_next(&s) == EZ2_STEP_MAIN_GAME, "then the game");
    memset(&o, 0, sizeof o);
    o.quit = 1;
    ez2_session_report(&s, &o);

    check(ez2_session_next(&s) == EZ2_STEP_DONE &&
          ez2_session_result(&s) == EZ2_END_QUIT,
          "leaving mid-play ends the session as a QUIT - not a game over, and "
          "not a cleared stage");
}

/* The result screen's two exits must not be confused. */
static void test_result_quit_is_not_game_over(void)
{
    ez2_session s;
    ez2_session_outcome o;

    ez2_session_begin(&s, 0);
    memset(&o, 0, sizeof o);
    ez2_session_report(&s, &o);                 /* song select: stay */
    memset(&o, 0, sizeof o);
    o.game_code = EZ2_GAME_STAGE_END;
    ez2_session_report(&s, &o);                 /* game: cleared */

    check(ez2_session_next(&s) == EZ2_STEP_RESULT, "the result screen runs");
    memset(&o, 0, sizeof o);
    o.quit = 1;                                 /* the window closed */
    ez2_session_report(&s, &o);

    check(ez2_session_result(&s) == EZ2_END_QUIT,
          "closing the window ON THE RESULT SCREEN is a quit, not a game over "
          "- the two exits share a step and must not share an outcome");
}

/* THE ROUND COUNT IS THE MODE'S, not a constant. */
static void test_rounds_come_from_the_rules(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_STAGE_END;

    ez2_session_rules_default(&r);
    r.listed_entries = 5;
    r.rounds = 4;                       /* what every Radio mode's .gds says */
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 4 && end == EZ2_END_STAGES_DONE,
          "a four-stage mode plays FOUR stages - the Radio courses would "
          "otherwise stop one short of their own stage.ini");

    ez2_session_rules_default(&r);
    r.listed_entries = 5;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 3,
          "and the default is still three, which is what runClubMix hardcodes");

    /* A rules struct built with memset would ask for zero stages. */
    memset(&r, 0, sizeof r);
    r.listed_entries = 5;
    n = run(&r, &sc, log, 64, &end);
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 3,
          "a zero round count falls back to three rather than ending the "
          "session before it starts");
}

/* runRadioMix @0x416d60 has no round test: `if (code == 2 && g_1b2ea28 == 1)
 * { runGameOver(); return 1; }` (moderunner.cpp:1117), and m4204b0 @0x4204b0
 * latches g_1b2ea28 on a stage-1 death in the radio modes as in any other
 * (m420570's `g_elemCount == 0` radio arm only keeps the song running). The
 * port's first-stage latch once RAISED radio's threshold from 0 to 1 and the
 * course played on through its remaining stages. */
static void test_radio_fails_at_any_stage(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = 0;
    sc.game_code = EZ2_GAME_STAGE_END;

    ez2_session_rules_default(&r);
    r.rank_at_end_only = 1;
    r.game_over_round = 0;
    r.rounds = 4;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_GAME_OVER && count(log, n, EZ2_STEP_MAIN_GAME) == 1,
          "a radio course that dies on stage ONE is game over there - one main "
          "game, not four");
    check(count(log, n, EZ2_STEP_MODE_INTRO) == 0 &&
          count(log, n, EZ2_STEP_RESULT) == 0,
          "with no mode intro and no result in between");

    sc.fail_from_round = 2;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_GAME_OVER && count(log, n, EZ2_STEP_MAIN_GAME) == 3,
          "and a death on stage three ends it on stage three");
}

/* EZ2CATCH keeps the original's threshold (runEz2Catch @0x4160e0): a stage
 * 2 death after a clean stage 1 is survived - no result, no ranking (the
 * commit raised g_1b2ea34), the mode intro, and stage 3. */
static void test_catch_survives_a_stage_two_death(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n, i, ranked_after_two = 0, games = 0;

    ez2_session_rules_default(&r);
    r.game_over_round = 2;
    r.listed_entries = 1;
    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = 1;            /* stages 2 and 3 die */
    sc.game_code = EZ2_GAME_STAGE_END;

    n = run(&r, &sc, log, 64, &end);
    for (i = 0; i < n && i < 64; i++) {
        if (log[i] == EZ2_STEP_MAIN_GAME)
            games++;
        if (games == 2 && log[i] == EZ2_STEP_RANKING)
            ranked_after_two = 1;
    }
    check(count(log, n, EZ2_STEP_MAIN_GAME) == 3 && end == EZ2_END_GAME_OVER,
          "Catch: a stage 2 death goes on to stage 3, whose death is the "
          "game over (`g_elemCount >= 2 && c == 1`)");
    check(!ranked_after_two && count(log, n, EZ2_STEP_MODE_INTRO) == 1,
          "and the survived death skips its ranking and runs the mode intro "
          "(g_1b2ea34, catchpanelgds.cpp:659)");
}

static void test_guards(void)
{
    ez2_session s;

    check(ez2_session_next(0) == EZ2_STEP_DONE,
          "a null session is done rather than a crash");
    ez2_session_report(0, 0);              /* must not crash */

    ez2_session_begin(&s, 0);
    check(ez2_session_next(&s) == EZ2_STEP_SONG_SELECT,
          "default rules start at song select");
    check(ez2_session_stage(&s) == 1, "and at stage 1, 1-based for a UI");
    ez2_session_report(&s, 0);
    check(ez2_session_next(&s) == EZ2_STEP_MAIN_GAME,
          "a null outcome is read as all-zero, so the session advances rather "
          "than stalling");
}

/* S2 - runMainGame's code 6 releases every seat (engineTick418e60
 * @0x418e60); the radio runners then end the course (moderunner.cpp:1144).
 * What produces code 6 is not known - TEST mid-stage does not (measured). */
static void test_test_menu_releases(void)
{
    ez2_session_rules r;
    script sc;
    ez2_session_step log[64];
    ez2_session_end end;
    int n;

    memset(&sc, 0, sizeof sc);
    sc.quit_at_round = -1;
    sc.fail_from_round = -1;
    sc.game_code = EZ2_GAME_TEST;

    ez2_session_rules_default(&r);
    r.rank_at_end_only = 1;
    r.game_over_round = 0;
    r.rounds = 4;
    r.test_releases = 1;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_TEST && count(log, n, EZ2_STEP_MAIN_GAME) == 1,
          "code 6 on a radio course's first stage ends the course there - "
          "the port played on through all four");
    check(count(log, n, EZ2_STEP_RANKING) == 0 &&
          count(log, n, EZ2_STEP_RESULT) == 0,
          "with no result and no ranking");

    sc.fail_from_round = 0;
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_TEST,
          "and not a game over, even on a dead gauge - nobody is seated to "
          "have lost");

    r.test_releases = 0;
    sc.fail_from_round = -1;
    ez2_session_rules_default(&r);
    n = run(&r, &sc, log, 64, &end);
    check(end == EZ2_END_STAGES_DONE && count(log, n, EZ2_STEP_MAIN_GAME) == 3,
          "the catch engine's modes (no release rule) still bump the round");
}

int main(void)
{
    test_three_clean_stages();
    test_quit_from_song_select();
    test_game_over_threshold();
    test_failed_stage_skips_result();
    test_result_can_end_it();
    test_retry_does_not_consume_a_stage();
    test_ranking_and_intro_gates();
    test_quit_mid_game();
    test_result_quit_is_not_game_over();
    test_rounds_come_from_the_rules();
    test_radio_fails_at_any_stage();
    test_catch_survives_a_stage_two_death();
    test_guards();
    test_test_menu_releases();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
