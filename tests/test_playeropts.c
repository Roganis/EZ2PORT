/* Per-player options, and the equality rule the play loop branches on.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * `ez2_player_opts_equal` is not a convenience - it is the fidelity guarantee.
 * When it says the two sides match, the play loop takes the single-skin,
 * single-scroll path that predates per-player options, so one-player runs and
 * matched duo runs behave exactly as they always did.
 *
 * That makes both of its failure modes serious, in opposite ways:
 *
 *   saying EQUAL when they differ  - one player silently plays on the other's
 *                                    settings, which is the bug this whole
 *                                    change exists to fix;
 *   saying DIFFERENT when they match - a second skin loaded and the scroll
 *                                    split for nothing, on the commonest
 *                                    two-player run there is.
 */
#include "../ez2/playeropts.h"
#include "../ez2/noteorder.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

int main(void)
{
    ez2_player_opts a, b;

    ez2_player_opts_defaults(&a);
    ez2_player_opts_defaults(&b);

    /* THE DEFAULTS ARE A TRANSCRIPTION, not a choice: they are what PlayOpts
     * held before this struct existed, so a player who touches nothing gets
     * the run the port has always given. */
    check(a.speed_index == -1 && a.speed_pct == -1,
          "speed defaults to the MODE's default, not to a number - the port "
          "has never picked one for the player");
    check(a.order == EZ2_OPT_NONE && a.order_seed_set == 0,
          "no note order, and no seed");
    check(a.note_style == 0 && a.black == 0,
          "the default note skin and the ordinary panel");

    check(ez2_player_opts_equal(&a, &b),
          "two untouched players are equal - which is what keeps a plain "
          "two-player credit on the single-skin path it has always used");
    check(ez2_player_opts_equal(&a, &a), "and a set equals itself");

    /* Each field on its own, because a comparison that misses one is a
     * comparison that silently merges two players. */
    b = a; b.speed_pct = 200;
    check(!ez2_player_opts_equal(&a, &b), "a different speed is a difference");
    b = a; b.speed_index = 4;
    check(!ez2_player_opts_equal(&a, &b), "so is a different speed STEP - "
          "CV2Mix uses the index where everything else uses the percent, and "
          "missing it would merge the two sides in exactly one mode");
    b = a; b.note_style = 2;
    check(!ez2_player_opts_equal(&a, &b), "a different note skin is one");
    b = a; b.black = 1;
    check(!ez2_player_opts_equal(&a, &b), "and the black panel is one");
    b = a; b.order = EZ2_OPT_MIRROR;
    check(!ez2_player_opts_equal(&a, &b), "a different arrangement is one");

    /* THE SEED ONLY COUNTS WHEN SOMETHING SHUFFLES. Off, a stray seed on one
     * side is a difference that changes nothing on screen - and treating it
     * as one would split the field for no reason. */
    b = a; b.order_seed = 12345; b.order_seed_set = 1;
    check(a.order == EZ2_OPT_NONE && ez2_player_opts_equal(&a, &b),
          "a seed with the arrangement OFF is not a difference - nothing "
          "shuffles, so nothing on screen can differ");

    a.order = EZ2_OPT_RANDOM;
    b = a;
    check(ez2_player_opts_equal(&a, &b),
          "two players on RANDOM with no seed either side are equal");
    b.order_seed = 7; b.order_seed_set = 1;
    check(!ez2_player_opts_equal(&a, &b),
          "but a seed on one side only IS a difference once the arrangement "
          "is on - one side is repeatable and the other is not, so they are "
          "not playing the same chart");
    a.order_seed = 7; a.order_seed_set = 1;
    check(ez2_player_opts_equal(&a, &b),
          "and the same seed on both is equal again");
    a.order_seed = 8;
    check(!ez2_player_opts_equal(&a, &b),
          "while different seeds shuffle differently and cannot share a "
          "field");

    check(!ez2_player_opts_equal(&a, 0) && !ez2_player_opts_equal(0, &b),
          "a null side is not equal to anything, rather than a crash");

    /* ---- what player two starts from, and what makes it playable -------- */
    {
        ez2_player_opts p1, p2;

        ez2_player_opts_defaults(&p1);
        ez2_player_opts_unset(&p2);

        check(p2.order == -1 && p2.note_style == -1 && p2.black == -1 &&
              p2.speed_pct == -1 && p2.order_seed_set == -1,
              "an untouched player two is UNSET, not defaulted - every field "
              "is the sentinel, `order` included");
        check(p1.order == EZ2_OPT_NONE && p2.order != p1.order,
              "and that is a different thing from EZ2_OPT_NONE, which is a "
              "player choosing to have no arrangement");

        /* THE WHOLE POINT: a credit where nobody opens the 2P panel must run
         * exactly as it did before the panel existed. */
        p1.speed_pct = 250;
        p1.note_style = 3;
        p1.order = EZ2_OPT_RANDOM;
        p1.order_seed = 99; p1.order_seed_set = 1;
        ez2_player_opts_resolve(&p2, &p1);
        check(ez2_player_opts_equal(&p1, &p2),
              "a resolved player two who chose nothing IS player one - which "
              "is what keeps the untouched two-player credit on the "
              "single-skin path");
        check(p2.order_seed_set == 1 && p2.order_seed == 99,
              "including the seed, because they are running 1P's shuffle");

        ez2_player_opts_resolve(&p2, &p1);
        check(ez2_player_opts_equal(&p1, &p2),
              "and resolving twice changes nothing");
    }

    {
        ez2_player_opts p1, p2;

        ez2_player_opts_defaults(&p1);
        p1.speed_pct = 250; p1.note_style = 3;
        p1.order = EZ2_OPT_RANDOM; p1.order_seed = 99; p1.order_seed_set = 1;

        ez2_player_opts_unset(&p2);
        p2.note_style = 5;
        ez2_player_opts_resolve(&p2, &p1);
        check(p2.note_style == 5 && p2.speed_pct == 250,
              "one field chosen is one field kept - the rest still follows "
              "player one");
        check(!ez2_player_opts_equal(&p1, &p2),
              "and that one field is enough to make the two sides differ");

        /* A player who picks their OWN arrangement is not running the other
         * one's shuffle, so they must not inherit its seed. */
        ez2_player_opts_unset(&p2);
        p2.order = EZ2_OPT_MIRROR;
        ez2_player_opts_resolve(&p2, &p1);
        check(p2.order == EZ2_OPT_MIRROR && p2.order_seed_set == 0,
              "their own arrangement does NOT take player one's seed - two "
              "people who both picked RANDOM did not ask to shuffle "
              "identically");

        /* The dial is one control read two ways; half of it inherited would
         * leave 2P holding two contradictory answers. */
        ez2_player_opts_unset(&p2);
        p2.speed_index = 4;
        p1.note_speed = 500;
        ez2_player_opts_resolve(&p2, &p1);
        check(p2.note_speed <= 0, "...nor a card's speed that is 1P's");
        check(p2.speed_index == 4 && p2.speed_pct == -1,
              "setting the CV2 step does not then inherit 1P's percent - "
              "they are one dial, and the mode decides which half is read");
    }

    check((ez2_player_opts_unset(0), ez2_player_opts_resolve(0, 0), 1),
          "and a null side is a no-op rather than a crash");

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
