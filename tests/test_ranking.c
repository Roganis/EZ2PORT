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

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

/* 0 if the directory exists afterwards, whoever made it. */
static int ez2_test_mkdir(const char *path)
{
#ifdef _WIN32
    if (_mkdir(path) == 0)
        return 0;
#else
    if (mkdir(path, 0777) == 0)
        return 0;
#endif
    {   /* Already there is success; anything else is not. */
        FILE *probe;
        char f[1024];
        snprintf(f, sizeof f, "%s/.probe", path);
        probe = fopen(f, "wb");
        if (probe == 0)
            return -1;
        fclose(probe);
        remove(f);
        return 0;
    }
}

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

/* Build a table from five name/score pairs, names as the file holds them. */
static void table(ez2_ranking *r, const char *const n[5], const int sc[5])
{
    int i;

    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        snprintf(r->slots[i].name, sizeof r->slots[i].name, "%s", n[i]);
        r->slots[i].score = sc[i];
    }
}

/* RankingDirector::m456b20 @0x456b20 (src/rankinginsert.cpp): the write keeps
 * ONE ROW PER NAME. Its `at`/`already` walk compares the entered name with
 * every row, eight bytes as stored. */
static void test_one_row_per_name(void)
{
    ez2_ranking r;
    int place;

    {   /* already ranked at or above: nothing moves */
        static const char *const n[5] = { "ROGA", "A", "B", "C", "D" };
        static const int sc[5] = { 900, 800, 700, 600, 500 };

        table(&r, n, sc);
        place = ez2_ranking_merge(&r, "ROGA", 650);
        check(place == -1 && r.slots[3].score == 600 &&
              strcmp(r.slots[3].name, "C") == 0 && r.slots[4].score == 500,
              "a name already ranked ABOVE the new score blocks the insert "
              "(`already = 1`) - 650 does not push C and D down");
        place = ez2_ranking_merge(&r, "ROGA", 900);
        check(place == -1, "and so does an EQUAL score (`scores[i] < sc` "
              "is strict)");
    }
    {   /* ranked below: its own row is the floor, nobody else drops out */
        static const char *const n[5] = { "A", "B", "C", "ROGA", "D" };
        static const int sc[5] = { 1000, 900, 800, 700, 600 };

        table(&r, n, sc);
        place = ez2_ranking_merge(&r, "ROGA", 950);
        check(place == 1, "a better score by a ranked name places normally");
        check(strcmp(r.slots[1].name, "ROGA") == 0 && r.slots[1].score == 950 &&
              strcmp(r.slots[2].name, "B") == 0 &&
              strcmp(r.slots[3].name, "C") == 0 &&
              strcmp(r.slots[4].name, "D") == 0 && r.slots[4].score == 600,
              "and REPLACES its old row: the shift stops at ROGA's 700 (`at`), "
              "so D keeps fifth place instead of being evicted");
    }
    {   /* the file's names are space padded; the entry's are not */
        static const char *const n[5] = { "A", "ROGA    ", "B", "C", "D" };
        static const int sc[5] = { 1000, 900, 800, 700, 600 };

        table(&r, n, sc);
        place = ez2_ranking_merge(&r, "ROGA", 850);
        check(place == -1,
              "the compare is the stored eight bytes: \"ROGA    \" from the "
              "file is the same name as \"ROGA\" typed in");
    }
    {   /* a new name: the plain insert */
        static const char *const n[5] = { "A", "B", "C", "D", "E" };
        static const int sc[5] = { 500, 400, 300, 200, 100 };

        table(&r, n, sc);
        place = ez2_ranking_merge(&r, "NEW", 300);
        check(place == 3 && strcmp(r.slots[3].name, "NEW") == 0 &&
              strcmp(r.slots[4].name, "D") == 0,
              "a new name ties BELOW an equal score and pushes the bottom row "
              "off, as ez2_ranking_insert always did");
    }
}

static void test_sort(void)
{
    ez2_ranking r;
    int i;

    ez2_ranking_defaults(&r);
    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        r.slots[i].score = 100 + i * 100;          /* 100 200 300 400 500 */
        r.slots[i].name[0] = (char)('A' + i);
    }
    ez2_ranking_sort(&r);
    check(r.slots[0].score == 500 && r.slots[4].score == 100,
          "sorting a table puts the biggest score first");
    check(r.slots[0].name[0] == 'E' && r.slots[4].name[0] == 'A',
          "and the names travel with their scores");

    /* Stability is not a preference here - the original's swap is guarded by
     * a strict `<` (@0x4507a8), so equal scores never trade places. */
    ez2_ranking_defaults(&r);
    for (i = 0; i < EZ2_RANK_SLOTS; i++) {
        r.slots[i].score = 300;
        r.slots[i].name[0] = (char)('A' + i);
    }
    ez2_ranking_sort(&r);
    check(r.slots[0].name[0] == 'A' && r.slots[4].name[0] == 'E',
          "an all-tie table comes back untouched: the sort is stable");
}

/* A throwaway `<dir>/sound/` so save and submit can be exercised with no game
 * data. Returns the root, or 0 if the directories could not be made. */
static const char *scratch_root(void)
{
    static char root[512];

    snprintf(root, sizeof root, "test_ranking_tmp");
    if (ez2_test_mkdir(root) != 0)
        return 0;
    {
        char sound[600];
        snprintf(sound, sizeof sound, "%s/sound", root);
        if (ez2_test_mkdir(sound) != 0)
            return 0;
    }
    return root;
}

static void test_roundtrip(void)
{
    const char *root = scratch_root();
    ez2_ranking r;
    char path[1024];
    int place;

    if (root == 0) {
        check(0, "a scratch directory could be created");
        return;
    }

    check(ez2_ranking_path(root, "5keyMix", "portsong", 2, path, sizeof path) &&
          strstr(path, "rank_5keyMix_portsong-shd.bin") != 0,
          "the path of a file that does not exist yet is still buildable");
    remove(path);

    check(ez2_ranking_load(root, "5keyMix", "portsong", 2, &r) ==
          EZ2_RANKING_ABSENT,
          "an unplayed chart reads as absent, with the defaults filled in");

    place = ez2_ranking_submit(root, "5keyMix", "portsong", 2, "PORTER", 12345,
                               &r);
    check(place == 0, "the first score on a chart takes the top slot");
    check(r.slots[0].score == 12345 && strncmp(r.slots[0].name, "PORTER", 6) == 0,
          "and the table it returns already has it in");

    check(ez2_ranking_load(root, "5keyMix", "portsong", 2, &r) == EZ2_RANKING_OK &&
          r.slots[0].score == 12345 && r.slots[1].score == 0 &&
          strcmp(r.slots[1].name, "EZ2AC_FN") == 0,
          "it reached the disk, and the four defaults below it survived");

    place = ez2_ranking_submit(root, "5keyMix", "portsong", 2, "SECOND", 12345,
                               &r);
    check(place == 1, "matching the top score places second, never first");

    place = ez2_ranking_submit(root, "5keyMix", "portsong", 2, "NOBODY", 0, &r);
    check(place == -1,
          "a zero score cannot beat the zeroed defaults, so nothing is written");
    check(r.slots[2].score == 0 && strcmp(r.slots[2].name, "EZ2AC_FN") == 0,
          "and the table is unchanged");

    place = ez2_ranking_submit(root, "5keyMix", "portsong", 2, "PORTER", 20000,
                               &r);
    check(place == 0 &&
          ez2_ranking_load(root, "5keyMix", "portsong", 2, &r) == EZ2_RANKING_OK &&
          r.slots[0].score == 20000 && strncmp(r.slots[1].name, "SECOND", 6) == 0 &&
          r.slots[2].score == 0,
          "a ranked name beating itself is REWRITTEN, not duplicated: PORTER "
          "12345 is gone from the disk, SECOND stays second and the third row "
          "is still a default (m456b20's shift floor)");

    remove(path);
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

/* The mode-wide table's four path spellings (RankingDirector's ctor
 * @0x457a90): plain, _battle, _<channel>, _<channel>_battle. One synthetic
 * 1188-byte file per spelling, each with a distinct first score, so a wrong
 * leaf reads as the wrong number rather than as ABSENT. */
static void test_mode_ranking_variants(void)
{
    const char *root = scratch_root();
    ez2_mode_ranking mr;
    char dir[600], path[1024];
    static const struct {
        const char *leaf;
        const char *channel;
        int battle;
        int score;
    } v[4] = {
        { "ranking_5keyMix.bin",               0,         0, 111 },
        { "ranking_5keyMix_battle.bin",        0,         1, 222 },
        { "ranking_5keyMix_random.bin",        "random",  0, 333 },
        { "ranking_5keyMix_random_battle.bin", "random",  1, 444 },
    };
    int i;

    if (root == 0) {
        check(0, "a scratch directory could be created");
        return;
    }
    snprintf(dir, sizeof dir, "%s/system", root);
    if (ez2_test_mkdir(dir) != 0) { check(0, "mkdir system"); return; }
    snprintf(dir, sizeof dir, "%s/system/ranking", root);
    if (ez2_test_mkdir(dir) != 0) { check(0, "mkdir system/ranking"); return; }

    for (i = 0; i < 4; i++) {
        unsigned char raw[EZ2_MODERANK_BYTES];
        FILE *f;

        memset(raw, 0, sizeof raw);
        memcpy(raw, "PORTNAME", 8);            /* name slot 0, stride 50 */
        raw[792] = (unsigned char)(v[i].score & 0xff);        /* score 0, */
        raw[793] = (unsigned char)((v[i].score >> 8) & 0xff); /* LE dword */
        snprintf(path, sizeof path, "%s/system/ranking/%s", root, v[i].leaf);
        f = fopen(path, "wb");
        if (f == 0) { check(0, "write a variant file"); return; }
        fwrite(raw, 1, sizeof raw, f);
        fclose(f);
    }

    for (i = 0; i < 4; i++) {
        int rc = ez2_mode_ranking_load(root, "5keyMix", v[i].channel,
                                       v[i].battle, &mr);
        check(rc == EZ2_RANKING_OK && mr.score[0] == v[i].score &&
              memcmp(mr.name[0], "PORTNAME", 8) == 0,
              "each spelling resolves to its own file");
    }

    check(ez2_mode_ranking_load(root, "5keyMix", "nochannel", 0, &mr) ==
              EZ2_RANKING_ABSENT &&
          mr.score[0] == 0 &&
          memcmp(mr.name[0], EZ2_RANK_DEFAULT_NAME, 8) == 0,
          "an absent channel table comes back as the seeded defaults");
}

/* A course's board: the total goes in by strictly less, one row a name, in the
 * layout the game itself writes at a course's end - names eight bytes apart,
 * where the file it creates has them fifty apart. */
static void test_course_board(void)
{
    const char *root = scratch_root();
    unsigned char raw[EZ2_MODERANK_BYTES];
    ez2_mode_ranking mr;
    char dir[600], path[1024], bad[1040];
    FILE *f;
    int i;

    if (root == 0) { check(0, "a scratch directory could be created"); return; }
    snprintf(dir, sizeof dir, "%s/system/ranking", root);
    ez2_test_mkdir(dir);
    snprintf(path, sizeof path, "%s/ranking_5RadioMix_9game.bin", dir);
    snprintf(bad, sizeof bad, "%s.bad", path);
    remove(path);
    remove(bad);

    /* the board as the game creates it: fifty apart, all zero */
    memset(raw, 0, sizeof raw);
    for (i = 0; i < EZ2_MODERANK_NAMED; i++)
        memcpy(raw + i * 50, EZ2_RANK_DEFAULT_NAME, 8);
    f = fopen(path, "wb");
    if (f == 0) { check(0, "write a course board"); return; }
    fwrite(raw, 1, sizeof raw, f);
    fclose(f);

    check(ez2_mode_ranking_submit(root, "5RadioMix", "9game", "ANN", 500) == 0,
          "the first total takes the first row");
    check(ez2_mode_ranking_submit(root, "5RadioMix", "9game", "BOB", 700) == 0 &&
              ez2_mode_ranking_submit(root, "5RadioMix", "9game", "CAT", 500) == 2,
          "a better one goes above, an equal one below");
    check(ez2_mode_ranking_load(root, "5RadioMix", "9game", 0, &mr) == EZ2_RANKING_OK &&
              memcmp(mr.name[0], "BOB     ", 8) == 0 && mr.score[0] == 700 &&
              memcmp(mr.name[1], "ANN     ", 8) == 0 && mr.score[1] == 500 &&
              memcmp(mr.name[2], "CAT     ", 8) == 0 && mr.score[2] == 500 &&
              memcmp(mr.name[98], "EZ2AC_FN", 8) == 0 && mr.score[98] == 0,
          "and every name reads back");
    f = fopen(path, "rb");
    check(f && fread(raw, 1, sizeof raw, f) == sizeof raw && fgetc(f) == EOF &&
              memcmp(raw, "BOB     ANN     CAT     EZ2AC_FN", 32) == 0 &&
              raw[792] == (700 & 0xff) && raw[793] == (700 >> 8),
          "names eight bytes apart, the scores at 792");
    if (f) fclose(f);

    check(ez2_mode_ranking_submit(root, "5RadioMix", "9game", "BOB", 700) == -1 &&
              ez2_mode_ranking_submit(root, "5RadioMix", "9game", "ANN", 400) == -1,
          "a name's own lesser total changes nothing");
    check(ez2_mode_ranking_submit(root, "5RadioMix", "9game", "CAT", 900) == 0 &&
              ez2_mode_ranking_load(root, "5RadioMix", "9game", 0, &mr) == EZ2_RANKING_OK &&
              mr.score[0] == 900 && mr.score[1] == 700 && mr.score[2] == 500 &&
              mr.score[3] == 0 && memcmp(mr.name[2], "ANN     ", 8) == 0,
          "a better one moves its row up, and there is one row a name");

    for (i = 0; i < EZ2_MODERANK_SLOTS; i++)
        mr.score[i] = 1000;
    check(ez2_mode_ranking_place(&mr, 1000) == EZ2_MODERANK_SLOTS &&
              ez2_mode_ranking_place(&mr, 1001) == 0,
          "a full board of better totals has no place");

    f = fopen(path, "wb");
    if (f) { fputs("short", f); fclose(f); }
    check(ez2_mode_ranking_submit(root, "5RadioMix", "9game", "ANN", 5) == 0 &&
              (f = fopen(bad, "rb")) != 0,
          "a damaged board is kept aside and a new one begins");
    if (f) fclose(f);
    remove(path);
    remove(bad);
}

/* The secret-table flag: hidden code 0 on mode select swaps every per-chart
 * path to e_rank_ (@0x44c690 -> g_1b2eb70; the same 60-byte record). */
static void test_alt_tables(void)
{
    const char *root = scratch_root();
    char path[1024];

    if (root == 0) {
        check(0, "a scratch directory could be created");
        return;
    }
    check(ez2_ranking_get_alt() == 0, "the flag starts down");
    check(ez2_ranking_path(root, "5keyMix", "portsong", 0, path, sizeof path) &&
              strstr(path, "rank_5keyMix_portsong.bin") != 0 &&
              strstr(path, "e_rank") == 0,
          "down, the path is the normal table");
    ez2_ranking_set_alt(1);
    check(ez2_ranking_path(root, "5keyMix", "portsong", 0, path, sizeof path) &&
              strstr(path, "e_rank_5keyMix_portsong.bin") != 0,
          "up, every per-chart path builds e_rank_");
    {
        ez2_ranking r;
        char plain[1024];
        int place;

        ez2_ranking_set_alt(0);
        ez2_ranking_path(root, "5keyMix", "altsong", 0, plain, sizeof plain);
        remove(plain);
        ez2_ranking_set_alt(1);
        remove(path);
        ez2_ranking_path(root, "5keyMix", "altsong", 0, path, sizeof path);
        remove(path);
        place = ez2_ranking_submit(root, "5keyMix", "altsong", 0, "SECRET",
                                   777, &r);
        {
            FILE *f = fopen(path, "rb");
            FILE *g = fopen(plain, "rb");

            check(place == 0 && f == 0 && g != 0,
                  "but the WRITE is the plain rank_ table even with it up - "
                  "m456b20 only ever pushes 0x491c68 (the port wrote e_rank_)");
            if (f) fclose(f);
            if (g) fclose(g);
        }
        check(ez2_ranking_get_alt() == 1, "and the flag is left as it was");
        remove(plain);
        remove(path);
    }
    ez2_ranking_set_alt(0);
    check(ez2_ranking_get_alt() == 0, "and it clears the way the title does");
}

int main(void)
{
    test_shape();
    test_placing();
    test_sort();
    test_one_row_per_name();
    test_roundtrip();
    test_alt_tables();
    test_real();
    test_mode_ranking_variants();
    test_course_board();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
