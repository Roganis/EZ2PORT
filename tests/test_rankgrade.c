/* The letters kept beside the machine's best scores.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/rankgrade.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    failures += !ok;
}

int main(void)
{
    ez2_rankgrades g;
    ez2_ranking t;
    char path[600];
    const char *d = getenv("TMPDIR");
    FILE *f;

    snprintf(path, sizeof path, "%s/ez2port-grade-test.txt", d && d[0] ? d : "/tmp");
    remove(path);
    ez2_ranking_defaults(&t);
    ez2_rankgrades_load(&g, path);
    check(g.ok && g.n == 0 && ez2_rankgrades_of(&g, "StreetMix", "delight", 0, 5) == 0, "no file is no letters");
    t.slots[0].score = 900;
    t.slots[1].score = 700;
    check(ez2_rankgrades_put(&g, "StreetMix", "delight", 1, 900, 8, &t) && ez2_rankgrades_put(&g, "StreetMix", "delight", 1, 700, 6, &t) &&
          ez2_rankgrades_put(&g, "StreetMix", "delight", 0, 900, 3, 0) && ez2_rankgrades_put(&g, "ClubMix", "a song of mine", 1, 900, 11, 0), "four in");
    check(!ez2_rankgrades_put(&g, "streetmix", "DELIGHT", 1, 900, 5, &t) && ez2_rankgrades_of(&g, "StreetMix", "delight", 1, 900) == 8, "the same score keeps its better letter");
    check(!ez2_rankgrades_put(&g, "StreetMix", "delight", 1, 1, 12, &t) && !ez2_rankgrades_put(&g, "", "x", 1, 1, 2, &t), "what is none");
    check(ez2_rankgrades_save(&g, path), "written");
    ez2_rankgrades_free(&g);
    ez2_rankgrades_load(&g, path);
    check(g.n == 4 && ez2_rankgrades_of(&g, "ClubMix", "a song of mine", 1, 900) == 11 && ez2_rankgrades_of(&g, "StreetMix", "delight", 0, 900) == 3 &&
          ez2_rankgrades_of(&g, "StreetMix", "delight", 1, 700) == 6 && ez2_rankgrades_of(&g, "StreetMix", "delight", 1, 701) == 0, "and read");
    t.slots[1].score = 800;
    check(ez2_rankgrades_put(&g, "StreetMix", "delight", 1, 800, 7, &t) && g.n == 4 && ez2_rankgrades_of(&g, "StreetMix", "delight", 1, 700) == 0, "one that left the table goes");
    f = fopen(path, "ab");
    if (f) {
        fprintf(f, "rubbish\nStreetMix 1 5 99 delight\n");
        fclose(f);
    }
    ez2_rankgrades_free(&g);
    ez2_rankgrades_load(&g, path);
    check(g.ok && g.n == 4, "a line that is none is passed over");
    ez2_rankgrades_free(&g);
    remove(path);
    printf("%s\n", failures ? "FAILED" : "all good");
    return failures != 0;
}
