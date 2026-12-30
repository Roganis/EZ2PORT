/* The reader's search: what it finds, what it says, and what the card's file keeps.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/songsearch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s  %s\n", cond ? "ok  " : "FAIL", what);
    failures += !cond;
}

static ez2_song_entry g_e[6];
static char g_hot[3][EZ2_SONGDB_KEY + 1];

static void song(int i, const char *key, const char *name, int nm, int hd, int shd, int ex, float bpm)
{
    const int l[4] = { nm, hd, shd, ex };
    int t;

    snprintf(g_e[i].key, sizeof g_e[i].key, "%s", key);
    snprintf(g_e[i].name, sizeof g_e[i].name, "%s", name);
    for (t = 0; t < 4; t++) {
        g_e[i].steps[t].level = l[t];
        g_e[i].steps[t].b = l[t] ? bpm : 0.0f;
    }
}

static const char *title(const char *key)
{
    return strcmp(key, "delta") == 0 ? "zeta" : 0;
}

/* The keys' first letters, in the order they are found. */
static const char *found(const ez2_search *s, const ez2_search_in *in)
{
    static char out[8];
    int view[8], n = ez2_search_run(s, in, view, 8), i;

    for (i = 0; i < n; i++)
        out[i] = in->db->entries[view[i]].key[0];
    out[n] = 0;
    return out;
}

static int says(const ez2_search *s, int row, const char *want)
{
    char b[64];

    ez2_search_text(s, row, b, sizeof b);
    if (strcmp(b, want) != 0)
        printf("      \"%s\", not \"%s\"\n", b, want);
    return strcmp(b, want) == 0;
}

int main(void)
{
    static const float bpm[6] = { 0, 0, 0, 0, 174.6f, 0 };
    ez2_skill_book book;
    ez2_skill_play p;
    ez2_search_in in;
    ez2_search s, t;
    ez2_songdb db;
    char line[96];

    memset(&db, 0, sizeof db);
    db.count = 6;
    db.entries = g_e;
    song(0, "alpha", "", 5, 9, 0, 15, 140.0f);
    song(1, "beta", "", 3, 12, 16, 0, 149.99f);
    song(2, "cobra", "", 7, 0, 0, 0, 300.0f);
    song(3, "delta", "", 12, 14, 0, 0, 320.0f);
    song(4, "echo", "'97", 4, 0, 99, 0, 0.0f);          /* added: its row has no tempo */
    song(5, "fox", "", 0, 8, 0, 0, 150.0f);             /* no NM: in no tab */
    strcpy(g_hot[0], "COBRA"), strcpy(g_hot[1], "nobody"), strcpy(g_hot[2], "beta");
    db.groups[EZ2_SONGDB_CAT_HOT].count = 3, db.groups[EZ2_SONGDB_CAT_HOT].keys = g_hot;
    memset(&in, 0, sizeof in);
    in.db = &db, in.mode = EZ2_MODE_STREET, in.bpm = bpm, in.title = title;

    ez2_search_clear(&s);
    check(!ez2_search_any(&s) && strcmp(found(&s, &in), "beacd") == 0, "nothing asked for: every song that has a tab, the easiest first");
    check(says(&s, 0, "ANY") && says(&s, 1, "ANY") && says(&s, 2, "ANY") && says(&s, 3, "ANY") && says(&s, 4, "ANY"), "...and it says so");

    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 11, 13);
    check(ez2_search_any(&s) && strcmp(found(&s, &in), "bd") == 0 && says(&s, 0, "LV 12 - 14"), "levels 12 to 14, by any of a song's charts");
    check(ez2_search_tiers(&s, &in, 3) == 3 && ez2_search_tiers(&s, &in, 1) == 2, "...and which charts they are");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 14, 99);
    check(strcmp(found(&s, &in), "abe") == 0 && says(&s, 0, "LV 15 AND UP"), "from 15 up, one rated 99 too");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 0, 3);
    check(strcmp(found(&s, &in), "be") == 0 && says(&s, 0, "UP TO LV 4"), "up to 4");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 0, 0);
    check(says(&s, 0, "LV 1"), "only 1 is only 1");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 6, 2);
    check(says(&s, 0, "LV 7"), "a range the wrong way round is its first");

    ez2_search_clear(&s);
    ez2_search_set(&s, EZ2_SEARCH_BPM, 9, 12);
    check(strcmp(found(&s, &in), "be") == 0 && says(&s, 1, "150 - 180"), "150 to 180: 149.99 is 150, and an added song has its chart's");
    ez2_search_set(&s, EZ2_SEARCH_BPM, 9, 24);
    check(strcmp(found(&s, &in), "becd") == 0 && says(&s, 1, "150 AND UP"), "150 and up, past the last place too");
    in.bpm = 0;
    check(strcmp(found(&s, &in), "bcd") == 0, "...which it is not found by while that is not known");
    in.bpm = bpm;

    ez2_search_clear(&s);
    ez2_search_step(&s, EZ2_SEARCH_FROM, 1);
    check(strcmp(found(&s, &in), "bc") == 0 && says(&s, 2, "HOT"), "the rank's HOT songs, whatever case the list has them in");
    ez2_search_step(&s, EZ2_SEARCH_FROM, 1);
    check(strcmp(found(&s, &in), "ead") == 0 && says(&s, 2, "OTHERS"), "...and its others, the added ones with them");
    ez2_search_print(&s, line, sizeof line);
    check(ez2_search_parse(&t, line) && ez2_search_same(&s, &t), "the file's line is read back");
    ez2_search_step(&s, EZ2_SEARCH_FROM, 1);
    check(says(&s, 2, "ANY"), "...and round to any");

    ez2_search_clear(&s);
    ez2_search_step(&s, EZ2_SEARCH_TITLE, -1);
    check(strcmp(found(&s, &in), "e") == 0 && says(&s, 3, "0-9, OTHER"), "titles that begin with no letter");
    ez2_search_step(&s, EZ2_SEARCH_TITLE, -1);
    check(strcmp(found(&s, &in), "d") == 0 && says(&s, 3, "Z"), "...with Z, by the title and not the key");
    ez2_search_step(&s, EZ2_SEARCH_TITLE, 1);
    ez2_search_step(&s, EZ2_SEARCH_TITLE, 1);
    ez2_search_step(&s, EZ2_SEARCH_TITLE, 1);
    check(strcmp(found(&s, &in), "a") == 0 && says(&s, 3, "A"), "...and round to A");

    ez2_skill_init(&book);
    memset(&p, 0, sizeof p);
    p.mode = EZ2_MODE_STREET, p.chart = 1;
    strcpy(p.key, "alpha"), p.tier = 0, p.ach = 9500, p.grade = 11, ez2_skill_put(&book, &p);
    strcpy(p.key, "beta"), p.tier = 1, p.ach = 8600, p.grade = 0, ez2_skill_put(&book, &p);        /* from before the ranks */
    strcpy(p.key, "cobra"), p.tier = 0, p.ach = 7000, p.grade = 5, ez2_skill_put(&book, &p);
    p.mode = EZ2_MODE_CLUB, strcpy(p.key, "delta"), ez2_skill_put(&book, &p);
    in.book = &book;
    ez2_search_clear(&s);
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, 1);
    check(strcmp(found(&s, &in), "bead") == 0 && says(&s, 4, "NOT CLEARED"), "songs with a chart not cleared, in this mode");
    check(ez2_search_tiers(&s, &in, 0) == (2 | 8), "...and which ones those are");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 11, 11);
    check(strcmp(found(&s, &in), "d") == 0, "...of level 12: the chart of that level is the one asked about");
    ez2_search_set(&s, EZ2_SEARCH_LEVEL, 0, 99);
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, 1);
    check(strcmp(found(&s, &in), "acb") == 0 && says(&s, 4, "CLEARED"), "cleared");
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, 1);
    check(strcmp(found(&s, &in), "cb") == 0 && says(&s, 4, "BELOW S"), "cleared under S, an old card's by what it was worth");
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, 1);
    check(strcmp(found(&s, &in), "c") == 0 && says(&s, 4, "BELOW A"), "...under A");
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, 1);
    check(strcmp(found(&s, &in), "a") == 0 && says(&s, 4, "RANK S4"), "one rank");
    s.plays = 1;
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, -1);
    ez2_search_step(&s, EZ2_SEARCH_PLAYS, -1);
    check(says(&s, 4, "RANK F"), "and round to the last");
    in.mode = EZ2_MODE_CATCH;
    check(strcmp(found(&s, &in), "beacd") == 0, "a mode whose plays are not kept is not asked about them");
    check(!ez2_search_parse(&t, "1 2 x") && !ez2_search_any(&t) && ez2_search_parse(&t, "-4 900 3 2 77 -1 9") && says(&t, 0, "ANY") &&
          says(&t, 1, "90") && t.title == 0 && t.plays == 0 && t.from == 0, "a spoilt line does no harm");
    ez2_skill_free(&book);
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures != 0;
}
