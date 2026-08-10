/* `stage.ini` - the Radio modes' course lists.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The parser half is self-contained; the last block sweeps the shipped files
 * when EZ2_ROOT and EZ2_EXE point at them.
 */
#include "../ez2/stageini.h"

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

static void test_parse(void)
{
    /* The shape of a real file, including the two things about it that are
     * easy to get wrong: DOS line endings, and `_level` in lower case on one
     * course where every other one says `_Level`. */
    static const char kIni[] =
        "\"channel_normal\"=\"5d;11wbu;ghost\"\r\n"
        "\r\n"
        "\"5d\"=\"5lom-dd;5darkness-dd;5lucid-dd;5hyper-dd\"\r\n"
        "\"5d_Level\"=\"16\"\r\n"
        "\r\n"
        "\"11wbu\"=\"techno-wbul;climax-wbul\"\r\n"
        "\"11wbu_level\"=\"31\"\r\n"
        "\"notacourse\"=\"a;b;c\"\r\n";
    ez2_stageini si;
    const ez2_course *c;

    check(ez2_stageini_parse(kIni, sizeof kIni - 1, &si) == EZ2_STAGEINI_OK,
          "a course list parses");
    check(si.count == 3,
          "the channel list decides how many courses there are, and in what "
          "order - it is the menu");

    c = ez2_stageini_find(&si, "5d");
    check(c && c->stage_count == 4, "a course carries its four stages");
    check(c && strcmp(c->stage[0], "5lom-dd") == 0 &&
          strcmp(c->stage[3], "5hyper-dd") == 0, "in file order");
    check(c && c->level == 16, "and the level beside it");
    check(c && strcmp(c->stage[0] + strlen(c->stage[0]) - 3, "-dd") == 0,
          "the course tag stays ON the stage name - it is part of the chart's "
          "filename, and only the song FOLDER drops it");

    c = ez2_stageini_find(&si, "11wbu");
    check(c && c->level == 31,
          "the _Level suffix matches IGNORING CASE - one course in the real "
          "data spells it _level and would otherwise have no level at all");
    check(c && c->stage_count == 2, "a course need not have four stages");

    check(ez2_stageini_find(&si, "5D") != 0,
          "and a course is found ignoring case too");
    check(ez2_stageini_find(&si, "notacourse") == 0,
          "a key that the channel list does not name is NOT a course, however "
          "much it looks like one");

    c = ez2_stageini_find(&si, "ghost");
    check(c && c->stage_count == 0,
          "a listed course with no stages line is present but empty, rather "
          "than dropped - the menu would still show it");

    ez2_stageini_free(&si);
}

/* A COURSE'S LIST IS NOT ALWAYS ITS STAGES. Six of the library's 239 list
 * between 51 and 90 entries where the rest list four: those are POOLS that
 * pickDistinct @0x433cf0 draws eight from at run time. The first version of
 * this parser had a fixed `[8]` and cut the longest from ninety to eight in
 * silence - so this test builds one longer than any fixed cap would be. */
static void test_pool(void)
{
    char big[64 * 100];
    ez2_stageini si;
    const ez2_course *c;
    int i, n = 90;
    size_t at;

    at = (size_t)snprintf(big, sizeof big, "\"channel_normal\"=\"pool\"\n\"pool\"=\"");
    for (i = 0; i < n; i++)
        at += (size_t)snprintf(big + at, sizeof big - at, "%ssong%02d-mu", i ? ";" : "", i);
    at += (size_t)snprintf(big + at, sizeof big - at, "\"\n");

    check(ez2_stageini_parse(big, at, &si) == EZ2_STAGEINI_OK, "a pool parses");
    c = ez2_stageini_find(&si, "pool");
    check(c && c->stage_count == n,
          "and ALL ninety entries survive - the list is sized from the value, "
          "not from a guess about how many a course can have");
    check(c && strcmp(c->stage[n - 1], "song89-mu") == 0,
          "including the last one, which is what a fixed cap would have eaten");
    check(c && EZ2_COURSE_IS_POOL(c, 4),
          "and it is recognisable as a pool rather than a running order");
    ez2_stageini_free(&si);
}

static void test_rejection(void)
{
    /* EVERY mode has a stage.ini; only the Radio ones have courses in it. A
     * normal mode's holds a single ALLSONG key, and saying "no channel list"
     * about that file is a true statement where "this mode has none" is not. */
    static const char kAllSong[] = "\"ALLSONG\"=\"babydance;confete;rave\"\r\n";
    ez2_stageini si;

    check(ez2_stageini_parse(kAllSong, sizeof kAllSong - 1, &si) ==
          EZ2_STAGEINI_ERR_EMPTY,
          "a file with no channel list is refused, not read as one course");
    check(ez2_stageini_parse("", 0, &si) == EZ2_STAGEINI_ERR_EMPTY,
          "and so is an empty one");
    check(ez2_stageini_parse(0, 0, &si) == EZ2_STAGEINI_ERR_ARG,
          "a null text is an argument error rather than a crash");
}

/* The shipped files, and every chart they name. */
static void test_real(void)
{
    static const char *const kRadio[] = {
        "5RadioMix", "RadioMix", "10RadioMix", "14RadioMix"
    };
    const char *root = getenv("EZ2_ROOT"), *exe = getenv("EZ2_EXE");
    size_t m;
    int total_courses = 0, total_ok = 0, total_miss = 0;

    if (!root || !exe) {
        printf("skip: EZ2_ROOT / EZ2_EXE unset - the shipped courses are not "
               "checked\n");
        return;
    }

    for (m = 0; m < sizeof kRadio / sizeof kRadio[0]; m++) {
        ez2_stageini si;
        int rc = ez2_stageini_load(root, kRadio[m], exe, &si), c, k;

        if (rc != EZ2_STAGEINI_OK) {
            check(0, "a Radio mode's course list loaded");
            printf("      %s: %s\n", kRadio[m], ez2_stageini_strerror(rc));
            continue;
        }
        total_courses += si.count;
        for (c = 0; c < si.count; c++)
            for (k = 0; k < si.courses[c].stage_count; k++) {
                char path[2048];
                if (ez2_stage_chart(root, kRadio[m], si.courses[c].stage[k], 1,
                                    path, sizeof path))
                    total_ok++;
                else
                    total_miss++;
            }
        printf("      %-12s %d courses\n", kRadio[m], si.count);
        ez2_stageini_free(&si);
    }

    check(total_courses > 200, "the four Radio modes list their courses");
    check(total_miss == 0,
          "and EVERY stage of every one of them resolves to a chart on disk - "
          "which is what says the folder-and-prefix rule is right");
    printf("      %d courses, %d stage charts, %d missing\n",
           total_courses, total_ok, total_miss);
}

int main(void)
{
    test_parse();
    test_pool();
    test_rejection();
    test_real();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
