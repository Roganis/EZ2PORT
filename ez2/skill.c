/* The rank. See skill.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "skill.h"
#include "keymap.h"
#include "savefile.h"
#include "util.h"
#include "vfs.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ez2_skill_init(ez2_skill_book *b)
{
    memset(b, 0, sizeof *b);
    b->mode = -1;
}

void ez2_skill_free(ez2_skill_book *b)
{
    free(b->p);
    free(b->fail);
    ez2_skill_init(b);
}

int ez2_skill_mode(ez2_mode m)
{
    return m == EZ2_MODE_5KEY || m == EZ2_MODE_RUBY || m == EZ2_MODE_STREET || m == EZ2_MODE_7STREET ||
           m == EZ2_MODE_CLUB || m == EZ2_MODE_SPACE || m == EZ2_MODE_SCRATCH;
}

int ez2_skill_kept(ez2_mode m) { return ez2_skill_mode(m) || m == EZ2_MODE_CATCH; }

int ez2_skill_ach(double rate, long max_combo, long notes)
{
    double combo = notes > 0 ? (double)max_combo * 100.0 / (double)notes : 0.0, a;

    rate = rate < 0.0 ? 0.0 : rate > 100.0 ? 100.0 : rate;
    combo = combo < 0.0 ? 0.0 : combo > 100.0 ? 100.0 : combo;
    a = rate * 90.0 + combo * 10.0;
    return (int)(a + 0.5);
}

int ez2_skill_points(int level, int ach)
{
    if (level < 1 || level > EZ2_SKILL_LEVEL_MAX || ach <= 0)
        return 0;
    return level * (ach > 10000 ? 10000 : ach) / 100;
}

/* ---- what a chart is ------------------------------------------------------- */

static uint64_t mix(uint64_t h, uint64_t v)     /* FNV-1a, a byte at a time */
{
    int i;

    for (i = 0; i < 8; i++, v >>= 8)
        h = (h ^ (v & 0xff)) * UINT64_C(1099511628211);
    return h;
}

uint64_t ez2_skill_chart(const ez2_chart *c, ez2_mode m, const ez2_song_ini *ini)
{
    int lane[EZ2_MAX_LANES], n = ez2_mode_lanes(m, lane, EZ2_MAX_LANES), i, k;
    uint64_t h = UINT64_C(14695981039346656037);

    h = mix(h, c->ticks_per_measure);
    h = mix(h, (uint64_t)(c->bpm * 1000.0f + 0.5f));
    for (i = 0; i < c->track_count; i++)
        for (k = 0; k < c->tracks[i].note_count; k++) {
            const ez2_note *t = &c->tracks[i].notes[k];

            if (t->type == 3) {
                h = mix(h, t->tick);
                h = mix(h, (uint64_t)(t->bpm * 1000.0f + 0.5f));
            }
        }
    for (i = 0; i < n; i++) {
        if (lane[i] < 0 || lane[i] >= c->track_count)
            continue;
        h = mix(h, UINT64_C(0xffff0000) + (uint64_t)i);
        for (k = 0; k < c->tracks[lane[i]].note_count; k++) {
            const ez2_note *t = &c->tracks[lane[i]].notes[k];

            if (t->type != 1)
                continue;
            h = mix(h, t->tick);
            h = mix(h, ez2_note_hold_ticks(t));
        }
    }
    if (ini) {
        h = mix(h, (uint64_t)(unsigned)ini->kool_ticks);
        h = mix(h, (uint64_t)(unsigned)ini->cool_ticks);
        h = mix(h, (uint64_t)(unsigned)ini->good_ticks);
        h = mix(h, (uint64_t)(unsigned)ini->miss_ticks);
    }
    return h ? h : 1;
}

/* ---- the book -------------------------------------------------------------- */

static int add(ez2_skill_book *b, const ez2_skill_play *p)
{
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 64;
        ez2_skill_play *q = (ez2_skill_play *)realloc(b->p, (size_t)cap * sizeof *q);

        if (!q)
            return 0;
        b->p = q;
        b->cap = cap;
    }
    b->p[b->n++] = *p;
    return 1;
}

int ez2_skill_put(ez2_skill_book *b, const ez2_skill_play *p)
{
    int i;

    for (i = 0; i < b->n; i++) {
        ez2_skill_play *q = &b->p[i];

        if (q->mode != p->mode || q->tier != p->tier || !ez2_ci_equal(q->key, p->key))
            continue;
        if (q->chart == p->chart) {
            const int grade = q->grade > p->grade ? q->grade : p->grade, was = q->grade;
            const int score = q->score > p->score ? q->score : p->score, had = q->score;
            const int all = q->all || p->all, had_all = q->all;

            if (q->ach < p->ach)
                *q = *p;
            else if (grade == was && score == had && all == had_all)
                return 0;
            q->grade = grade;
            q->score = score;
            q->all = all;
            return 1;
        }
        *q = *p;
        return 1;
    }
    return add(b, p);
}

const ez2_skill_play *ez2_skill_find(const ez2_skill_book *b, ez2_mode m, const char *key, int tier)
{
    int i;

    for (i = 0; i < b->n; i++)
        if (b->p[i].tier == tier && b->p[i].mode == (int)m && ez2_ci_equal(b->p[i].key, key))
            return &b->p[i];
    return 0;
}

int ez2_skill_lost(ez2_skill_book *b, ez2_mode m, const char *key, int tier)
{
    int i;

    if (!ez2_skill_kept(m) || tier < 0 || tier >= EZ2_SONGDB_STEPS || !key[0] || ez2_skill_find(b, m, key, tier))
        return 0;
    for (i = 0; i < b->nfail; i++)
        if (b->fail[i].tier == tier && b->fail[i].mode == (int)m && ez2_ci_equal(b->fail[i].key, key))
            return 0;
    if (b->nfail == b->capfail) {
        const int cap = b->capfail ? b->capfail * 2 : 64;
        ez2_skill_fail *q = (ez2_skill_fail *)realloc(b->fail, (size_t)cap * sizeof *q);

        if (!q)
            return 0;
        b->fail = q;
        b->capfail = cap;
    }
    b->fail[b->nfail].mode = (int)m;
    b->fail[b->nfail].tier = tier;
    snprintf(b->fail[b->nfail++].key, sizeof b->fail->key, "%s", key);
    return 1;
}

void ez2_skill_drop(ez2_skill_book *b, int i)
{
    if (i < 0 || i >= b->n)
        return;
    memmove(&b->p[i], &b->p[i + 1], (size_t)(b->n - i - 1) * sizeof *b->p);
    b->n--;
}

/* A line a play: mode, tier, achievement, chart, stamp, song; and after it its
 * rank and its score, which an older version passes over. */
int ez2_skill_load(const char *path, ez2_skill_book *b)
{
    FILE *f = fopen(path, "rb");
    char line[256], mode[32], key[EZ2_SONGDB_KEY + 1];
    int ok = 1, last = 0, grade, score;            /* `last`: the line before was a play that was taken */

    ez2_skill_init(b);
    if (!f)
        return errno == ENOENT;
    while (fgets(line, sizeof line, f)) {
        ez2_skill_play p;
        int pts, max;
        const int after = last;

        memset(&p, 0, sizeof p);
        line[strcspn(line, "\r\n")] = 0;
        last = 0;
        if (sscanf(line, "rank %31s %d %d", mode, &pts, &max) == 3) {
            int m = (int)ez2_mode_from_name(mode);

            if (m >= 0 && m < EZ2_MODE_COUNT && pts >= 0 && max > 0) {
                b->pts[m] = pts;
                b->max[m] = max;
            }
        } else if (after && sscanf(line, "grade %d", &grade) == 1) {
            if (grade >= 1 && grade <= 11)
                b->p[b->n - 1].grade = grade;
            last = 1;
        } else if (after && sscanf(line, "score %d", &score) == 1) {
            if (score > 0)
                b->p[b->n - 1].score = score;
            last = 1;
        } else if (after && strcmp(line, "all combo") == 0) {
            b->p[b->n - 1].all = last = 1;
        } else if (sscanf(line, "fail %31s %d %16[^\n]", mode, &p.tier, key) == 3) {
            (void)ez2_skill_lost(b, ez2_mode_from_name(mode), key, p.tier);
        } else if (sscanf(line, "last %31s", mode) == 1 && line[4] == ' ') {
            int m = (int)ez2_mode_from_name(mode);

            b->mode = m >= 0 && m < EZ2_MODE_COUNT ? m : -1;
        } else if (sscanf(line, "play %31s %d %d %" SCNx64 " %" SCNx64 " %16[^\n]", mode, &p.tier, &p.ach,
                          &p.chart, &p.stamp, key) == 6) {
            p.mode = (int)ez2_mode_from_name(mode);
            snprintf(p.key, sizeof p.key, "%s", key);
            if (ez2_skill_kept((ez2_mode)p.mode) && p.tier >= 0 && p.tier < EZ2_SONGDB_STEPS &&
                p.ach >= 0 && p.ach <= 10000 && p.chart)
                ok &= last = add(b, &p);
        }
    }
    ok &= !ferror(f);
    fclose(f);
    return ok;
}

int ez2_skill_save(const char *path, const ez2_skill_book *b)
{
    ez2_savefile s;
    FILE *f = ez2_savefile_open(&s, path);
    int i;

    if (!f)
        return 0;
    fprintf(f, "; EZ2PORT - a card's best plays: mode, tier, achievement, what the chart was, its files, song\n");
    if (b->mode >= 0)
        fprintf(f, "last %s\n", ez2_mode_name((ez2_mode)b->mode));
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        if (b->max[i])
            fprintf(f, "rank %s %d %d\n", ez2_mode_name((ez2_mode)i), b->pts[i], b->max[i]);
    for (i = 0; i < b->n; i++) {
        fprintf(f, "play %s %d %d %016" PRIx64 " %016" PRIx64 " %s\n", ez2_mode_name((ez2_mode)b->p[i].mode),
                b->p[i].tier, b->p[i].ach, b->p[i].chart, b->p[i].stamp, b->p[i].key);
        if (b->p[i].grade)
            fprintf(f, "grade %d\n", b->p[i].grade);
        if (b->p[i].score)
            fprintf(f, "score %d\n", b->p[i].score);
        if (b->p[i].all)
            fprintf(f, "all combo\n");
    }
    for (i = 0; i < b->nfail; i++)      /* and not those cleared since */
        if (!ez2_skill_find(b, (ez2_mode)b->fail[i].mode, b->fail[i].key, b->fail[i].tier))
            fprintf(f, "fail %s %d %s\n", ez2_mode_name((ez2_mode)b->fail[i].mode), b->fail[i].tier, b->fail[i].key);
    return ez2_savefile_commit(&s);
}

/* ---- the sum --------------------------------------------------------------- */

/* The table by key, and the game's own songs: looked up, as a card with thousands of
 * plays asked a list of thousands of songs for each. */
typedef struct Table {
    ez2_keymap song, own;
} Table;

static int in(const ez2_keymap *m, const char *key) { return ez2_keymap_get(m, key) >= 0; }

static void table_free(Table *t)
{
    ez2_keymap_free(&t->song);
    ez2_keymap_free(&t->own);
}

static int table_make(Table *t, const ez2_songdb *db)
{
    const ez2_song_group *g = &db->groups[EZ2_SONGDB_CAT_ALL];
    int i, ok;

    memset(t, 0, sizeof *t);
    ok = ez2_keymap_init(&t->song, db->count) && ez2_keymap_init(&t->own, g->count);
    for (i = 0; ok && i < g->count; i++)
        ok = ez2_keymap_put(&t->own, g->keys[i], i) >= 0;
    for (i = 0; ok && i < db->count; i++)
        ok = ez2_keymap_put(&t->song, db->entries[i].key, i) >= 0;
    if (!ok)
        table_free(t);
    return ok;
}

static int better(const void *a, const void *b)
{
    const ez2_skill_row *x = (const ez2_skill_row *)a, *y = (const ez2_skill_row *)b;

    if (x->classic != y->classic)
        return y->classic - x->classic;
    if (x->pts != y->pts)
        return y->pts > x->pts ? 1 : -1;
    return strcmp(x->key, y->key);
}

/* The levels of the best places of one kind, the highest first; 0 past the last. */
static void best(const int count[EZ2_SKILL_LEVEL_MAX + 1], int level[EZ2_SKILL_HALF])
{
    int l, i, n = 0;

    memset(level, 0, EZ2_SKILL_HALF * sizeof *level);
    for (l = EZ2_SKILL_LEVEL_MAX; l > 0; l--)
        for (i = 0; i < count[l] && n < EZ2_SKILL_HALF; i++)
            level[n++] = l;
}

static void most(const ez2_songdb *db, const Table *tab, ez2_skill_rank *r)
{
    int count[2][EZ2_SKILL_LEVEL_MAX + 1] = { { 0 } }, classic[EZ2_SKILL_HALF], bms[EZ2_SKILL_HALF], i, t;

    for (i = 0; i < db->count; i++) {
        const ez2_song_entry *e = &db->entries[i];
        int top = 0;

        for (t = 0; t < EZ2_SONGDB_STEPS; t++)
            if (e->steps[t].level > top && e->steps[t].level <= EZ2_SKILL_LEVEL_MAX)
                top = e->steps[t].level;
        if (top && (e->bms || in(&tab->own, e->key)))      /* an added CLASSIC one asks for nothing */
            count[e->bms != 0][top]++;
    }
    best(count[0], classic);
    best(count[1], bms);
    for (i = 0; i < EZ2_SKILL_HALF; i++) {
        r->of[0] += ez2_skill_points(classic[i], 10000);
        r->of[1] += ez2_skill_points(bms[i] < classic[i] ? bms[i] : classic[i], 10000);
    }
    r->max = r->of[0] + r->of[1];
}

void ez2_skill_work_out(const ez2_skill_book *b, ez2_mode m, const ez2_songdb *db, ez2_skill_rank *r)
{
    ez2_skill_row *all;
    ez2_keymap seen;                    /* a song's row in `all` */
    Table tab;
    int i, k, n = 0, kind[2] = { 0, 0 };

    memset(r, 0, sizeof *r);
    if (!table_make(&tab, db))
        return;
    most(db, &tab, r);
    all = (ez2_skill_row *)calloc((size_t)b->n + 1, sizeof *all);
    if (!all || !ez2_keymap_init(&seen, b->n)) {
        free(all);
        table_free(&tab);
        return;
    }
    for (i = 0; i < b->n; i++) {
        const ez2_skill_play *p = &b->p[i];
        const int at = p->mode == (int)m ? ez2_keymap_get(&tab.song, p->key) : -1;
        const ez2_song_entry *e = at >= 0 ? &db->entries[at] : 0;
        int pts = e ? ez2_skill_points(e->steps[p->tier].level, p->ach) : 0;

        if (!pts)
            continue;
        k = ez2_keymap_get(&seen, p->key);
        if (k >= 0 && all[k].pts >= pts)
            continue;
        if (k < 0) {
            k = n++;
            snprintf(all[k].key, sizeof all[k].key, "%s", p->key);
            ez2_keymap_put(&seen, all[k].key, k);
        }
        all[k].tier = p->tier;
        all[k].level = e->steps[p->tier].level;
        all[k].ach = p->ach;
        all[k].pts = pts;
        all[k].classic = !e->bms;
    }
    ez2_keymap_free(&seen);              /* the rows move now */
    table_free(&tab);
    qsort(all, (size_t)n, sizeof *all, better);
    for (i = 0; i < n; i++)
        if (kind[all[i].classic]++ < EZ2_SKILL_HALF) {
            r->classic += all[i].classic;
            r->half[!all[i].classic] += all[i].pts;
            r->pts += all[i].pts;
            r->row[r->n++] = all[i];
        }
    free(all);
}

int ez2_skill_tier(int pts, int max, int *pct, int *next)
{
    static const int from[EZ2_SKILL_TIERS + 1] = { 0, 10, 20, 30, 40, 50, 60, 70, 75, 80, 85, 0 };
    int t = 0;

    while (max > 0 && t < EZ2_SKILL_TIERS - 1 && (int64_t)pts * 100 >= (int64_t)max * from[t + 1])
        t++;
    if (t == EZ2_SKILL_TIERS - 1 || max <= 0) {
        if (pct) *pct = max > 0 ? 100 : 0;
        if (next) *next = 0;
        return t;
    }
    {
        /* rounded up: with that many the next one is reached */
        int lo = (int)(((int64_t)max * from[t] + 99) / 100), hi = (int)(((int64_t)max * from[t + 1] + 99) / 100);

        if (pct) *pct = hi > lo ? (int)((int64_t)(pts - lo) * 100 / (hi - lo)) : 0;
        if (next) *next = hi - pts;
    }
    return t;
}
