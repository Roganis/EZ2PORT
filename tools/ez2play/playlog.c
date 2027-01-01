/* ez2play/playlog.c - a card's last results, for the phone app.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01): what the result's ADVANCED page shows
 * (advanced.c) is gone with the screen. A player with a card has their last KEEP of them in
 * `cards/<hash>.results`, a line of JSON each and the newest first, which ez2phones hands
 * to the app as they are. Nothing in the game reads them. */
#include "ez2play.h"
#include "../../ez2/cfgdir.h"
#include "../../ez2/file.h"
#include "../../ez2/pluginmsg.h"
#include "../../ez2/savefile.h"
#include "../../ez2/skill.h"
#include "../../ez2/vfs.h"

#include <stdarg.h>
#include <time.h>

#define KEEP   30
#define CURVE  60                       /* points of the gauge */
#define SIDE   20                       /* columns of the timing, each side of the one on time */
#define LINE   4096

typedef struct Line { char s[LINE]; size_t n; } Line;

static void add(Line *l, const char *fmt, ...)
{
    va_list v;
    int k;

    va_start(v, fmt);
    k = vsnprintf(l->s + l->n, sizeof l->s - l->n, fmt, v);
    va_end(v);
    l->n = k < 0 || (size_t)k >= sizeof l->s - l->n ? sizeof l->s - 1 : l->n + (size_t)k;
}

/* Presses `w` bins to a column: the closest look that has all but a hundredth of them. */
static void timing(Line *l, const PlayTrace *t, int p)
{
    long col[2 * SIDE + 1][5] = { { 0 } }, n = 0, in;
    int w, b, j, i;

    for (b = 0; b <= 2 * TRACE_SIDE; b++)
        for (j = 0; j < 5; j++)
            n += t->hit[p][b][j];
    for (w = 1; w < TRACE_SIDE / SIDE; w++) {
        for (in = 0, b = TRACE_SIDE - SIDE * w; b <= TRACE_SIDE + SIDE * w; b++)
            for (j = 0; j < 5; j++)
                in += t->hit[p][b][j];
        if (in * 100 >= n * 99)
            break;
    }
    for (b = 0; b <= 2 * TRACE_SIDE; b++) {
        const int d = b - TRACE_SIDE, at = (d < 0 ? d - w / 2 : d + w / 2) / w;

        i = SIDE + (at < -SIDE ? -SIDE : at > SIDE ? SIDE : at);
        for (j = 0; j < 5; j++)
            col[i][j] += t->hit[p][b][j];
    }
    add(l, ",\"early\":%ld,\"late\":%ld,\"ms\":%.2f,\"bin\":%d,\"hit\":[", t->early[p], t->late[p],
        n ? t->sum[p] / (double)n : 0.0, w * TRACE_MS);
    for (i = 0; n && i <= 2 * SIDE; i++)
        add(l, "%s[%ld,%ld,%ld,%ld,%ld]", i ? "," : "", col[i][0], col[i][1], col[i][2], col[i][3], col[i][4]);
    add(l, "]");
}

static void result(Line *l, const PlayResult *r, int p, const char *song)
{
    const ez2_score *sc = p ? &r->sc2 : &r->sc;
    const long notes = p ? r->t2 : r->duo ? r->t1 : r->total_notes;
    const double rate = ez2_score_rate(sc, notes);
    const int failed = sc->failed || r->stage_failed, level = p ? r->level2 : r->level;
    const int ach = ez2_skill_ach(rate, sc->max_combo, notes);
    const PlayTrace *t = &r->trace;
    ez2_skill_row play;
    const ez2_skill_rank *rank = cards_rank_of(p, &play);
    char key[160] = "";
    int i, low = 200, was = 0, now = 0;

    ez2_plugin_json_escape(key, sizeof key, song);
    add(l, "{\"t\":%lld,\"mode\":\"%s\",\"key\":\"%s\",\"tier\":%d,\"lv\":%d,\"score\":%ld,\"grade\":%d,\"failed\":%d,\"all\":%d,"
           "\"notes\":%ld,\"max\":%ld,\"rate\":%.2f,\"ach\":%d,\"counts\":[%ld,%ld,%ld,%ld,%ld]",
        (long long)time(0), ez2_mode_name(r->id.mode), key, p ? (int)r->tier2 : (int)r->id.tier, rank ? play.level : level,
        sc->score, ez2_score_grade(sc, notes) + 1, failed, !failed && ez2_score_all_combo(sc, notes, 0), notes, sc->max_combo,
        rate, ach, sc->counts[1], sc->counts[2], sc->counts[3], sc->counts[4], sc->counts[5]);
    if (ez2_skill_mode(r->id.mode))
        add(l, ",\"pts\":%d", failed || r->auto_assist ? 0 : ez2_skill_points(rank ? play.level : level, ach));
    if (rank) {
        for (i = 0; i < rank->n && strcmp(rank->row[i].key, play.key) != 0; i++)
            ;
        cards_rank_brought(p, 0, &was, &now, 0);
        add(l, ",\"classic\":%d,\"place\":%d,\"best\":%d,\"plus\":%d,\"card\":%d", play.classic,
            i < rank->n ? i - (play.classic ? 0 : rank->classic) + 1 : 0, i < rank->n ? rank->row[i].pts : 0, now - was, rank->pts);
    }
    for (i = 0; i < t->gauge_n; i++)
        low = t->gauge[p][i] < low ? t->gauge[p][i] : low;
    add(l, ",\"low\":%d,\"gauge\":[", t->gauge_n ? (low + 1) / 2 : 0);
    for (i = 0; i < CURVE && i * TRACE_GAUGE / CURVE < t->gauge_n; i++)
        add(l, "%s%d", i ? "," : "", (t->gauge[p][i * TRACE_GAUGE / CURVE] + 1) / 2);
    add(l, "]");
    timing(l, t, p);
    add(l, "}\n");
}

void playlog_result(const PlayResult *r, const char *song)
{
    char id[32], sub[64], path[2048];
    int p;

    if (!song || !song[0] || ez2_faithful() || r->id.mode == EZ2_MODE_UNKNOWN)
        return;
    for (p = 0; p < (r->duo ? EZ2_PLAYERS : 1); p++) {
        Line *l;
        char *old, *all;
        size_t n = 0, keep = 0;
        int k;

        if (!cards_plays(p, id, sizeof id))
            continue;
        snprintf(sub, sizeof sub, "cards/%s.results", id);
        if (!ez2_cfgfile(sub, path, sizeof path) || !(l = (Line *)calloc(1, sizeof *l)))
            continue;
        result(l, r, p, song);
        old = (char *)ez2_file_read(path, &n);
        for (k = 1; old && k < KEEP && keep < n; k++) {
            const char *end = (const char *)memchr(old + keep, '\n', n - keep);

            if (!end)
                break;
            keep = (size_t)(end - old) + 1;
        }
        if (l->s[l->n - 1] == '\n' && (all = (char *)malloc(l->n + keep)) != 0) {
            memcpy(all, l->s, l->n);
            if (keep)
                memcpy(all + l->n, old, keep);
            if (!ez2_vfs_makedirs(path) || !ez2_savefile_write(path, all, l->n + keep))
                fprintf(stderr, "card: the result could not be kept (%s)\n", path);
            free(all);
        }
        free(old);
        free(l);
    }
}
