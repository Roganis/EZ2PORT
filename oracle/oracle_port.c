/* The PORT side of the differential: the same sweep, through ez2/score.c.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Prints exactly the lines oracle_vc.cpp prints, so `diff` is the comparison.
 * With `--maxes N...` it instead prints the port's idea of ez2_score_max for
 * each count, which run.sh feeds to the oracle side as its score grid.
 */
#include "../ez2/mixparam.h"
#include "../ez2/rng.h"
#include "../ez2/score.h"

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

int main(int argc, char **argv)
{
    int i;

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
