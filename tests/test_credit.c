/* The credit counter against Obj40C180's own rules.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every assertion cites the function it mirrors: consume @0x418890,
 * serviceCoins @0x418760, ShowCredit::update2 @0x44fb40, the START-lamp
 * rule @0x44e780, TestModeDirector @0x4766e0.
 */
#include "../ez2/credit.h"

#include <stdio.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

int main(void)
{
    ez2_credit c;

    /* FREE PLAY: need == 0. consume never deducts and never refuses, but
       the counter is still what the title's START arm reads. */
    ez2_credit_init(&c, 0, 0);
    check(c.have == 0 && c.need == 0, "free play starts empty");
    check(ez2_credit_consume(&c) == 1 && c.have == 0,
          "consume @0x418890 says yes at need == 0 and deducts nothing");
    check(ez2_credit_enough(&c) == 1, "have >= need holds at need == 0");
    check(ez2_credit_count(&c) == 0, "the plate shows no count in free play");
    check(ez2_credit_tick(&c) == 0, "update2 @0x44fb40 returns at need == 0");
    ez2_credit_coin(&c);
    check(c.have == 1 && ez2_credit_take_inserted(&c) == 1 &&
          ez2_credit_take_inserted(&c) == 0,
          "a coin bumps the latch and raises g_coinInserted once");
    ez2_credit_consume(&c);
    check(c.have == 1, "and free play keeps it for ever after");

    /* COIN MODE: two coins a credit. */
    ez2_credit_init(&c, 2, 0);
    check(ez2_credit_consume(&c) == 0, "no coins: consume refuses");
    check(ez2_credit_enough(&c) == 0, "no coins: the START lamp is off");
    ez2_credit_coin(&c);
    check(ez2_credit_tick(&c) == 1, "one of two coins: coin0.wav");
    check(ez2_credit_enough(&c) == 0 && ez2_credit_consume(&c) == 0,
          "one of two coins is not a credit");
    ez2_credit_service(&c);
    check(ez2_credit_tick(&c) == 2, "the second completes it: coin1.wav");
    check(ez2_credit_count(&c) == 1 && ez2_credit_enough(&c) == 1,
          "one credit shown, START lamp on");
    check(ez2_credit_consume(&c) == 1 && c.have == 0,
          "consume takes exactly `need`");
    check(ez2_credit_tick(&c) == 0, "nothing new to hear after a consume");

    /* The nineteen-credit sweep. */
    ez2_credit_init(&c, 1, 38);
    ez2_credit_tick(&c);
    check(c.have == 0, "have / need >= 19 zeroes the counter");
    ez2_credit_init(&c, 1, 18);
    ez2_credit_tick(&c);
    check(c.have == 18, "eighteen credits are kept");

    /* Test mode. */
    ez2_credit_init(&c, 1, 5);
    ez2_credit_enter_test(&c);
    check(c.have == 0, "entering test mode clears the count @0x4766e0");
    ez2_credit_coin(&c);
    ez2_credit_service(&c);
    check(c.have == 0, "and neither input counts while it is up");
    ez2_credit_leave_test(&c);
    ez2_credit_coin(&c);
    check(c.have == 1, "leaving it lets them count again @0x4761e0");

    /* The bookkeeping seed. */
    ez2_credit_init(&c, 4, 9);
    check(ez2_credit_count(&c) == 2, "nine coins at four a credit is two");

    /* AFTER THE TEST MENU, free play: START reads `have != 0`, so an empty
       counter is a dead START. Coin mode keeps the cabinet's empty one. */
    ez2_credit_init(&c, 0, 1);
    ez2_credit_enter_test(&c);
    ez2_credit_leave_test(&c);
    ez2_credit_seed_free_play(&c);
    check(c.have == 1 && ez2_credit_tick(&c) == 0,
          "free play: START is live again after the test menu, silently");
    ez2_credit_init(&c, 2, 3);
    ez2_credit_enter_test(&c);
    ez2_credit_leave_test(&c);
    ez2_credit_seed_free_play(&c);
    check(c.have == 0, "coin mode: the test menu still empties the counter");

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
