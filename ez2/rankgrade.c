/* The letters of the machine's scores. See rankgrade.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "rankgrade.h"
#include "savefile.h"
#include "util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int same(const ez2_rankgrade *a, const char *mode, const char *key, int tier)
{
    return a->tier == tier && ez2_ci_equal(a->key, key) && ez2_ci_equal(a->mode, mode);
}

static int add(ez2_rankgrades *g, const ez2_rankgrade *e)
{
    if (g->n == g->cap) {
        const int cap = g->cap ? g->cap * 2 : 64;
        void *more = realloc(g->of, (size_t)cap * sizeof *g->of);

        if (!more)
            return 0;
        g->of = (ez2_rankgrade *)more;
        g->cap = cap;
    }
    g->of[g->n++] = *e;
    return 1;
}

void ez2_rankgrades_load(ez2_rankgrades *g, const char *path)
{
    FILE *f = fopen(path, "rb");
    char line[160];

    memset(g, 0, sizeof *g);
    g->ok = f != 0 || errno == ENOENT;
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        ez2_rankgrade e;

        memset(&e, 0, sizeof e);
        if (sscanf(line, "%15s %d %d %d %63[^\r\n]", e.mode, &e.tier, &e.score, &e.grade, e.key) == 5 &&
            e.grade >= 1 && e.grade <= 11)
            g->ok &= add(g, &e);
    }
    g->ok &= !ferror(f);
    fclose(f);
}

int ez2_rankgrades_save(const ez2_rankgrades *g, const char *path)
{
    ez2_savefile s;
    FILE *f = g->ok ? ez2_savefile_open(&s, path) : 0;
    int i;

    if (!f)
        return 0;
    fprintf(f, "; EZ2PORT - the letters of the machine's best scores: mode, tier, score, letter, song\n");
    for (i = 0; i < g->n; i++)
        fprintf(f, "%s %d %d %d %s\n", g->of[i].mode, g->of[i].tier, g->of[i].score, g->of[i].grade, g->of[i].key);
    return ez2_savefile_commit(&s);
}

void ez2_rankgrades_free(ez2_rankgrades *g)
{
    free(g->of);
    memset(g, 0, sizeof *g);
}

int ez2_rankgrades_of(const ez2_rankgrades *g, const char *mode, const char *key, int tier, int score)
{
    int i;

    for (i = 0; i < g->n; i++)
        if (g->of[i].score == score && same(&g->of[i], mode, key, tier))
            return g->of[i].grade;
    return 0;
}

int ez2_rankgrades_put(ez2_rankgrades *g, const char *mode, const char *key, int tier, int score, int grade,
                       const ez2_ranking *t)
{
    ez2_rankgrade e;
    int i, k, out = 0, found = 0, changed = 0;

    if (!mode[0] || !key[0] || strlen(mode) >= sizeof e.mode || strlen(key) >= sizeof e.key || grade < 1 || grade > 11)
        return 0;
    for (i = 0; i < g->n; i++) {
        ez2_rankgrade *q = &g->of[i];

        if (same(q, mode, key, tier)) {
            for (k = 0; k < EZ2_RANK_SLOTS && t && t->slots[k].score != q->score; k++)
                ;
            if (q->score == score) {
                found = 1;
                if (q->grade < grade) {
                    q->grade = grade;
                    changed = 1;
                }
            } else if (k == EZ2_RANK_SLOTS) {
                changed = 1;
                continue;
            }
        }
        g->of[out++] = *q;
    }
    g->n = out;
    if (!found) {
        memset(&e, 0, sizeof e);
        snprintf(e.mode, sizeof e.mode, "%s", mode);
        snprintf(e.key, sizeof e.key, "%s", key);
        e.tier = tier;
        e.score = score;
        e.grade = grade;
        changed |= add(g, &e);
    }
    return changed;
}
