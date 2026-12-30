/* The search. See songsearch.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "songsearch.h"
#include "keymap.h"
#include "score.h"
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEVELS    21            /* 1..21: the last is that and what is over it ("99") */
#define BPM_FIRST 60            /* the first place is anything slower too, */
#define BPM_STEP  10
#define BPMS      25            /* and the last, 300, anything faster */

enum { ANY, NOT_CLEARED, CLEARED, BELOW_S, BELOW_A, RANKS, PLAYS = RANKS + 11 };
#define FROMS     3
#define GRADE_A 5
#define GRADE_S 6

static const int kMax[2] = { LEVELS - 1, BPMS - 1 };

void ez2_search_clear(ez2_search *s)
{
    memset(s, 0, sizeof *s);
    s->range[0][1] = kMax[0];
    s->range[1][1] = kMax[1];
}

static int asked(const ez2_search *s, int row)
{
    return row < 2 ? s->range[row][0] > 0 || s->range[row][1] < kMax[row]
         : row == EZ2_SEARCH_FROM ? s->from != 0 : row == EZ2_SEARCH_TITLE ? s->title != 0 : s->plays != 0;
}

int ez2_search_any(const ez2_search *s)
{
    int i, any = 0;

    for (i = 0; i < EZ2_SEARCH_ROWS; i++)
        any |= asked(s, i);
    return any;
}

int ez2_search_same(const ez2_search *a, const ez2_search *b)
{
    return memcmp(a->range, b->range, sizeof a->range) == 0 && a->title == b->title && a->plays == b->plays && a->from == b->from;
}

/* ---- the rows ---------------------------------------------------------------- */

const char *ez2_search_label(int row)
{
    static const char *const k[EZ2_SEARCH_ROWS] = { "LEVEL", "BPM", "FROM", "TITLE", "PLAYS" };

    return row >= 0 && row < EZ2_SEARCH_ROWS ? k[row] : "";
}

int ez2_search_max(int row)
{
    return row == 0 || row == 1 ? kMax[row] : 0;
}

static void range_text(char *out, size_t n, const char *unit, int lo, int hi, int first, int last)
{
    if (!first && !last)
        snprintf(out, n, "ANY");
    else if (lo == hi)
        snprintf(out, n, first && last ? "%s%d" : last ? "UP TO %s%d" : "%s%d AND UP", unit, lo);
    else if (!last)
        snprintf(out, n, "%s%d AND UP", unit, lo);
    else if (!first)
        snprintf(out, n, "UP TO %s%d", unit, hi);
    else
        snprintf(out, n, "%s%d - %d", unit, lo, hi);
}

void ez2_search_text(const ez2_search *s, int row, char *out, size_t n)
{
    static const char *const kPlays[RANKS] = { "ANY", "NOT CLEARED", "CLEARED", "BELOW S", "BELOW A" };
    static const char *const kFrom[FROMS] = { "ANY", "HOT", "OTHERS" };       /* as the reader's rank has them */
    const int *r = s->range[row == EZ2_SEARCH_BPM];

    if (n)
        out[0] = 0;
    switch (row) {
    case EZ2_SEARCH_LEVEL:
        /* level 1 is a level, not "and below": but the way to say it is the same */
        range_text(out, n, "LV ", r[0] + 1, r[1] + 1, r[0] > 0 || r[1] == 0, r[1] < kMax[0]);
        break;
    case EZ2_SEARCH_BPM:
        range_text(out, n, "", BPM_FIRST + r[0] * BPM_STEP, BPM_FIRST + r[1] * BPM_STEP, r[0] > 0, r[1] < kMax[1]);
        break;
    case EZ2_SEARCH_FROM:
        snprintf(out, n, "%s", kFrom[s->from]);
        break;
    case EZ2_SEARCH_TITLE:
        if (s->title >= 1 && s->title <= 26)
            snprintf(out, n, "%c", 'A' + s->title - 1);
        else
            snprintf(out, n, s->title ? "0-9, OTHER" : "ANY");
        break;
    case EZ2_SEARCH_PLAYS:
        if (s->plays >= RANKS)
            snprintf(out, n, "RANK %s", ez2_rank_name(PLAYS - 1 - s->plays));
        else
            snprintf(out, n, "%s", kPlays[s->plays]);
        break;
    }
}

void ez2_search_set(ez2_search *s, int row, int lo, int hi)
{
    const int max = ez2_search_max(row);

    if (!max)
        return;
    lo = lo < 0 ? 0 : lo > max ? max : lo;
    hi = hi < lo ? lo : hi > max ? max : hi;
    s->range[row][0] = lo;
    s->range[row][1] = hi;
}

void ez2_search_step(ez2_search *s, int row, int dir)
{
    dir = dir < 0 ? -1 : 1;
    if (row == EZ2_SEARCH_TITLE)
        s->title = (s->title + dir + 28) % 28;
    if (row == EZ2_SEARCH_PLAYS)
        s->plays = (s->plays + dir + PLAYS) % PLAYS;
    if (row == EZ2_SEARCH_FROM)
        s->from = (s->from + dir + FROMS) % FROMS;
}

void ez2_search_print(const ez2_search *s, char *out, size_t n)
{
    snprintf(out, n, "%d %d %d %d %d %d %d", s->range[0][0], s->range[0][1], s->range[1][0], s->range[1][1],
             s->title, s->plays, s->from);
}

int ez2_search_parse(ez2_search *s, const char *line)
{
    int v[7] = { 0 };

    ez2_search_clear(s);
    if (sscanf(line, "%d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) < 6)
        return 0;
    ez2_search_set(s, 0, v[0], v[1]);
    ez2_search_set(s, 1, v[2], v[3]);
    s->title = v[4] >= 0 && v[4] < 28 ? v[4] : 0;
    s->plays = v[5] >= 0 && v[5] < PLAYS ? v[5] : 0;
    s->from = v[6] >= 0 && v[6] < FROMS ? v[6] : 0;
    return 1;
}

/* ---- the songs --------------------------------------------------------------- */

/* A card from before the ranks were kept has the achievement alone, which is under
 * the rate as long as the combo is: what comes of it is never too good. */
static int grade_of(const ez2_skill_play *p)
{
    return p->grade > 0 ? p->grade - 1 : ez2_score_rank(p->ach / 100.0);
}

static int plays_fit(int want, int grade)       /* grade: -1 = never cleared */
{
    switch (want) {
    case ANY:         return 1;
    case NOT_CLEARED: return grade < 0;
    case CLEARED:     return grade >= 0;
    case BELOW_S:     return grade >= 0 && grade < GRADE_S;
    case BELOW_A:     return grade >= 0 && grade < GRADE_A;
    }
    return grade == PLAYS - 1 - want;
}

static int title_letter(const ez2_search_in *in, const ez2_song_entry *e)
{
    const char *t = in->title ? in->title(e->key) : 0;
    int c;

    if (!t || !t[0])
        t = e->name[0] ? e->name : e->key;
    c = toupper((unsigned char)t[0]);
    return c >= 'A' && c <= 'Z' ? c - 'A' + 1 : 27;
}

static unsigned tiers(const ez2_search *s, const ez2_search_in *in, int entry, const signed char grade[EZ2_SONGDB_STEPS])
{
    const ez2_song_entry *e = &in->db->entries[entry];
    const int *lv = s->range[0], *bpm = s->range[1];
    unsigned bits = 0;
    int t;

    for (t = 0; t < EZ2_SONGDB_STEPS; t++) {
        const int l = e->steps[t].level;
        float b = e->steps[t].b;

        if (l <= 0 || l < lv[0] + 1 || (lv[1] < kMax[0] && l > lv[1] + 1))
            continue;
        if (asked(s, EZ2_SEARCH_BPM)) {
            if (!(b > 0.0f))
                b = in->bpm ? in->bpm[entry] : 0.0f;
            /* to the whole number the song select shows: 149.99 is 150 */
            b = (float)(int)(b + 0.5f);
            if (!(b > 0.0f) || (bpm[0] > 0 && b < BPM_FIRST + bpm[0] * BPM_STEP) ||
                (bpm[1] < kMax[1] && b > BPM_FIRST + bpm[1] * BPM_STEP))
                continue;
        }
        if (grade && !plays_fit(s->plays, grade[t]))
            continue;
        bits |= 1u << t;
    }
    return bits;
}

static int plays_asked(const ez2_search *s, const ez2_search_in *in)
{
    return s->plays && in->book && ez2_skill_mode(in->mode);
}

unsigned ez2_search_tiers(const ez2_search *s, const ez2_search_in *in, int entry)
{
    signed char grade[EZ2_SONGDB_STEPS] = { -1, -1, -1, -1 };
    int i;

    if (entry < 0 || entry >= in->db->count)
        return 0;
    if (!plays_asked(s, in))
        return tiers(s, in, entry, 0);
    for (i = 0; i < in->book->n; i++)
        if (in->book->p[i].mode == (int)in->mode && ez2_ci_equal(in->book->p[i].key, in->db->entries[entry].key))
            grade[in->book->p[i].tier] = (signed char)grade_of(&in->book->p[i]);
    return tiers(s, in, entry, grade);
}

typedef struct { int level, entry; } Found;

static int easier(const void *a, const void *b)
{
    const Found *x = (const Found *)a, *y = (const Found *)b;

    return x->level != y->level ? x->level - y->level : x->entry - y->entry;
}

int ez2_search_run(const ez2_search *s, const ez2_search_in *in, int *view, int max)
{
    const ez2_songdb *db = in->db;
    const int plays = plays_asked(s, in);
    ez2_keymap song, hot;               /* the entries, and the keys of the game's HOT */
    signed char (*grade)[EZ2_SONGDB_STEPS] = 0;
    Found *f;
    int i, k, n = 0, ok;

    if (db->count <= 0 || max <= 0)
        return 0;
    memset(&song, 0, sizeof song);
    memset(&hot, 0, sizeof hot);
    f = (Found *)malloc((size_t)db->count * sizeof *f);
    ok = f != 0;
    if (ok && plays) {
        ok = ez2_keymap_init(&song, db->count);
        for (i = 0; ok && i < db->count; i++)
            ok = ez2_keymap_put(&song, db->entries[i].key, i) >= 0;
    }
    if (ok && s->from) {
        const ez2_song_group *g = &db->groups[EZ2_SONGDB_CAT_HOT];

        ok = ez2_keymap_init(&hot, g->count);
        for (i = 0; ok && i < g->count; i++)
            ok = ez2_keymap_put(&hot, g->keys[i], i) >= 0;
    }
    if (ok && plays) {
        grade = (signed char (*)[EZ2_SONGDB_STEPS])malloc((size_t)db->count * sizeof *grade);
        ok = grade != 0;
        if (ok)
            memset(grade, -1, (size_t)db->count * sizeof *grade);
        for (i = 0; ok && i < in->book->n; i++) {
            const ez2_skill_play *p = &in->book->p[i];

            k = p->mode == (int)in->mode ? ez2_keymap_get(&song, p->key) : -1;
            if (k >= 0)
                grade[k][p->tier] = (signed char)grade_of(p);
        }
    }
    for (i = 0; ok && i < db->count; i++) {
        const ez2_song_entry *e = &db->entries[i];
        unsigned bits;
        int t;

        if (e->steps[0].level <= 0 || (s->from && (ez2_keymap_get(&hot, e->key) >= 0) != (s->from == 1)))
            continue;
        bits = tiers(s, in, i, grade ? grade[i] : 0);
        if (!bits || (s->title && title_letter(in, e) != s->title))
            continue;
        for (t = 0; !(bits >> t & 1); t++)
            ;
        f[n].level = e->steps[t].level;
        f[n++].entry = i;
    }
    if (n)
        qsort(f, (size_t)n, sizeof *f, easier);
    if (n > max)
        n = max;
    for (i = 0; i < n; i++)
        view[i] = f[i].entry;
    ez2_keymap_free(&song);
    ez2_keymap_free(&hot);
    free(grade);
    free(f);
    return n;
}
