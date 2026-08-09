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
#include "scorekeeper.h"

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
int main(int argc, char **argv)
{
    int i;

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
