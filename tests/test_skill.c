/* The rank: what a play is worth, which ones count, and what happens to them when
 * a song is rated anew or changed.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "../ez2/skill.h"
#include "../ez2/cardprofile.h"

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

static ez2_skill_play play(const char *key, int tier, int ach, uint64_t chart)
{
    ez2_skill_play p;

    memset(&p, 0, sizeof p);
    p.mode = EZ2_MODE_STREET;
    p.tier = tier;
    p.ach = ach;
    p.chart = chart;
    p.stamp = 7;
    snprintf(p.key, sizeof p.key, "%s", key);
    return p;
}

static char g_keys[64][EZ2_SONGDB_KEY + 1];
static ez2_song_entry g_songs[100];

/* sixty of the game's songs of level 10, and `added` of another level */
static void table(ez2_songdb *db, int added, int level)
{
    int i;

    memset(db, 0, sizeof *db);
    memset(g_songs, 0, sizeof g_songs);
    for (i = 0; i < 60 + added; i++) {
        snprintf(g_songs[i].key, sizeof g_songs[i].key, i < 60 ? "song%d" : "bms%d", i);
        g_songs[i].steps[0].level = 6;
        g_songs[i].steps[1].level = i < 60 ? 10 : level;
        g_songs[i].bms = i >= 60;
        if (i < 60)
            strcpy(g_keys[i], g_songs[i].key);
    }
    db->entries = g_songs;
    db->count = 60 + added;
    db->groups[EZ2_SONGDB_CAT_ALL].keys = g_keys;
    db->groups[EZ2_SONGDB_CAT_ALL].count = 60;
}

static void test_sum(void)
{
    ez2_skill_book b;
    ez2_skill_rank r;
    ez2_skill_play p;
    ez2_songdb db;
    char key[EZ2_SONGDB_KEY + 1];
    int i;

    ez2_skill_init(&b);
    check(ez2_skill_ach(100.0, 500, 500) == 10000 && ez2_skill_ach(90.0, 250, 500) == 8600 && ez2_skill_ach(0.0, 0, 0) == 0,
          "the achievement: nine tenths the rate, one the combo");
    check(ez2_skill_points(12, 9000) == 1080 && ez2_skill_points(15, 7500) == 1125 && ez2_skill_points(21, 10000) == 2100,
          "level x 10 x achievement, in tenths");
    check(!ez2_skill_points(99, 10000) && !ez2_skill_points(0, 10000), "a level that is no rating is worth nothing");

    table(&db, 0, 0);
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(!r.pts && !r.n && r.max == 25000 && r.of[0] == 25000 && !r.of[1], "nothing played, no BMS song: CLASSIC alone is asked for");
    table(&db, 3, 8);
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.max == 25000 + 3 * 800, "three BMS songs: what those can give");
    table(&db, 30, 8);
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.of[1] == 25 * 800, "thirty: the best 25");
    table(&db, 30, 20);
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.of[1] == r.of[0] && r.max == 50000, "harder ones than the game has ask for no more than CLASSIC does");

    for (i = 0; i < 90; i++) {
        snprintf(key, sizeof key, i < 60 ? "song%d" : "bms%d", i);
        p = play(key, 1, 5000 + 10 * i, 1);
        ez2_skill_put(&b, &p);
    }
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.n == 50 && r.classic == 25 && r.row[0].classic && strcmp(r.row[0].key, "song59") == 0 && strcmp(r.row[24].key, "song35") == 0 &&
          !r.row[25].classic && strcmp(r.row[25].key, "bms89") == 0 && strcmp(r.row[49].key, "bms65") == 0,
          "the best 25 of CLASSIC and the best 25 of BMS");
    check(r.pts == r.half[0] + r.half[1] && r.half[0] == 25 * 547 && r.half[1] > r.half[0], "...and what each is worth");
    i = r.pts;
    p = play("song59", 0, 10000, 2);
    ez2_skill_put(&b, &p);
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.pts == i + 600 - 559 && r.n == 50, "a song counts once, by its best chart");
    p = play("song59", 1, 3000, 1);
    check(!ez2_skill_put(&b, &p), "a worse play changes nothing");

    i = r.pts;
    g_songs[89].steps[1].level = 10;
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.pts == i - 1178 + 1128 && strcmp(r.row[49].key, "bms64") == 0 && b.p[89].ach == 5890,
          "rated anew: the same score is worth its new level, and another is of the best 25");
    g_songs[89].steps[1].level = 99;
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.pts == i - 1178 + 1128 && b.n == 91, "not rated: it waits, its score kept");
    p = play("bms89", 1, 4000, 6);
    check(ez2_skill_put(&b, &p) && b.n == 91 && b.p[89].ach == 4000, "on a changed chart a lower play takes the old one's place");
    g_songs[59].bms = 0;
    g_songs[60].bms = 0;                /* an omnimix one: the game's list does not have it */
    g_songs[60].steps[1].level = 21;
    ez2_skill_work_out(&b, EZ2_MODE_STREET, &db, &r);
    check(r.of[0] == 25000 && r.row[0].classic && strcmp(r.row[0].key, "bms60") == 0,
          "an added song of another EZ2 is CLASSIC, and asks nothing of who has not got it");
    ez2_skill_work_out(&b, EZ2_MODE_RUBY, &db, &r);
    check(!r.pts, "each mode has its own");
    ez2_skill_free(&b);
}

static void test_chart(void)
{
    static ez2_track t[64];
    ez2_note n[2], bpm;
    ez2_song_ini ini;
    ez2_chart c;
    uint64_t was;

    memset(t, 0, sizeof t);
    memset(&c, 0, sizeof c);
    memset(n, 0, sizeof n);
    memset(&bpm, 0, sizeof bpm);
    c.ticks_per_measure = 192;
    c.bpm = 140.0f;
    c.track_count = 64;
    c.tracks = t;
    n[0].type = n[1].type = 1;
    n[1].tick = 48;
    t[3].notes = n;
    t[3].note_count = 2;
    bpm.type = 3;
    bpm.bpm = 150.0f;
    ez2_song_ini_defaults(&ini);
    was = ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini);
    ini.level = 17;
    n[0].key_index = 9;
    n[0].velocity = 3;
    t[40].notes = n;
    t[40].note_count = 2;
    check(was && ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) == was, "a level, a sound or the music is not the chart");
    n[1].tick = 49;
    check(ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) != was, "a note that moved is");
    n[1].tick = 48;
    n[1].length = 30;
    check(ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) != was, "...one that is held");
    n[1].length = 0;
    t[3].note_count = 0;
    t[4].notes = n;
    t[4].note_count = 2;
    check(ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) != was, "...notes on another key");
    t[3].note_count = 2;
    t[4].note_count = 0;
    t[0].notes = &bpm;
    t[0].note_count = 1;
    check(ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) != was, "...the tempo");
    t[0].note_count = 0;
    ini.kool_ticks++;
    check(ez2_skill_chart(&c, EZ2_MODE_5KEY, &ini) != was, "...and the timing windows");
}

static void test_file(const char *path)
{
    ez2_skill_book a, b;
    ez2_skill_play p = play("sixteen letters!", 3, 9876, UINT64_C(0xfedcba9876543210));

    remove(path);
    check(ez2_skill_load(path, &a) && !a.n && a.mode < 0, "no file: an empty book");
    p.grade = 11;
    ez2_skill_put(&a, &p);
    p = play("two words", 0, 1, 1);
    ez2_skill_put(&a, &p);
    p.grade = 3;
    check(ez2_skill_put(&a, &p) && a.p[1].ach == 1, "a play no better but for its rank: the rank is kept");
    p.grade = 2;
    p.ach = 5;
    check(ez2_skill_put(&a, &p) && a.p[1].ach == 5 && a.p[1].grade == 3 && !ez2_skill_put(&a, &p), "a better one with a lower rank does not lower it");
    p.ach = 1;
    p.score = 150000;
    check(ez2_skill_put(&a, &p) && a.p[1].ach == 5 && a.p[1].score == 150000, "a better score with a lower rate: the score is kept");
    p.score = 149999;
    check(!ez2_skill_put(&a, &p) && a.p[1].score == 150000, "...and no lower one");
    p = play("fruit", 1, 0, 1);
    p.mode = EZ2_MODE_CATCH;
    p.score = 7;
    check(ez2_skill_kept(EZ2_MODE_CATCH) && !ez2_skill_mode(EZ2_MODE_CATCH) && ez2_skill_put(&a, &p), "EZ2CATCH's are kept and have no rank");
    check(ez2_skill_lost(&a, EZ2_MODE_STREET, "a hard one", 2) && !ez2_skill_lost(&a, EZ2_MODE_STREET, "A HARD ONE", 2) && a.nfail == 1, "a stage lost is kept once");
    check(!ez2_skill_lost(&a, EZ2_MODE_CATCH, "fruit", 1), "...and not of a chart that was cleared");
    a.p[1].all = 1;
    a.mode = EZ2_MODE_STREET;
    a.pts[EZ2_MODE_STREET] = 1234;
    a.max[EZ2_MODE_STREET] = 81900;
    check(ez2_skill_save(path, &a) && ez2_skill_load(path, &b), "saved and read");
    check(b.n == 3 && !memcmp(a.p, b.p, 3 * sizeof *a.p) && b.mode == a.mode && !memcmp(a.pts, b.pts, sizeof a.pts) &&
          !memcmp(a.max, b.max, sizeof a.max), "...the same");
    check(b.nfail == 1 && b.fail[0].tier == 2 && b.fail[0].mode == EZ2_MODE_STREET && strcmp(b.fail[0].key, "a hard one") == 0, "the lost one too");
    p = play("a hard one", 2, 10, 1);
    ez2_skill_put(&b, &p);
    check(ez2_skill_save(path, &b), "cleared since");
    ez2_skill_free(&a);
    check(ez2_skill_load(path, &a) && !a.nfail && a.n == 4 && a.p[1].all, "...it is no longer lost");
    check(ez2_skill_find(&b, EZ2_MODE_CATCH, "FRUIT", 1) == &b.p[2] && !ez2_skill_find(&b, EZ2_MODE_CATCH, "fruit", 0) &&
          !ez2_skill_find(&b, EZ2_MODE_STREET, "fruit", 1), "a chart's play is found");
    ez2_skill_free(&a);
    ez2_skill_free(&b);
    remove(path);
}

static void test_colours(void)
{
    char out[EZ2_CARD_LINE + 1];
    ez2_card_event e;
    ez2_skill_row r;
    int pct, next;

    check(ez2_skill_tier(0, 81900, &pct, &next) == 0 && pct == 0 && next == 8190, "white, and what is missing to the next");
    check(ez2_skill_tier(8189, 81900, 0, 0) == 0 && ez2_skill_tier(8190, 81900, 0, 0) == 1, "orange from a tenth");
    check(ez2_skill_tier(65520, 81900, 0, 0) == 9 && ez2_skill_tier(69615, 81900, &pct, &next) == 10 && pct == 100 && !next,
          "gold from 80 percent, rainbow from 85");
    check(ez2_skill_tier(5, 0, 0, 0) == 0, "a mode without songs has none");
    check(ez2_card_msg_rank(out, sizeof out, EZ2_MODE_STREET, 8190, 81900, 25, 50, 20) > 0 &&
          strcmp(out, "{\"cmd\":\"rank\",\"mode\":\"StreetMix\",\"pts\":8190,\"tier\":1,\"pct\":0,\"next\":8190,\"plus\":25,\"rows\":50,\"hot\":20}\n") == 0,
          "a reader is told the rank");
    memset(&r, 0, sizeof r);
    r.classic = 1; r.tier = 3; r.level = 15; r.ach = 9012; r.pts = 1351;
    check(ez2_card_msg_rank_row(out, sizeof out, 49, &r, "A \"quoted\" title") > 0 && strstr(out, "\"at\":49") && strstr(out, "\\\"quoted"),
          "...and a song of it");
    check(ez2_card_event_parse("{\"ev\":\"rank\",\"at\":8}", &e) && e.what == EZ2_CARD_RANK && e.at == 8 &&
          ez2_card_event_parse("{\"ev\":\"rank\",\"at\":800}", &e) && !e.at, "it asks for more");
}

int main(int argc, char **argv)
{
    test_sum();
    test_chart();
    test_file(argc > 1 ? argv[1] : "test_skill.tmp");
    test_colours();
    printf("%s\n", failures ? "FAILED" : "PASSED");
    return failures != 0;
}
