/* THE RANK - what a card's best plays are worth together.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PORT'S OWN, after GITADORA's skill (the owner, 2026-12-26); the original
 * has nothing like it. The card reader shows it, and the result screen what the song
 * brought (tools/ez2play/rankbar.c); without a card the game's screens are its own.
 *
 *   a play's worth    level x 10 x achievement: up to 210 points
 *   the achievement   nine tenths the rate the result shows, one the longest combo
 *   the rank          CLASSIC and BMS: the best 25 of EZ2's own songs and the best
 *                     25 of the added ones, each by its best chart, in one key mode.
 *                     An added song that says which EZ2 it is from is CLASSIC
 *   its colour        the share of what could be had at most: the mode's own charts
 *                     for CLASSIC, and for BMS the added ones, place by place no more
 *                     than CLASSIC's. So the 26th BMS song, or a harder one than the
 *                     game has, asks nothing more of anybody
 *
 * WHAT IS KEPT is the achievement and WHAT THE CHART WAS (its notes, its tempo and
 * its timing windows, as a number), never the level. So a song that is rated anew
 * is worth its new level with every score as it was, and a chart that is CHANGED
 * takes its old scores out of the rank, for everybody: who plays it later is not
 * measured against another chart. */
#ifndef EZ2_SKILL_H
#define EZ2_SKILL_H

#include <stddef.h>
#include <stdint.h>

#include "chart.h"
#include "mode.h"
#include "songdb.h"
#include "songini.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SKILL_LEVEL_MAX 21      /* the game's highest; past it ("99") is no rating: worth nothing yet */
#define EZ2_SKILL_HALF      25      /* songs of each kind */
#define EZ2_SKILL_TIERS     11      /* white, orange, yellow, green, blue, purple, red, bronze, silver, gold, rainbow */

typedef struct ez2_skill_play {
    int      mode, tier;
    int      ach;                   /* 0..10000 */
    int      grade;                 /* the best rank its result had, 1 = F .. 11 = S4; 0 = from before it was kept */
    int      score;                 /* the best score, whichever play had it; 0 = from before it was kept */
    int      all;                   /* one of them was an ALL COMBO */
    uint64_t chart;                 /* ez2_skill_chart */
    uint64_t stamp;                 /* its files' sizes and dates when that was worked out */
    char     key[EZ2_SONGDB_KEY + 1];
} ez2_skill_play;

/* A chart that was played, and never to its end. */
typedef struct ez2_skill_fail {
    int  mode, tier;
    char key[EZ2_SONGDB_KEY + 1];
} ez2_skill_fail;

typedef struct ez2_skill_book {
    int             n, cap;
    ez2_skill_play *p;
    int             nfail, capfail;
    ez2_skill_fail *fail;
    int             mode;                       /* the one played last; -1 = none */
    int             pts[EZ2_MODE_COUNT];        /* as last worked out, for the sign-in */
    int             max[EZ2_MODE_COUNT];
} ez2_skill_book;

void ez2_skill_init(ez2_skill_book *b);
void ez2_skill_free(ez2_skill_book *b);
/* 0 = the file is there and could not be read whole: do not write over it. */
int  ez2_skill_load(const char *path, ez2_skill_book *b);
int  ez2_skill_save(const char *path, const ez2_skill_book *b);

/* The key modes. EZ2CATCH and CV2Mix score by other rules, the radio modes play
 * the others' charts in courses. */
int  ez2_skill_mode(ez2_mode m);
/* Those whose plays are kept: EZ2CATCH's too, for the score and the letter alone. */
int  ez2_skill_kept(ez2_mode m);

int  ez2_skill_ach(double rate, long max_combo, long notes);
/* In tenths of a point, as every number of points here. */
int  ez2_skill_points(int level, int ach);

/* What a chart is, to its player: notes, tempo, windows. Not its sounds, its
 * level or its file's bytes. Never 0. */
uint64_t ez2_skill_chart(const ez2_chart *c, ez2_mode m, const ez2_song_ini *ini);

/* A play in: 1 when the book changed. The better one stands, unless the chart is
 * another now: then the new one does. The best grade is kept by itself, and the best score. */
int  ez2_skill_put(ez2_skill_book *b, const ez2_skill_play *p);
/* A stage of it was lost. 1 = the book is another one now: a chart that was cleared is not in it. */
int  ez2_skill_lost(ez2_skill_book *b, ez2_mode m, const char *key, int tier);
/* The play of a chart, 0 for none. */
const ez2_skill_play *ez2_skill_find(const ez2_skill_book *b, ez2_mode m, const char *key, int tier);
void ez2_skill_drop(ez2_skill_book *b, int i);

typedef struct ez2_skill_row {
    char key[EZ2_SONGDB_KEY + 1];
    int  tier, level, ach, pts, classic;
} ez2_skill_row;

typedef struct ez2_skill_rank {
    int           pts, max;                     /* both halves together */
    int           half[2], of[2];               /* CLASSIC and BMS: the points, and the most */
    int           n, classic;                   /* the rows: the CLASSIC ones first, each kind best first */
    ez2_skill_row row[2 * EZ2_SKILL_HALF];
} ez2_skill_rank;

/* `db`: the mode's table with the added songs in it, for the levels as they are now. */
void ez2_skill_work_out(const ez2_skill_book *b, ez2_mode m, const ez2_songdb *db, ez2_skill_rank *r);

/* 0..10, and how far to the next in percent (100 at the last); `next`: the points
 * still missing. Either may be null. */
int  ez2_skill_tier(int pts, int max, int *pct, int *next);

#ifdef __cplusplus
}
#endif

#endif
