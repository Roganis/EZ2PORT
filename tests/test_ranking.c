/* A chart's local top five.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Self-contained apart from the last block, which reads the shipped files when
 * EZ2_ROOT points at them.
 */
#include "../ez2/ranking.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void test_shape(void)
{
    unsigned char b[EZ2_RANK_BYTES];
    ez2_ranking r, back;
    int i;

    check(EZ2_RANK_BYTES == 60, "sixty bytes: five names of eight, five ints");

    ez2_ranking_defaults(&r);
    check(strcmp(r.slots[0].name, "EZ2AC_FN") == 0 && r.slots[4].score == 0,
          "the defaults are what @0x430e62 fills in when the file is absent");

    /* NAMES FIRST, ALL FIVE, THEN THE SCORES - two arrays, not five records.
     * Getting that backwards would still round-trip, so the test builds the
     * bytes by hand rather than trusting write(). */
    memset(b, ' ', sizeof b);
    memcpy(b + 0 * 8, "ALICE   ", 8);
    memcpy(b + 1 * 8, "BOB     ", 8);
    for (i = 0; i < 5; i++) {
        unsigned v = (unsigned)(1000 - i * 100);
        b[40 + i * 4]     = (unsigned char)(v & 0xff);
        b[40 + i * 4 + 1] = (unsigned char)((v >> 8) & 0xff);
        b[40 + i * 4 + 2] = 0;
        b[40 + i * 4 + 3] = 0;
    }
    check(ez2_ranking_parse(b, sizeof b, &r) == EZ2_RANKING_OK, "and it parses");
    check(strncmp(r.slots[0].name, "ALICE", 5) == 0 && r.slots[0].score == 1000,
          "slot 0 pairs the first name with the first score");
    check(strncmp(r.slots[1].name, "BOB", 3) == 0 && r.slots[1].score == 900,
          "and slot 1 with the second - the two arrays are indexed together");

    ez2_ranking_write(&r, b);
    check(ez2_ranking_parse(b, sizeof b, &back) == EZ2_RANKING_OK &&
          back.slots[1].score == 900 &&
          strncmp(back.slots[1].name, "BOB", 3) == 0,
          "write is parse's inverse");

    check(ez2_ranking_parse(b, 59, &r) == EZ2_RANKING_ERR_SIZE,
          "a file that is not sixty bytes is refused, not padded");
}

static void test_placing(void)
{
    ez2_ranking r;
    int i;

    ez2_ranking_defaults(&r);
    for (i = 0; i < EZ2_RANK_SLOTS; i++)
        r.slots[i].score = 500 - i * 100;      /* 500 400 300 200 100 */

    check(ez2_ranking_place(&r, 600) == 0, "a new best places first");
    check(ez2_ranking_place(&r, 350) == 2, "and a middling score in the middle");
    check(ez2_ranking_place(&r, 50) == -1, "one below the table does not place");
    check(ez2_ranking_place(&r, 300) == 3,
          "a TIE does not displace: equalling third places BELOW it, at four - "
          "which still beats the 200 that was there");

    ez2_ranking_insert(&r, 2, "NEWCOMER-TOO-LONG", 350);
    check(r.slots[2].score == 350 && r.slots[3].score == 300 &&
          r.slots[4].score == 200,
          "inserting pushes the rest down and drops the last");
    check(strlen(r.slots[2].name) == EZ2_RANK_NAME,
          "and the name is cut to eight, which is all the field holds");
}

static void test_real(void)
{
    const char *root = getenv("EZ2_ROOT");
    static const char *const probe[][3] = {
        { "5keyMix", "11stargazer", "0" },
        { "5keyMix", "11whisper",   "1" },
        { "StreetMix", "lovely",    "0" }
    };
    size_t i;
    int read = 0, absent = 0;

    if (!root) {
        printf("skip: EZ2_ROOT unset - the shipped tables are not checked\n");
        return;
    }
    for (i = 0; i < sizeof probe / sizeof probe[0]; i++) {
        ez2_ranking r;
        int rc = ez2_ranking_load(root, probe[i][0], probe[i][1],
                                  atoi(probe[i][2]), &r);
        if (rc == EZ2_RANKING_OK) {
            read++;
            printf("      rank_%s_%s: top is %-8s %d\n", probe[i][0],
                   probe[i][1], r.slots[0].name, r.slots[0].score);
        } else if (rc == EZ2_RANKING_ABSENT) {
            absent++;
        } else {
            check(0, "a shipped ranking file parsed cleanly");
        }
    }
    check(read + absent == 3, "every probe either read or was absent");
    check(read > 0, "and at least one shipped file was read");
}

int main(void)
{
    test_shape();
    test_placing();
    test_real();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
