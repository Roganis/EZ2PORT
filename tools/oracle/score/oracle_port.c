/* The PORT side of the differential: the same sweep, through ez2/score.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Prints exactly the lines oracle_vc.cpp prints, so `diff` is the comparison.
 * With `--maxes N...` it instead prints the port's idea of ez2_score_max for
 * each count, which run.sh feeds to the oracle side as its score grid.
 */
#include "../../../ez2/mixparam.h"
#include "../../../ez2/rng.h"
#include "../../../ez2/score.h"
#include "../../../ez2/songini.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void emit(int flag, int count, int score, int kool, int cool)
{
    ez2_score s;
    int grade;

    memset(&s, 0, sizeof s);
    s.score = score;
    s.counts[EZ2_J_KOOL] = kool;
    s.counts[EZ2_J_COOL] = cool;

    if (flag)
        grade = ez2_score_rank_hits(&s, count);
    else
        /* The rank arm compares against CATCH's rank() @0x472b40, so it must
         * divide by CATCH's maximum. The two models share their ladders - the
         * keys modes' rank @0x42e190 uses identical thresholds - so only the
         * maximum is mode-specific, and ez2_score_rate() now uses the keys
         * modes' flat one. */
        grade = ez2_score_rank((double)s.score /
                               (double)ez2_catch_score_max(count) * 100.0);

    printf("%d %d %d %d %d -> %d\n", flag, count, score, kool, cool, grade);
}


/* The JUDGE arm - see the caveat on the oracle side. The port judges |dt|
 * against four nested windows; the original walks a six-entry table per side
 * from the tightest down. The shipped defaults put grade 5 at 2 ticks, 4 at 4,
 * 3 at 12 and 2 at 24, with the last two entries -1 and therefore unreachable
 * - which is exactly the port's four-window model, and this sweep is what
 * turns that from an argument into a measurement.
 *
 * The FAST/SLOW columns: the original tallies one only on a COOL, taking the
 * side from the flag the sign test latched. `ez2_judge` has no such counters,
 * so they are derived here from the grade and the sign - which is the claim
 * being checked, not a restatement of it. */
static void judge_sweep(void)
{
    ez2_song_ini ini;
    int dt;

    memset(&ini, 0, sizeof ini);
    ini.kool_ticks = 2;
    ini.cool_ticks = 4;
    ini.good_ticks = 12;
    ini.miss_ticks = 24;

    for (dt = -40; dt <= 40; dt++) {
        ez2_judgement j = ez2_judge((double)dt, &ini);
        int g = (j == EZ2_J_NONE) ? 0 : EZ2_GAME_GRADE(j);
        int fast = (g == 4 && dt < 0);
        int slow = (g == 4 && dt >= 0);

        printf("judge %d -> %d %d %d\n", dt, g, fast, slow);
    }
}


/* The SINK arm - see the caveat on the oracle side, which applies here too.
 *
 * The port's counterpart of `PlayerSlot::commit` is `ez2_score_apply`, and the
 * two speak DIFFERENT GRADE NUMBERINGS: the game counts worst-first (1 MISS ..
 * 5 KOOL) and ez2_judgement counts best-first. The script below is written in
 * the GAME's numbering, so it converts, which is also the only place that
 * conversion is exercised end to end. */
static ez2_judgement from_game_grade(int g)
{
    return (ez2_judgement)(6 - g);
}

/* The three scoring states, matching oracle_sink.cpp's sink_state(): 0 is
 * the keys modes, 1 is CV2Mix, 2 is a Radio mode under the hard option -
 * where the oracle side sets `g_1b2ea20` + mode 6 and the port selects
 * EZ2_SCORE_KEYS_ALT. */
static const char *sink_prefix(int state)
{
    return state == 1 ? "cv2" : state == 2 ? "alt" : "key";
}

static ez2_score_model sink_model(int state)
{
    return state == 1 ? EZ2_SCORE_CV2 :
           state == 2 ? EZ2_SCORE_KEYS_ALT : EZ2_SCORE_KEYS;
}

static void sink_play(int state, const char *name, const int *grades, int n)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    /* The reference chart's rates, by their .ini NAMES - which is the whole
     * point: the oracle side sets the same numbers by OFFSET, so if the port
     * ever re-crosses the two negative ones the two sides diverge. */
    ini.gauge_cool = 0.3f;
    ini.gauge_kool = 0.3f;   /* the parser mirrors Cool into Kool */
    ini.gauge_good = 0.2f;
    ini.gauge_miss = -1.8f;
    ini.gauge_fail = -4.2f;

    ez2_score_init(&s, 100.0f, 100.0f);
    ez2_score_set_model(&s, sink_model(state));

    for (i = 0; i < n; i++) {
        ez2_score_apply(&s, from_game_grade(grades[i]), &ini);
        printf("sink %s-%s %d g=%d score=%ld combo=%ld max=%ld gauge=%.4f "
               "n=%ld,%ld,%ld,%ld,%ld\n",
               sink_prefix(state),
               name, i, grades[i], s.score, s.combo, s.max_combo,
               (double)s.gauge,
               s.counts[EZ2_J_MISS], s.counts[EZ2_J_FAIL],
               s.counts[EZ2_J_GOOD], s.counts[EZ2_J_COOL],
               s.counts[EZ2_J_KOOL]);
    }
}

/* The event sweep - `count` and `flag`, which sink_play pins at 1. Mirrors
 * oracle_sink.cpp's sink_events; see the commentary there. */
struct SinkEvent { int grade, count, flag; };

static void sink_events(int state, const char *name,
                        const struct SinkEvent *ev, int n)
{
    ez2_song_ini ini;
    ez2_score s;
    int i;

    ez2_song_ini_defaults(&ini);
    ini.gauge_cool = 0.3f;
    ini.gauge_kool = 0.3f;
    ini.gauge_good = 0.2f;
    ini.gauge_miss = -1.8f;
    ini.gauge_fail = -4.2f;

    ez2_score_init(&s, 100.0f, 100.0f);
    ez2_score_set_model(&s, sink_model(state));

    for (i = 0; i < n; i++) {
        ez2_score_commit(&s, from_game_grade(ev[i].grade),
                         ev[i].count, ev[i].flag, &ini);
        printf("sinkev %s-%s %d g=%d c=%d f=%d score=%ld combo=%ld max=%ld "
               "gauge=%.4f n=%ld,%ld,%ld,%ld,%ld\n",
               sink_prefix(state),
               name, i, ev[i].grade, ev[i].count, ev[i].flag,
               s.score, s.combo, s.max_combo, (double)s.gauge,
               s.counts[EZ2_J_MISS], s.counts[EZ2_J_FAIL],
               s.counts[EZ2_J_GOOD], s.counts[EZ2_J_COOL],
               s.counts[EZ2_J_KOOL]);
    }
}

/* The two-player sweep - mirrors oracle_sink.cpp's sink_two; see the
 * commentary there. The port has no slot list and no global down flags:
 * two independent scores, `failed` as the sticky down flag, and
 * ez2_score_game_over as the raise rule are the model being checked. */
struct Sink2pEvent { int player, grade; };

static void sink_two(const char *name, const struct Sink2pEvent *ev, int n)
{
    ez2_song_ini ini;
    ez2_score p[2];
    int i;

    ez2_song_ini_defaults(&ini);
    ini.gauge_cool = 0.3f;
    ini.gauge_kool = 0.3f;
    ini.gauge_good = 0.2f;
    ini.gauge_miss = -1.8f;
    ini.gauge_fail = -4.2f;

    ez2_score_init(&p[0], 100.0f, 100.0f);
    ez2_score_init(&p[1], 100.0f, 100.0f);
    ez2_score_set_model(&p[0], EZ2_SCORE_KEYS);
    ez2_score_set_model(&p[1], EZ2_SCORE_KEYS);

    for (i = 0; i < n; i++) {
        ez2_score_apply(&p[ev[i].player], from_game_grade(ev[i].grade), &ini);
        printf("sink2p %s %d p=%d g=%d s0=%ld c0=%ld g0=%.4f "
               "s1=%ld c1=%ld g1=%.4f d0=%d d1=%d go=%d\n",
               name, i, ev[i].player, ev[i].grade,
               p[0].score, p[0].combo, (double)p[0].gauge,
               p[1].score, p[1].combo, (double)p[1].gauge,
               p[0].failed, p[1].failed,
               ez2_score_game_over(&p[0], &p[1]));
    }
}

static void sink_sweep(void)
{
    static int all_kool[64], all_good[64], mixed[64], killer[64], longrun[400];
    int i;

    for (i = 0; i < 64; i++) all_kool[i] = 5;
    for (i = 0; i < 64; i++) all_good[i] = 3;
    for (i = 0; i < 64; i++) mixed[i] = 5 - (i % 5);
    for (i = 0; i < 64; i++) killer[i] = (i < 40) ? 1 : 5;
    for (i = 0; i < 400; i++) longrun[i] = (i % 17 == 16) ? 3 : 5;

    for (i = 0; i < 3; i++) {
        sink_play(i, "kool",  all_kool, 64);
        sink_play(i, "good",  all_good, 64);
        sink_play(i, "mixed", mixed,    64);
        sink_play(i, "kill",  killer,   64);
        sink_play(i, "long",  longrun,  400);
    }

    {
        static const struct SinkEvent batch[] = {
            { 5, 1, 1 }, { 5, 3, 1 }, { 5, 7, 1 }, { 5, 20, 1 },
            { 4, 5, 1 }, { 3, 2, 1 }, { 5, 1, 1 }
        };
        static const struct SinkEvent flagoff[] = {
            { 5, 1, 1 }, { 5, 1, 1 }, { 5, 1, 1 },
            { 5, 1, 0 },
            { 1, 1, 0 },
            { 2, 1, 0 },
            { 5, 1, 1 },
            { 1, 1, 1 }
        };
        static const struct SinkEvent zero[] = {
            { 5, 1, 1 }, { 5, 0, 1 }, { 5, -3, 1 }, { 1, 0, 1 }, { 5, 1, 1 }
        };
        static const struct SinkEvent latch[] = {
            { 5, 4, 1 }, { 5, 2, 1 }, { 1, 1, 1 }, { 4, 6, 1 }, { 5, 1, 1 }
        };

        for (i = 0; i < 3; i++) {
            sink_events(i, "batch",   batch,
                        (int)(sizeof batch / sizeof batch[0]));
            sink_events(i, "flagoff", flagoff,
                        (int)(sizeof flagoff / sizeof flagoff[0]));
            sink_events(i, "zero",    zero,
                        (int)(sizeof zero / sizeof zero[0]));
            sink_events(i, "latch",   latch,
                        (int)(sizeof latch / sizeof latch[0]));
        }
    }

    {
        static struct Sink2pEvent clean[32], bothdie[112];
        int m = 0;

        for (i = 0; i < 32; i++) {
            clean[i].player = i & 1;
            clean[i].grade = 5;
        }
        for (i = 0; i < 48; i++, m++) {
            bothdie[m].player = i & 1;
            bothdie[m].grade = (i & 1) ? 5 : 1;
        }
        for (i = 0; i < 8; i++, m++) {
            bothdie[m].player = i & 1;
            bothdie[m].grade = 5;
        }
        for (i = 0; i < 48; i++, m++) {
            bothdie[m].player = i & 1;
            bothdie[m].grade = (i & 1) ? 1 : 5;
        }
        for (i = 0; i < 8; i++, m++) {
            bothdie[m].player = i & 1;
            bothdie[m].grade = 5;
        }

        sink_two("clean",   clean,   32);
        sink_two("bothdie", bothdie, m);
    }
}


/* ---- THE BREAK RUN - g_1b5f19c, the gauge-over's own counter -------------
 *
 * The sink adds one to g_1b5f19c on every flagged combo break (0x42e720) and
 * zeroes it on every flagged combo increment (0x42e78d); under RubyMix
 * (g_modeIndex 1) a break ZEROES it until the game-over latch g_1b2ea28 is up.
 * Panel::m429170 raises the gauge-over only at >= 50 (0x429322), so this
 * number decides when a dead stage ends. States 0..2 as sink_state, plus 3 =
 * RubyMix under the plain keys table. m420570 is a stub here, so the latch is
 * set the way m4204b0 would have it: raised once the gauge is down. */
static int break_script(struct SinkEvent *ev)
{
    int n = 0, i;

    for (i = 0; i < 30; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 1; }
    for (i = 0; i < 20; i++) { ev[n].grade = 2; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 5; ev[n].count = 1; ev[n++].flag = 1;
    for (i = 0; i < 49; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 3; ev[n].count = 1; ev[n++].flag = 1;     /* CV2: no reset */
    for (i = 0; i < 10; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 0; }
    ev[n].grade = 5; ev[n].count = 1; ev[n++].flag = 0;     /* flag 0: no reset */
    for (i = 0; i < 55; i++) { ev[n].grade = i & 1 ? 2 : 1; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 4; ev[n].count = 3; ev[n++].flag = 1;
    ev[n].grade = 1; ev[n].count = 0; ev[n++].flag = 1;     /* count 0: nothing */
    for (i = 0; i < 5; i++) { ev[n].grade = 2; ev[n].count = 1; ev[n++].flag = 1; }
    return n;
}

static void break_sweep(void)
{
    static struct SinkEvent ev[256];
    int n = break_script(ev), state, i;
    ez2_song_ini ini;

    ez2_song_ini_defaults(&ini);
    ini.gauge_cool = 0.3f;
    ini.gauge_kool = 0.3f;
    ini.gauge_good = 0.2f;
    ini.gauge_miss = -1.8f;
    ini.gauge_fail = -4.2f;

    for (state = 0; state < 4; state++) {
        ez2_score s;

        ez2_score_init(&s, 100.0f, 100.0f);
        ez2_score_set_model(&s, sink_model(state == 3 ? 0 : state));
        s.ruby = (state == 3);
        for (i = 0; i < n; i++) {
            ez2_score_commit(&s, from_game_grade(ev[i].grade),
                             ev[i].count, ev[i].flag, &ini);
            printf("brk %d %d g=%d c=%d f=%d run=%ld combo=%ld dead=%d\n",
                   state, i, ev[i].grade, ev[i].count, ev[i].flag,
                   s.break_run, s.combo, s.failed);
        }
    }
}

int main(int argc, char **argv)
{
    int i;

    if (argc > 1 && strcmp(argv[1], "--breaks") == 0) {
        break_sweep();
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "--sink") == 0) {
        sink_sweep();
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "--judge") == 0) {
        judge_sweep();
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "--mix") == 0) {
        static const int mixes[] = { 127, 96, 64, 1, 0 };
        static const int poss[]  = { 64, 0, 32, 96, 127 };
        int v;
        size_t a, p;

        for (a = 0; a < sizeof mixes / sizeof mixes[0]; a++)
            for (p = 0; p < sizeof poss / sizeof poss[0]; p++)
                for (v = 0; v <= 127; v++)
                    printf("mix %d %d %d %d %d -> %d %d\n",
                           127, mixes[a], mixes[a], poss[p], v,
                           ez2_ds_level(127, mixes[a], mixes[a], v),
                           ez2_ds_pan(poss[p], v));
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "--rng") == 0) {
        static const unsigned seeds[] = { 0, 1, 2, 12345, 0x7fffffff,
                                          0xffffffffu, 1664525u, 2026u };
        size_t s;
        int k;
        ez2_rng r;

        /* The implicit seed first - ez2_rand() before any ez2_srand, which is
         * the CRT's untouched seed-1 state. Order matters: the oracle side
         * shares one global generator with its seeded sweep. */
        for (k = 0; k < 8; k++)
            printf("rng-default %d %d\n", k, ez2_rand());

        for (s = 0; s < sizeof seeds / sizeof seeds[0]; s++) {
            ez2_rng_seed(&r, seeds[s]);
            for (k = 0; k < 64; k++)
                printf("rng %u %d %d\n", seeds[s], k, ez2_rng_next(&r));
        }
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "--maxes") == 0) {
        for (i = 2; i < argc; i++)
            printf("%s %ld\n", argv[i], ez2_score_max(atol(argv[i])));
        return 0;
    }

    for (i = 1; i + 1 < argc; i += 2) {
        int count = atoi(argv[i]);
        long max = atol(argv[i + 1]);
        static const int pct[] = { 100, 98, 95, 93, 90, 85, 80, 70, 60, 50, 40 };
        size_t p;

        for (p = 0; p < sizeof pct / sizeof pct[0]; p++) {
            long on = (long)((double)max * pct[p] / 100.0);
            emit(0, count, (int)(on - 1), 0, 0);
            emit(0, count, (int)on,       0, 0);
            emit(0, count, (int)(on + 1), 0, 0);
        }
        for (p = 0; p < sizeof pct / sizeof pct[0]; p++) {
            int hits = (int)((double)count * pct[p] / 100.0);
            emit(1, count, 0, hits, 0);
            emit(1, count, 0, hits - 1, 1);
            emit(1, count, 0, 0, hits);
        }
    }
    return 0;
}
