/* THE SEARCH - the songs of a mode that a player asks for on the card reader.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2026-12-30). The reader's page has a row for each of
 * these and knows nothing of what they mean: it is told their names and what they
 * say (cardprofile.h), so another one here needs no new program there.
 *
 * A CHART is what is looked for: a song is found when one of its charts has the
 * level, the tempo and the plays together. "LV 15 AND UP, NOT CLEARED" is a chart
 * of 15 that was not cleared, and not a song with some other chart that was not. */
#ifndef EZ2_SONGSEARCH_H
#define EZ2_SONGSEARCH_H

#include <stddef.h>

#include "mode.h"
#include "skill.h"
#include "songdb.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { EZ2_SEARCH_LEVEL, EZ2_SEARCH_BPM, EZ2_SEARCH_FROM, EZ2_SEARCH_TITLE, EZ2_SEARCH_PLAYS, EZ2_SEARCH_ROWS };

typedef struct ez2_search {
    int  range[2][2];           /* LEVEL and BPM: the first and the last place, 0..max */
    int  title;                 /* 0 = any, 1..26 = A..Z, 27 = the others */
    int  plays;                 /* 0 = any; the rest: songsearch.c */
    int  from;                  /* 0 = any, 1 = HOT, 2 = the others: the two kinds of the rank (skill.h) */
} ez2_search;

void ez2_search_clear(ez2_search *s);
int  ez2_search_any(const ez2_search *s);       /* something is asked for */
int  ez2_search_same(const ez2_search *a, const ez2_search *b);

const char *ez2_search_label(int row);
int  ez2_search_max(int row);                   /* a range's last place; 0 = a row that is stepped */
void ez2_search_text(const ez2_search *s, int row, char *out, size_t n);
void ez2_search_set(ez2_search *s, int row, int lo, int hi);
/* The one before or after, round and round. */
void ez2_search_step(ez2_search *s, int row, int dir);

/* A line for the card's file, and back; 0 = it says nothing usable, and `s` is clear. */
void ez2_search_print(const ez2_search *s, char *out, size_t n);
int  ez2_search_parse(ez2_search *s, const char *line);

typedef struct ez2_search_in {
    const ez2_songdb     *db;
    ez2_mode              mode;
    const ez2_skill_book *book;                 /* 0, or a mode with no rank: PLAYS is not asked */
    const float          *bpm;                  /* one an entry, for those whose row has none (added songs); 0 = not known */
    const char         *(*title)(const char *key);      /* 0 from it: the row's name, or its key */
} ez2_search_in;

/* The entries found, the easiest chart that was looked for first. As a tab has them, only songs with an NM chart. */
int  ez2_search_run(const ez2_search *s, const ez2_search_in *in, int *view, int max);
/* Which of a found song's charts it was: a bit a tier. */
unsigned ez2_search_tiers(const ez2_search *s, const ez2_search_in *in, int entry);

#ifdef __cplusplus
}
#endif

#endif
