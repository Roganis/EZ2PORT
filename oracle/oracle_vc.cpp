/* The ORACLE side: the original's own code, compiled and run.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * WHY THIS IS AN ORACLE AT ALL. `../../src/scorerank.cpp` is verified
 * byte-identical to the original at 0x472b40 by reccmp. Its behaviour is
 * therefore the original's behaviour, exactly - not a description of it, not a
 * reading of it. Running it and comparing against the port's C is a genuine
 * differential test, and unlike driving the real cabinet it needs no window,
 * no credits and no person.
 *
 * WHAT IT CANNOT COVER. Only what is matched. The judge core @0x426500 and the
 * commit @0x42fd90 are not reconstructed, so the windows->grade step and the
 * gauge are still verified by reading rather than by running. This oracle
 * covers the score formula and BOTH grade ladders, which is the part of the
 * "must be exact" column a reimplementation is most likely to get subtly
 * wrong - the accumulation is logarithmic, the truncation direction matters,
 * and the comparisons are made in FLOAT where the port uses double.
 *
 * Built by run.sh with the decomp's own VC7.1 toolchain under Wine. It is NOT
 * part of the reccmp build and cannot affect it: it compiles scorerank.cpp
 * into a separate executable of its own.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "judge.h"
#include "scorekeeper.h"
#include "ksongplayer.h"
#include "sound.h"

/* The globals scorerank.cpp declares extern. In the real binary these live in
 * other TUs; here they are the knobs the sweep turns. */
int g_elemCount;                        /* 0x1b2e718 - which player slot */
int g_1b2eb6c;                          /* which ladder applies */
int g_1b2ebac;
int g_1b2f058[5], g_1b2ebe0[5], g_1b5f15c[5], g_1b2f120[5];
int g_1b2ea38[5], g_1b2e9fc[5], g_1b2e668[5];

/* One case, printed in a shape the port side reproduces verbatim so a plain
 * `diff` is the whole comparison. */
static void emit(int flag, int count, int score, int kool, int cool)
{
    ScoreKeeper k;
    ScoreRecord *r;
    int grade;

    memset(&k, 0, sizeof k);
    g_elemCount = 0;
    g_1b2eb6c = flag;

    r = &k.rec[0];
    r->f0  = count;                     /* the note count rank() divides by */
    r->f14 = cool;                      /* the two tiers the hit ladder adds */
    r->f18 = kool;
    k.m_1e8 = score;                    /* the accumulated score */

    grade = k.rank();
    printf("%d %d %d %d %d -> %d\n", flag, count, score, kool, cool, grade);
}

/* THE SWEEP. Deliberately concentrated on the boundaries: a formula that is
 * wrong by a fraction of a note only shows up where a percentage crosses a
 * ladder step, and it shows up there on EVERY chart. The score values are
 * generated from the port's own idea of the maximum (passed in on the command
 * line) so that a disagreement about the maximum lands exactly on a boundary
 * rather than being averaged away.
 *
 * Reading the maximum from the port is not circular: rank() computes its own
 * total internally and never sees this number. If the two disagree, the grades
 * at the boundary disagree, which is the whole point.
 */
/* THE RNG, STRAIGHT OUT OF THE CRT THIS BINARY STATICALLY LINKS.
 *
 * `rand` @0x47928f and `srand` @0x479282 are annotated LIBRARY in
 * ../../src/library.cpp - they ARE the MSVC 7.1 CRT's, so calling them here
 * calls the same code the original runs. The port reimplements the recurrence
 * in ez2/rng.c; this is what proves the reimplementation, rather than the
 * published-constants argument that is all a unit test can offer. */
static void emit_rng(unsigned seed, int n)
{
    int i;

    srand(seed);
    for (i = 0; i < n; i++)
        printf("rng %u %d %d\n", seed, i, rand());
}

/* THE PER-NOTE MIX, out of the matched setters themselves.
 *
 * KEZPlayer::setVolume @0x40f4a0 and ::setPan @0x40f550 hand their results to
 * a virtual on the SoundParam's target, so the oracle supplies a target that
 * simply records what it was given. Everything above that - the two integer
 * divisions, the pan weighting - is the original's own arithmetic running. */
/* include/sound.h DECLARES IVolTarget's virtuals without defining them - it
 * exists to fix a vtable layout, and the real binary never instantiates it.
 * Deriving from it here therefore needs the base's slots to exist, so this TU
 * supplies them. It is not part of the reccmp build and cannot affect it. */
void IVolTarget::vf00() {}
void IVolTarget::vf01() {}
void IVolTarget::vf02() {}
void IVolTarget::vf03() {}
void IVolTarget::vf04(int) {}
void IVolTarget::vf05() {}
void IVolTarget::vf07() {}
void IVolTarget::setPan(int)   {}
void IVolTarget::setLevel(int) {}

struct CaptureTarget : IVolTarget
{
    int level, pan;
    CaptureTarget() : level(0), pan(0) {}
    void setPan(int v)   { pan = v; }
    void setLevel(int v) { level = v; }
};

static void emit_mix(int master, int mixa, int mixb, int panpos, int v)
{
    CaptureTarget t;
    SoundParam sp;
    KEZPlayer *pl = (KEZPlayer *)calloc(1, sizeof(KEZPlayer));

    memset(&sp, 0, sizeof sp);
    sp.field_0x18 = mixb;
    sp.field_0x1c = mixa;
    sp.field_0x20 = panpos;
    sp.field_0x24 = &t;
    pl->f726c = master;

    pl->setVolume(&sp, v);
    pl->setPan(&sp, v);
    printf("mix %d %d %d %d %d -> %d %d\n",
           master, mixa, mixb, panpos, v, t.level, t.pan);
    free(pl);
}


/* ---- the JUDGE arm: the windows -> grade step ---------------------------
 *
 * READ THE CAVEAT BEFORE TRUSTING THIS ONE, but read what it actually says.
 * Every other arm here compiles a function reccmp reports at 100%, so running
 * it IS the original's behaviour. `Judge::grade` @0x426500 is at 84.11%, so
 * this arm is weaker - but the gap is ENUMERATED rather than unknown.
 *
 * Fifty instructions, nine of which differ, and none semantically: one value
 * lives in ebp in the original and edi here, two constants are materialised in
 * the other order, two instructions are scheduled before the epilogue pops
 * instead of between them, and two branch displacements follow from that.
 * Every instruction of the original is present, in the same basic blocks, with
 * the same operands bar that one register. src/judgegrade.cpp lists them and
 * the thirty-five source forms that failed to close the last one.
 *
 * So the honest statement is not "this might be wrong" but "this is the
 * original's control flow and arithmetic, compiled with a different register
 * assignment". Upgrade path unchanged: if 0x426500 ever matches, the arm
 * becomes authoritative with no change to the sweep. The register wall is
 * understood and does not look closeable, so do not count on it.
 *
 * WHAT IT SWEEPS. The shipped default window table @0x48ff98 is
 * {-1, -1, 24, 12, 4, 2} in memory order, i.e. grade 5 at 2 ticks and grades 1
 * and 0 unreachable. dt runs either side of the note past the outermost
 * window, so every boundary is crossed in both directions - the port judges
 * |dt| against ONE set of windows where the original has TWO tables, and a
 * symmetric sweep is what makes that equivalence a measurement.
 *
 * The FAST/SLOW counters are printed too: only a COOL feeds them, and only
 * once per press, so the sweep also pins that the side flag is consumed. */
/* src/judgegrade.cpp defines the two counters; the two SHOW flags it also
 * writes live in src/gamepanels.cpp, which this link does not pull in, so
 * they are supplied here the way the IVolTarget slots are. */
extern int g_fastCount;   /* 0x1b2eaa8 */
extern int g_slowCount;   /* 0x1b5f1a0 */
int g_showSlow;           /* 0x1b2ea1c */
int g_showFast;           /* 0x1b2ef3c */

static const int JUDGE_DEFAULTS[6] = { -1, -1, 24, 12, 4, 2 };

static void judge_sweep(void)
{
    Judge *j = (Judge *)calloc(1, sizeof(Judge));
    JudgeLane lane;
    int dt;

    memset(&lane, 0, sizeof lane);
    for (dt = 0; dt < 6; dt++) {
        lane.windows[0][dt] = JUDGE_DEFAULTS[dt];
        lane.windows[1][dt] = JUDGE_DEFAULTS[dt];
    }

    for (dt = -40; dt <= 40; dt++) {
        int before_fast = g_fastCount, before_slow = g_slowCount;
        int g;

        /* Press at time (1000 + dt) against a note at 1000. */
        j->f24e8 = 0;
        j->f24ec = 0;
        g = j->grade(&lane, 1000 + dt, 1000);
        printf("judge %d -> %d %d %d\n", dt, g,
               g_fastCount - before_fast, g_slowCount - before_slow);
    }
    free(j);
}


/* The sink arm lives in its own translation unit (oracle_sink.cpp): it has to
 * DEFINE a dozen of the game's globals to drive the sink with, and several of
 * them are already defined above for the rank arm with different shapes. */
extern void sink_sweep();
extern void break_sweep();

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
                    emit_mix(127, mixes[a], mixes[a], poss[p], v);
        return 0;
    }

    if (argc > 1 && strcmp(argv[1], "--rng") == 0) {
        static const unsigned seeds[] = { 0, 1, 2, 12345, 0x7fffffff,
                                          0xffffffffu, 1664525u, 2026u };
        size_t s;

        /* THE IMPLICIT SEED FIRST, and it has to be first: this is the state
         * the CRT starts in with no srand at all, which is what ez2_rand()
         * claims to mirror. Printing it after the sweep below measured the
         * tail of srand(2026) instead - the oracle caught that, which is a
         * fair demonstration that it is comparing real state and not a
         * restated constant. */
        for (i = 0; i < 8; i++)
            printf("rng-default %d %d\n", i, rand());

        for (s = 0; s < sizeof seeds / sizeof seeds[0]; s++)
            emit_rng(seeds[s], 64);
        return 0;
    }

    /* argv: pairs of "count max" from the port. */
    for (i = 1; i + 1 < argc; i += 2) {
        int count = atoi(argv[i]);
        long max = atol(argv[i + 1]);
        static const int pct[] = { 100, 98, 95, 93, 90, 85, 80, 70, 60, 50, 40 };
        size_t p;

        for (p = 0; p < sizeof pct / sizeof pct[0]; p++) {
            /* On the step, and one unit either side of it. */
            long on = (long)((double)max * pct[p] / 100.0);
            emit(0, count, (int)(on - 1), 0, 0);
            emit(0, count, (int)on,       0, 0);
            emit(0, count, (int)(on + 1), 0, 0);
        }
        /* And the hit ladder, on its own boundaries. */
        for (p = 0; p < sizeof pct / sizeof pct[0]; p++) {
            int hits = (int)((double)count * pct[p] / 100.0);
            emit(1, count, 0, hits, 0);
            emit(1, count, 0, hits - 1, 1);
            emit(1, count, 0, 0, hits);
        }
    }
    return 0;
}
