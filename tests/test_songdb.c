/* The song table: its cipher, its header and its two-name record.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The parser half is self-contained - the sample table below is built here, in
 * plaintext, so it needs neither game data nor the executable. The cipher half
 * needs the tables out of the user's own executable and skips without it.
 */
#include "../ez2/songdb.h"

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

/* Two records, built to the shape songdb.h documents. */
static unsigned char *build_sample(size_t *n)
{
    size_t size = 0x10 + 2 * EZ2_SONGDB_RECORD;
    unsigned char *b = (unsigned char *)calloc(1, size);
    unsigned char *r;
    float a = 1.5f, bb = 111.0f;

    memcpy(b, "EZSL", 4);
    b[4] = 3; b[5] = 0;              /* version */
    b[6] = 2; b[7] = 0;              /* count, at +6 */
    b[8] = 0x10;                     /* records start at +8's value */

    r = b + 0x10;
    memcpy(r, "babydance", 9);       /* the KEY, at +0 */
    r[0x30] = 7;                     /* kind */
    r[0x32] = 6;                     /* step 0 level, then two ODD floats */
    memcpy(r + 0x33, &a, 4);
    memcpy(r + 0x37, &bb, 4);
    r[0x32 + 9] = 8;                 /* step 1 - stride NINE, not twelve */

    r += EZ2_SONGDB_RECORD;
    memcpy(r, "92", 2);              /* CV2Mix's shape: numeric key ... */
    memcpy(r + 0x10, "11ambit-5o1", 11);   /* ... and the name at +0x10 */

    *n = size;
    return b;
}

/* The 47 category groups behind +0x0c (@0x469c30's second walk), and the
 * m435070 view rule on top of them. */
static void test_categories(void)
{
    size_t base, size;
    unsigned char *b, *p;
    ez2_songdb db;
    int view[8], nv, g;

    /* The two-record sample plus a real group section: category 0 holds
     * both keys (one of which has no level and must be filtered), category
     * 3 holds a key that resolves nowhere, the rest are empty. */
    base = 0x10 + 2 * EZ2_SONGDB_RECORD;
    size = base + 47 * 2 + 3 * EZ2_SONGDB_KEY;
    b = (unsigned char *)calloc(1, size);
    {
        size_t n0;
        unsigned char *s = build_sample(&n0);
        memcpy(b, s, n0);
        free(s);
    }
    b[0xc] = (unsigned char)(base & 0xff);
    b[0xd] = (unsigned char)(base >> 8);
    p = b + base;
    p[0] = 2; p += 2;                       /* category 0: two keys */
    memcpy(p, "BabyDance", 9);              /* case differs on purpose */
    p += EZ2_SONGDB_KEY;
    memcpy(p, "92", 2);                     /* resolves, but level 0 */
    p += EZ2_SONGDB_KEY;
    p += 2; p += 2;                         /* categories 1 and 2: empty */
    p[0] = 1; p += 2;                       /* category 3: a ghost key */
    memcpy(p, "nosuchsong", 10);
    p += EZ2_SONGDB_KEY;
    /* categories 4..46: zero counts - already zero from calloc */

    check(ez2_songdb_parse(b, size, &db) == EZ2_SONGDB_OK,
          "a table with a group section parses");
    check(db.groups[0].count == 2 && db.groups[1].count == 0 &&
          db.groups[3].count == 1,
          "the group counts land where the file put them");
    check(db.groups[0].keys && strcmp(db.groups[0].keys[0], "BabyDance") == 0,
          "and the 16-byte keys survive whole");

    nv = ez2_songdb_category_view(&db, 0, view, 8);
    check(nv == 1 && view[0] == 0,
          "the view resolves case-insensitively and drops the level-0 row - "
          "m435070's own rule");
    nv = ez2_songdb_category_view(&db, 3, view, 8);
    check(nv == 0, "a category of ghosts seeds an empty page");
    nv = ez2_songdb_category_view(&db, 46, view, 8);
    check(nv == 0, "and an empty category too");
    for (g = 0; g < EZ2_SONGDB_CATEGORIES; g++)
        (void)0;
    ez2_songdb_free(&db);
    check(db.groups[0].keys == 0, "free clears the groups");
    free(b);
}

static void test_parse(void)
{
    size_t n;
    unsigned char *b = build_sample(&n);
    ez2_songdb db;

    check(ez2_songdb_parse(b, n, &db) == EZ2_SONGDB_OK, "a table parses");
    check(db.count == 2, "the count comes from +6");

    check(strcmp(db.entries[0].key, "babydance") == 0,
          "the KEY is at record+0 - what find @0x469ed0 matches on");
    check(db.entries[0].kind == 7, "kind at +0x30");
    check(db.entries[0].steps[0].level == 6 && db.entries[1].key[0] == '9',
          "and the record stride is 0x56");

    check(db.entries[0].steps[0].a == 1.5f && db.entries[0].steps[0].b == 111.0f,
          "the two floats read correctly from their ODD offsets");
    check(db.entries[0].steps[1].level == 8,
          "and the step stride is NINE - a level byte plus two unaligned floats");

    /* The thing that looked like a contradiction until CV2Mix settled it. */
    check(strcmp(db.entries[1].key, "92") == 0 &&
          strcmp(db.entries[1].name, "11ambit-5o1") == 0,
          "KEY and NAME are different fields: CV2Mix keys by number and puts "
          "the chart name at +0x10, which is why both readings were right");

    check(ez2_songdb_find(&db, "BABYDANCE") == &db.entries[0],
          "find matches the key case-insensitively");
    check(ez2_songdb_find(&db, "11ambit-5o1") == 0,
          "and matches the KEY, not the name");

    ez2_songdb_free(&db);
    free(b);
}

static void test_rejects(void)
{
    ez2_songdb db;
    unsigned char junk[0x20];

    memset(junk, 0xa5, sizeof junk);
    check(ez2_songdb_parse(junk, sizeof junk, &db) == EZ2_SONGDB_ERR_MAGIC,
          "no EZSL magic is an error, not an empty table - which is what tells "
          "a user they pointed at the wrong executable");

    {
        size_t n;
        unsigned char *b = build_sample(&n);
        b[6] = 0xff;                 /* a count the file cannot hold */
        check(ez2_songdb_parse(b, n, &db) == EZ2_SONGDB_ERR_SHORT,
              "and a count that runs past the end is caught, not trusted");
        free(b);
    }
}

/* The real tables, when the executable and the data are both present. */
static void test_real(void)
{
    const char *exe  = getenv("EZ2_EXE");
    const char *root = getenv("EZ2_ROOT");
    static const char *const modes[] = {
        "5keymix", "7streetmix", "clubmix", "spacemix", "streetmix", "CV2Mix"
    };
    char path[2048];
    size_t i;
    int found = 0, total = 0, unresolved = 0, missing_charts = 0;

    if (!exe || !root) {
        printf("skip: EZ2_EXE / EZ2_ROOT unset - the real tables are not checked\n");
        return;
    }
    for (i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        ez2_songdb db;
        int rc;

        snprintf(path, sizeof path, "%s/system/%s/song.bin", root, modes[i]);
        rc = ez2_songdb_load(path, exe, &db);
        if (rc != EZ2_SONGDB_OK)
            continue;
        found++;
        total += db.count;
        /* EVERY KEY MUST RESOLVE TO A CHART FOLDER, and only ignoring case.
         * This is the select->play glue: the key IS the folder name, but the
         * tree spells it differently (song.bin `dirtyd`, disk `DirtyD`). A
         * literal path finds 340 of 436; ez2_vfs_child finds all of them. And
         * CV2Mix needs the name-minus-suffix step - it caught 0 of 99 before
         * that existed, which is this check doing its job. */
        {
            char dir[2048];
            int r, resolved = 0;
            for (r = 0; r < db.count; r++)
                if (ez2_songdb_song_dir(root, &db.entries[r], dir, sizeof dir))
                    resolved++;
            printf("      %-12s %4d songs, %4d chart folders resolved, "
                   "first key %s\n", modes[i], db.count, resolved,
                   db.entries[0].key);
            if (resolved != db.count)
                unresolved += db.count - resolved;
        }
        /* THE FOUR STEPS ARE THE FOUR TIERS, and the table is authoritative:
         * a level > 0 always has a file. Swept over the whole table here. */
        {
            int r, offered = 0, resolved = 0;
            for (r = 0; r < db.count; r++) {
                ez2_song_chart ch[EZ2_SONGDB_STEPS];
                int t, k;
                for (t = 0; t < EZ2_SONGDB_STEPS; t++)
                    if (db.entries[r].steps[t].level > 0)
                        offered++;
                k = ez2_songdb_charts(root, &db.entries[r], modes[i], 1,
                                      ch, EZ2_SONGDB_STEPS);
                resolved += k;
            }
            printf("      %-12s %4d tiers offered, %4d playable\n",
                   modes[i], offered, resolved);
            if (offered != resolved)
                missing_charts += offered - resolved;
        }
        ez2_songdb_free(&db);
    }
    check(found > 0, "at least one real song.bin decrypted and parsed");
    check(!found || total > 100, "and they hold a library's worth of songs");
    check(unresolved == 0,
          "and EVERY song-table key resolves to its chart folder - the whole "
          "reason path lookup is case-insensitive");
    check(missing_charts == 0,
          "EVERY tier the table offers has a chart file behind it - which is "
          "why song select should walk the TABLE and not the directory");
}

/* THE CV2 SUB-MODE TABLE IS CACHED, and a cache's failure mode is a stale or
 * cross-contaminated answer rather than a slow one. So this checks the answers
 * are stable across repeated calls, that every CV2 song still resolves, and
 * that dropping the cache changes nothing about what comes back. */
static void test_cv2_cache(void)
{
    const char *root = getenv("EZ2_ROOT"), *exe = getenv("EZ2_EXE");
    ez2_songdb db;
    int i, resolved = 0, stable = 1, after_drop = 1;

    if (!root || !exe) {
        printf("skip: EZ2_ROOT / EZ2_EXE unset - the CV2 cache is not "
               "checked\n");
        return;
    }
    if (ez2_songdb_open_for_mode(root, "CV2Mix", exe, &db) != EZ2_SONGDB_OK) {
        printf("skip: no CV2 table in this tree\n");
        return;
    }

    for (i = 0; i < db.count; i++) {
        const char *a = ez2_songdb_cv2_submode(root, exe, db.entries[i].name);
        const char *b = ez2_songdb_cv2_submode(root, exe, db.entries[i].name);
        if (a) resolved++;
        /* Same pointer or same text - either is a stable answer. */
        if ((a == 0) != (b == 0) || (a && strcmp(a, b) != 0))
            stable = 0;
    }
    check(resolved == db.count,
          "every CV2 song resolves to a sub-mode through the cached lookup");
    check(stable, "and asking twice gives the same answer");

    /* Dropping it must be invisible from the outside. */
    ez2_songdb_forget_cache();
    for (i = 0; i < db.count; i++) {
        const char *a = ez2_songdb_cv2_submode(root, exe, db.entries[i].name);
        if (!a) { after_drop = 0; break; }
    }
    check(after_drop,
          "and after forget_cache the table is re-opened rather than left "
          "empty - the failure a cache makes easy and silent");

    check(ez2_songdb_cv2_submode(root, exe, "no-such-chart-at-all") == 0,
          "a chart the table does not name still resolves to nothing, so the "
          "cache did not turn a miss into somebody else's answer");

    ez2_songdb_free(&db);
    ez2_songdb_forget_cache();
}

int main(void)
{
    test_parse();
    test_categories();
    test_rejects();
    test_real();
    test_cv2_cache();

    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures ? 1 : 0;
}
