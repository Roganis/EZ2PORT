/* The RNG must be Microsoft's, not the host's.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "../ez2/rng.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s: %s\n", cond ? "ok" : "FAIL", what);
    if (!cond)
        failures++;
}

/* THE CANONICAL SEQUENCE. srand(1) then ten rand()s, from the recurrence
 * seed = seed*214013 + 2531011, value = (seed >> 16) & 0x7fff. If the port
 * ever produces anything else, every random-option chart it generates differs
 * from the cabinet's. */
static void test_known_vectors(void)
{
    static const int seed1[10] = {
        41, 18467, 6334, 26500, 19169, 15724, 11478, 29358, 26962, 24464
    };
    static const int seed0[6]  = { 38, 7719, 21238, 2437, 8855, 11797 };
    static const int seed12345[6] = { 7584, 19164, 25795, 22125, 5828, 23405 };
    ez2_rng r;
    int i, ok = 1;

    ez2_rng_seed(&r, 1);
    for (i = 0; i < 10; i++)
        if (ez2_rng_next(&r) != seed1[i]) ok = 0;
    check(ok, "srand(1) gives 41, 18467, 6334, 26500, ... - MSVC's sequence");

    ok = 1;
    ez2_rng_seed(&r, 0);
    for (i = 0; i < 6; i++)
        if (ez2_rng_next(&r) != seed0[i]) ok = 0;
    check(ok, "srand(0) gives 38, 7719, 21238, ...");

    ok = 1;
    ez2_rng_seed(&r, 12345);
    for (i = 0; i < 6; i++)
        if (ez2_rng_next(&r) != seed12345[i]) ok = 0;
    check(ok, "srand(12345) gives 7584, 19164, 25795, ...");
}

static void test_defaults_to_seed_one(void)
{
    /* MSVC's CRT behaves as if srand(1) had been called. A process that never
     * seeds - which is not the game, but is any tool built on this - must
     * still start where the game's would. */
    check(ez2_rand() == 41 && ez2_rand() == 18467,
          "the process-wide generator starts at seed 1, like the CRT's");

    ez2_srand(1);
    check(ez2_rand() == 41, "and ez2_srand re-seeds it");
}

static void test_range(void)
{
    ez2_rng r;
    int i, lo = EZ2_RAND_MAX + 1, hi = -1;

    ez2_rng_seed(&r, 7);
    for (i = 0; i < 20000; i++) {
        int v = ez2_rng_next(&r);
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    check(lo >= 0 && hi <= EZ2_RAND_MAX,
          "values stay inside 0..32767 - fifteen bits, NOT the host's RAND_MAX");
    check(hi > 32000 && lo < 700, "and they do span most of it");
}

static void test_below_keeps_the_bias(void)
{
    ez2_rng a, b;
    int i, same = 1;

    /* ez2_rng_below IS `rand() % n`, which is what every call site in the
     * binary writes. Checked by construction rather than by distribution:
     * a "better" reduction would consume a different number of draws and
     * desynchronise everything downstream of it. */
    ez2_rng_seed(&a, 99);
    ez2_rng_seed(&b, 99);
    for (i = 0; i < 500; i++)
        if (ez2_rng_below(&a, 7) != ez2_rng_next(&b) % 7) same = 0;
    check(same, "below(n) is exactly rand() %% n, one draw per call, bias and all");

    ez2_rng_seed(&a, 3);
    check(ez2_rng_below(&a, 0) == 0 && ez2_rng_below(&a, -4) == 0,
          "a non-positive range yields 0 rather than dividing by it");
}

/* The game reduces with `% m_randRange[kind]` in InGame::pickDistinct
 * @0x433cf0 and rejects duplicates by re-drawing. Reproduced here as a shape
 * check: the rejection loop must consume draws until it has eight distinct
 * values, so the count of draws is data-dependent and must not be
 * "optimised" into a shuffle. */
static void test_pick_distinct_shape(void)
{
    ez2_rng r;
    int out[8], i, j, draws = 0, distinct = 1;

    ez2_rng_seed(&r, 2026);
    for (i = 0; i < 8; i++) {
        int dup;
        do {
            out[i] = ez2_rng_below(&r, 12);
            draws++;
            dup = 0;
            for (j = 0; j < i; j++)
                if (out[i] == out[j]) dup = 1;
        } while (dup);
    }
    for (i = 0; i < 8; i++)
        for (j = 0; j < i; j++)
            if (out[i] == out[j]) distinct = 0;
    check(distinct, "the reject-and-redraw loop does produce eight distinct values");
    check(draws > 8,
          "and it costs more than eight draws - the redraws are observable, "
          "so a shuffle would desynchronise every later call");
}

int main(void)
{
    test_known_vectors();
    test_defaults_to_seed_one();
    test_range();
    test_below_keeps_the_bias();
    test_pick_distinct_shape();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
