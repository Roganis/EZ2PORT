/* What the phone app can ask. SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE, and phoneapi.h. */
#include "phoneapi.h"

#include "abm.h"
#include "cardprofile.h"
#include "cfgdir.h"
#include "dhkey.h"
#include "file.h"
#include "json.h"
#include "lanecover.h"
#include "pluginmsg.h"
#include "rankgrade.h"
#include "ranking.h"
#include "skill.h"
#include "songdb.h"
#include "textspec.h"
#include "update.h"
#include "usersongs.h"
#include "vfs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define LAST 20                         /* songs played, kept for the live page */
#define PLAYERS_MAX 1000
#define WEB_ID 16
#define NONCES 128
#define NONCE_FOR 120                   /* seconds */
#define WANTS 16                        /* players whose settings the game has still to take */
#define WANT_FOR 900                    /* seconds: a song and its result, and more */
#define WANT_MAX 48                     /* settings there can be */
#define SEATS 16                        /* phones that want to sign in, or did */
#define SEAT_FOR 7200                   /* seconds: longer than a credit */
#define DOOR_FOR 150                    /* a code on the game's screen: longer than it is up */

typedef struct Player {
    char           leaf[EZ2_CARD_ID + 1];
    char           id[WEB_ID + 1];
    long long      card_time, plays_time;       /* their files', as read */
    long long      card_size, plays_size;
    int            seen;
    ez2_card       card;
    ez2_skill_book book;
} Player;

typedef struct Live {
    char     *line;                     /* the game's last, 0 before one */
    unsigned  turn;
} Live;

/* A player's new settings until the game says it has them. */
typedef struct Want {
    char      leaf[EZ2_CARD_ID + 1];    /* "" = free */
    long long at;
    int       n, told, sets;
    struct { char key[40]; int v; } set[WANT_MAX];
} Want;

/* The code on the game's screen for a side (`door`), 0 up: whoever scans it is that card. */
typedef struct Door {
    char      leaf[EZ2_CARD_ID + 1];    /* "" = none */
    char      name[EZ2_RANK_NAME + 1];  /* who is in there, "" = nobody */
    long long at;
} Door;

/* A phone that wants to sign in, and what came of it: the game's word. */
typedef struct Seat {
    char      leaf[EZ2_CARD_ID + 1];    /* "" = free */
    char      is[8];                    /* sent, waits, in, out, taken, late, wrong, full, no */
    int       side;
    long long at;
    unsigned  turn;                     /* the last word has the highest */
} Seat;

struct ez2_phoneapi {
    char       root[2048], exe[2048], build[64], secret[128];
    char       machine[WEB_ID + 1];     /* which one this is, for a phone that knows several; "" = it cannot tell */
    struct { int tried, ok; ez2_songdb db; } mode[EZ2_MODE_COUNT];
    Player    *p;
    int        n, cap;
    long long  looked;                  /* when the players' folder was, 0 = never */
    ez2_rankgrades grades;
    long long  grades_time;
    Live       live;
    Want       want[WANTS];
    int        wants;
    struct { char is[33]; long long at; } nonce[NONCES];
    unsigned long long nonces;
    struct { long long at; char *line; } last[LAST];    /* the newest first */
    Door       door[2];
    Seat       seat[SEATS];
    unsigned   seats;
    char       plays[4][256];           /* sign-ins the game has still to be told of */
    int        nplays;
    char       pub[EZ2_DH_HEX + 1];     /* this machine's half of a secret (dhkey.h), once asked for */
};

/* ---- text that grows ------------------------------------------------------- */

typedef struct Out { char *s; size_t n, cap; int bad; } Out;

static void put_n(Out *o, const char *s, size_t n)
{
    if (o->bad)
        return;
    if (o->n + n + 1 > o->cap) {
        size_t cap = (o->cap ? o->cap : 1024) * 2;
        char *q;

        while (cap < o->n + n + 1)
            cap *= 2;
        if (!(q = (char *)realloc(o->s, cap))) {
            o->bad = 1;
            return;
        }
        o->s = q;
        o->cap = cap;
    }
    memcpy(o->s + o->n, s, n);
    o->s[o->n += n] = 0;
}

static void put(Out *o, const char *fmt, ...)
{
    char b[512];
    va_list v;
    int n;

    va_start(v, fmt);
    n = vsnprintf(b, sizeof b, fmt, v);
    va_end(v);
    if (n < 0 || n >= (int)sizeof b)
        o->bad = 1;
    else
        put_n(o, b, (size_t)n);
}

/* The comma before every one but the first. */
static void another(Out *o, int *n)
{
    if ((*n)++)
        put_n(o, ",", 1);
}

/* A JSON string, its quotes too. */
static void put_s(Out *o, const char *s)
{
    char b[2048];

    put_n(o, "\"", 1);
    if (s && s[0]) {
        size_t n = ez2_plugin_json_escape(b, sizeof b, s);

        put_n(o, b, n);
    }
    put_n(o, "\"", 1);
}

/* ---- the songs ------------------------------------------------------------- */

static const ez2_songdb *songs_of(ez2_phoneapi *a, int m)
{
    if (m < 0 || m >= EZ2_MODE_COUNT || !a->root[0])
        return 0;
    if (!a->mode[m].tried) {
        a->mode[m].tried = 1;
        a->mode[m].ok = ez2_songdb_open_for_mode(a->root, ez2_mode_name((ez2_mode)m), a->exe, &a->mode[m].db) ==
                        EZ2_SONGDB_OK;
    }
    return a->mode[m].ok ? &a->mode[m].db : 0;
}

/* The radio modes have courses, and Andromeda no more than a handful of charts. */
static int listed(int m)
{
    return ez2_skill_kept((ez2_mode)m) || m == EZ2_MODE_CV2;
}

static const char *title_of(const ez2_song_entry *e)
{
    char rel[80];
    const char *w;

    snprintf(rel, sizeof rel, "system/songname/%s.abm", e->key);
    w = ez2_textspec_words(rel);
    return w && w[0] ? w : e->name[0] ? e->name : e->key;
}

static void put_song(Out *o, const ez2_song_entry *e)
{
    char artist[256];
    int t;

    put_n(o, "\"key\":", 6);
    put_s(o, e->key);
    put_n(o, ",\"title\":", 9);
    put_s(o, title_of(e));
    if (ez2_usersongs_artist(e->key, artist, sizeof artist)) {
        put_n(o, ",\"artist\":", 10);
        put_s(o, artist);
    }
    put_n(o, ",\"lv\":[", 7);
    for (t = 0; t < EZ2_SONGDB_STEPS; t++)
        put(o, "%s%d", t ? "," : "", e->steps[t].level);
    put_n(o, "]", 1);
}

/* ---- the players ------------------------------------------------------------ */

static void web_id(const ez2_phoneapi *a, const char *leaf, char out[WEB_ID + 1])
{
    char b[256], sum[65];
    const int n = snprintf(b, sizeof b, "EZ2PORT player/%s/%s", a->secret, leaf);

    ez2_sha256_hex(b, n > 0 && n < (int)sizeof b ? (size_t)n : 0, sum);
    memcpy(out, sum, WEB_ID);
    out[WEB_ID] = 0;
}

void ez2_phoneapi_who(const char *leaf16, char out[65])
{
    char b[64];
    const int n = snprintf(b, sizeof b, "EZ2PORT phone/%.16s", leaf16);

    ez2_sha256_hex(b, (size_t)n, out);
}

static int file_is(const char *path, long long *t, long long *size)
{
    struct stat st;

    *t = *size = 0;
    if (stat(path, &st) != 0)
        return 0;
    *t = (long long)st.st_mtime;
    *size = (long long)st.st_size;
    return 1;
}

static Player *player_slot(ez2_phoneapi *a, const char *leaf)
{
    Player *p;
    int i;

    for (i = 0; i < a->n; i++)
        if (strcmp(a->p[i].leaf, leaf) == 0)
            return &a->p[i];
    if (a->n == a->cap) {
        const int cap = a->cap ? a->cap * 2 : 16;

        if (!(p = (Player *)realloc(a->p, (size_t)cap * sizeof *p)))
            return 0;
        a->p = p;
        a->cap = cap;
    }
    p = &a->p[a->n++];
    memset(p, 0, sizeof *p);
    snprintf(p->leaf, sizeof p->leaf, "%s", leaf);
    web_id(a, leaf, p->id);
    ez2_skill_init(&p->book);
    p->card_time = p->plays_time = -1;
    return p;
}

/* The folder as it is now, asked once in two seconds at most. A file that did not move is
 * not read again; one that cannot be read today keeps what it had. */
static void players_look(ez2_phoneapi *a, long long now)
{
    char dir[2048], (*path)[1024];
    int i, k, n;

    if (a->looked && now - a->looked < 2 && now >= a->looked)
        return;
    a->looked = now ? now : 1;
    if (!ez2_cfgfile("cards", dir, sizeof dir) || !(path = (char (*)[1024])malloc(PLAYERS_MAX * sizeof *path)))
        return;
    n = ez2_vfs_children_ext(dir, ".ini", path[0], sizeof *path, PLAYERS_MAX);
    for (i = 0; i < a->n; i++)
        a->p[i].seen = 0;
    for (i = 0; i < n; i++) {
        const char *name = strrchr(path[i], '/');
        char leaf[EZ2_CARD_ID + 1];
        long long t, size;
        Player *p;

        if (!name || strlen(name + 1) != EZ2_CARD_ID + 4 ||
            strspn(name + 1, "0123456789abcdef") != EZ2_CARD_ID)
            continue;
        memcpy(leaf, name + 1, EZ2_CARD_ID);
        leaf[EZ2_CARD_ID] = 0;
        if (!(p = player_slot(a, leaf)))
            break;
        p->seen = 1;
        if (file_is(path[i], &t, &size) && (t != p->card_time || size != p->card_size)) {
            ez2_card c;

            if (ez2_card_load(path[i], &c)) {
                p->card = c;
                p->card_time = t;
                p->card_size = size;
            }
        }
        if (snprintf(path[i], sizeof path[i], "%s/%s.plays", dir, leaf) < (int)sizeof path[i] &&
            file_is(path[i], &t, &size) && (t != p->plays_time || size != p->plays_size)) {
            ez2_skill_book b;

            ez2_skill_init(&b);
            if (ez2_skill_load(path[i], &b)) {
                ez2_skill_free(&p->book);
                p->book = b;
                p->plays_time = t;
                p->plays_size = size;
            } else {
                ez2_skill_free(&b);
            }
        }
    }
    free(path);
    for (i = k = 0; i < a->n; i++) {
        if (a->p[i].seen)
            a->p[k++] = a->p[i];
        else
            ez2_skill_free(&a->p[i].book);
    }
    a->n = k;
}

static const Player *player_by(const ez2_phoneapi *a, const char *id, int by_leaf)
{
    int i;

    for (i = 0; id && id[0] && i < a->n; i++)
        if (a->p[i].card.name[0] && strcmp(by_leaf ? a->p[i].leaf : a->p[i].id, id) == 0)
            return &a->p[i];
    return 0;
}

static void put_who(Out *o, const Player *p)
{
    put(o, "\"id\":\"%s\",\"name\":", p->id);
    put_s(o, p->card.name);
}

/* As the song select last worked them out: the game's own numbers. */
static void put_ranks(Out *o, const Player *p)
{
    int m, any = 0;

    put(o, ",\"mode\":\"%s\",\"rank\":{",
        p->book.mode >= 0 && p->book.mode < EZ2_MODE_COUNT ? ez2_mode_name((ez2_mode)p->book.mode) : "");
    for (m = 0; m < EZ2_MODE_COUNT; m++) {
        const int max = p->book.max[m], pts = p->book.pts[m];

        if (!ez2_skill_mode((ez2_mode)m) || max <= 0 || pts <= 0)
            continue;
        put(o, "%s\"%s\":{\"pts\":%d,\"tier\":%d}", any++ ? "," : "", ez2_mode_name((ez2_mode)m), pts,
            ez2_skill_tier(pts, max, 0, 0));
    }
    put_n(o, "}", 1);
}

/* ---- the song being played -------------------------------------------------- */

static char *copy_of(const char *s)
{
    const size_t n = strlen(s) + 1;
    char *c = (char *)malloc(n);

    if (c)
        memcpy(c, s, n);
    return c;
}

/* The game has a player's settings: their file is the one to go by again. */
static void kept(ez2_phoneapi *a, const char *line)
{
    const char *err = 0;
    ez2_json *j = ez2_json_parse(line, strlen(line), &err);
    int i;

    if (!j)
        return;
    for (i = 0; i < WANTS; i++)
        if (a->want[i].leaf[0] && strcmp(a->want[i].leaf, ez2_json_str(j, "id", "")) == 0 &&
            a->want[i].n <= (int)ez2_json_num(j, "n", 0))
            a->want[i].leaf[0] = 0;
    for (i = 0; i < a->n; i++)          /* the same second and the same size are another file all the same */
        if (strcmp(a->p[i].leaf, ez2_json_str(j, "id", "")) == 0)
            a->p[i].card_time = -1;
    a->looked = 0;
    ez2_json_free(j);
}

static Seat *seat_of(ez2_phoneapi *a, const char *leaf, long long now)
{
    Seat *s = &a->seat[0];
    int i;

    for (i = 0; i < SEATS; i++)
        if (strcmp(a->seat[i].leaf, leaf) == 0)
            return &a->seat[i];
    for (i = 1; i < SEATS; i++)         /* the oldest */
        if (a->seat[i].at < s->at)
            s = &a->seat[i];
    memset(s, 0, sizeof *s);
    snprintf(s->leaf, sizeof s->leaf, "%s", leaf);
    s->at = now;
    return s;
}

static int is_leaf(const char *s) { return strlen(s) == EZ2_CARD_ID && strspn(s, "0123456789abcdef") == EZ2_CARD_ID; }

/* `{"ev":"door","side":1,"id":LEAF,"name":"ROGA"}`, with no id when it is closed, and
 * `{"ev":"seat","side":1,"id":LEAF,"is":"in"}`. */
static void door_or_seat(ez2_phoneapi *a, const char *line, long long now)
{
    const char *err = 0, *id;
    ez2_json *j = ez2_json_parse(line, strlen(line), &err);
    const int side = j ? (int)ez2_json_num(j, "side", 0) : 0;

    id = j ? ez2_json_str(j, "id", "") : "";
    if (side == 1 || side == 2) {
        if (strcmp(ez2_json_str(j, "ev", ""), "door") == 0) {
            Door *d = &a->door[side - 1];

            memset(d, 0, sizeof *d);
            if (is_leaf(id)) {
                memcpy(d->leaf, id, sizeof d->leaf);
                snprintf(d->name, sizeof d->name, "%.*s", EZ2_RANK_NAME, ez2_json_str(j, "name", ""));
                d->at = now;
            }
        } else if (is_leaf(id)) {
            Seat *s = seat_of(a, id, now);

            snprintf(s->is, sizeof s->is, "%.7s", ez2_json_str(j, "is", ""));
            s->side = side;
            s->at = now;
            s->turn = ++a->seats;
            a->looked = 0;              /* who is in may be new */
        }
    }
    ez2_json_free(j);
}

void ez2_phoneapi_hear(ez2_phoneapi *a, const char *line, long long now)
{
    const char *err = 0;
    ez2_json *j;
    char *c;

    if (line && (strncmp(line, "{\"ev\":\"door\"", 12) == 0 || strncmp(line, "{\"ev\":\"seat\"", 12) == 0)) {
        door_or_seat(a, line, now);
        return;
    }

    if (line && strncmp(line, "{\"ev\":\"kept\"", 12) == 0) {
        kept(a, line);
        return;
    }
    if (!line || strncmp(line, "{\"ev\":\"live\"", 12) != 0 || !(j = ez2_json_parse(line, strlen(line), &err)))
        return;
    if ((c = copy_of(line)) != 0) {
        free(a->live.line);
        a->live.line = c;
        a->live.turn++;
    }
    if (ez2_json_bool(j, "over", 0) && (c = copy_of(line)) != 0) {
        free(a->last[LAST - 1].line);
        memmove(a->last + 1, a->last, (LAST - 1) * sizeof a->last[0]);
        a->last[0].line = c;
        a->last[0].at = now;
    }
    ez2_json_free(j);
}

/* One of the game's lines, without its braces: field by field, as it names the players by
 * their files. */
static void put_live(ez2_phoneapi *a, Out *o, const char *line)
{
    const char *err = 0, *key;
    ez2_json *j = line ? ez2_json_parse(line, strlen(line), &err) : 0;
    const ez2_json *sides, *s;
    int m, n = 0;

    put_n(o, "\"at\":", 5);
    put_s(o, j ? ez2_json_str(j, "at", "idle") : "idle");
    if (!j)
        return;
    key = ez2_json_str(j, "song", "");
    m = (int)ez2_mode_from_name(ez2_json_str(j, "mode", ""));
    if (m != EZ2_MODE_UNKNOWN)
        put(o, ",\"mode\":\"%s\"", ez2_mode_name((ez2_mode)m));
    if (key[0]) {
        const ez2_songdb *db = listed(m) ? songs_of(a, m) : 0;
        const ez2_song_entry *e = db ? ez2_songdb_find(db, key) : 0;

        put_n(o, ",\"song\":{", 9);
        if (e) {
            put_song(o, e);
        } else {
            put_n(o, "\"key\":", 6);
            put_s(o, key);
            put_n(o, ",\"title\":", 9);
            put_s(o, key);
        }
        put(o, "},\"pos\":%.3f", ez2_json_num(j, "pos", 0.0));
    }
    put_n(o, ",\"sides\":[", 10);
    sides = ez2_json_get(j, "sides");
    for (s = sides ? sides->first : 0; s; s = s->next) {
        const Player *p = player_by(a, ez2_json_str(s, "id", ""), 1);

        put(o, "%s{\"side\":%d,", n++ ? "," : "", (int)ez2_json_num(s, "side", 1));
        if (p) {
            put_who(o, p);
        } else {
            put_n(o, "\"name\":", 7);
            put_s(o, ez2_json_str(s, "name", ""));
        }
        if (ez2_json_get(s, "score"))
            put(o, ",\"tier\":%d,\"lv\":%d,\"score\":%ld,\"combo\":%ld,\"max\":%ld,\"rate\":%.2f,\"gauge\":%.3f,"
                   "\"failed\":%d,\"grade\":%d,\"all\":%d",
                (int)ez2_json_num(s, "tier", 0), (int)ez2_json_num(s, "lv", 0), (long)ez2_json_num(s, "score", 0),
                (long)ez2_json_num(s, "combo", 0), (long)ez2_json_num(s, "max", 0), ez2_json_num(s, "rate", 0),
                ez2_json_num(s, "gauge", 0), (int)ez2_json_num(s, "failed", 0), (int)ez2_json_num(s, "grade", 0),
                (int)ez2_json_num(s, "all", 0));
        put_n(o, "}", 1);
    }
    put_n(o, "]", 1);
    ez2_json_free(j);
}

/* ---- the requests ------------------------------------------------------------ */

static int hex(int c) { return c >= '0' && c <= '9' ? c - '0' : (c |= 32) >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* `name`'s value in `a=b&c=d`, decoded; "" without it or when it does not fit. */
static void arg(const char *q, const char *name, char *out, size_t cap)
{
    const size_t k = strlen(name);
    size_t n = 0;

    out[0] = 0;
    for (; q && *q; q = strchr(q, '&') ? strchr(q, '&') + 1 : 0) {
        if (strncmp(q, name, k) != 0 || q[k] != '=')
            continue;
        for (q += k + 1; *q && *q != '&'; q++) {
            int c = (unsigned char)*q;

            if (c == '+')
                c = ' ';
            if (c == '%' && hex(q[1]) >= 0 && hex(q[2]) >= 0) {
                c = hex(q[1]) * 16 + hex(q[2]);
                q += 2;
            }
            if (!c || n + 1 >= cap) {
                out[0] = 0;
                return;
            }
            out[n++] = (char)c;
        }
        out[n] = 0;
        return;
    }
}

static int mode_arg(const char *q)
{
    char b[32];
    int m;

    arg(q, "mode", b, sizeof b);
    m = (int)ez2_mode_from_name(b);
    return m >= 0 && m < EZ2_MODE_COUNT && listed(m) ? m : -1;
}

static void hello(ez2_phoneapi *a, Out *o)
{
    int m, n = 0;

    put(o, "{\"game\":\"EZ2PORT\",\"proto\":%d,\"build\":", EZ2_PHONE_PROTO);
    put_s(o, a->build);
    if (a->machine[0])
        put(o, ",\"machine\":\"%s\"", a->machine);
    put_n(o, ",\"modes\":[", 10);
    for (m = 0; m < EZ2_MODE_COUNT; m++)
        if (listed(m) && a->root[0])
            put(o, "%s\"%s\"", n++ ? "," : "", ez2_mode_name((ez2_mode)m));
    put_n(o, "]}", 2);
}

static void live(ez2_phoneapi *a, Out *o, const char *q, long long now)
{
    char b[32];
    int i, n = 0;

    arg(q, "since", b, sizeof b);
    put(o, "{\"turn\":%u", a->live.turn);
    if (b[0] && strtoul(b, 0, 10) == a->live.turn) {
        put_n(o, ",\"same\":1}", 10);
        return;
    }
    put_n(o, ",", 1);
    put_live(a, o, a->live.line);
    put_n(o, ",\"last\":[", 9);
    for (i = 0; i < LAST && a->last[i].line; i++) {
        put(o, "%s{\"ago\":%lld,", n++ ? "," : "", now > a->last[i].at ? now - a->last[i].at : 0);
        put_live(a, o, a->last[i].line);
        put_n(o, "}", 1);
    }
    put_n(o, "]}", 2);
}

static void songs(const ez2_songdb *db, Out *o)
{
    int i, t, n = 0;

    put_n(o, "{\"songs\":[", 10);
    for (i = 0; i < db->count; i++) {
        for (t = 0; t < EZ2_SONGDB_STEPS && db->entries[i].steps[t].level <= 0; t++)
            ;
        if (t == EZ2_SONGDB_STEPS)
            continue;
        another(o, &n);
        put_n(o, "{", 1);
        put_song(o, &db->entries[i]);
        put_n(o, "}", 1);
    }
    put_n(o, "]}", 2);
}

static void grades_look(ez2_phoneapi *a)
{
    char path[2048];
    long long t, size;

    if (!ez2_cfgfile("rankgrades.txt", path, sizeof path) || !file_is(path, &t, &size) || t + size == a->grades_time)
        return;
    ez2_rankgrades_free(&a->grades);
    ez2_rankgrades_load(&a->grades, path);
    a->grades_time = t + size;
}

static int by_score(const void *x, const void *y)
{
    const ez2_skill_play *const *a = (const ez2_skill_play *const *)x, *const *b = (const ez2_skill_play *const *)y;

    return (*a)->score != (*b)->score ? ((*a)->score < (*b)->score ? 1 : -1) : (*b)->ach - (*a)->ach;
}

static void song(ez2_phoneapi *a, Out *o, int m, const ez2_song_entry *e)
{
    const char *mode = ez2_mode_name((ez2_mode)m);
    const ez2_skill_play **of = (const ez2_skill_play **)malloc((size_t)(a->n + 1) * sizeof *of);
    int t, i, k, n = 0;

    grades_look(a);
    put_n(o, "{", 1);
    put_song(o, e);
    put_n(o, ",\"charts\":[", 11);
    for (t = 0; t < EZ2_SONGDB_STEPS; t++) {
        ez2_ranking r;
        int got = 0;

        if (e->steps[t].level <= 0)
            continue;
        put(o, "%s{\"tier\":%d,\"lv\":%d,\"machine\":[", n++ ? "," : "", t, e->steps[t].level);
        ez2_ranking_load(a->root, mode, e->key, t, &r);
        for (i = 0; i < EZ2_RANK_SLOTS; i++) {
            char name[EZ2_RANK_NAME + 1];

            if (r.slots[i].score <= 0)
                continue;
            snprintf(name, sizeof name, "%s", r.slots[i].name);
            for (k = (int)strlen(name); k > 0 && name[k - 1] == ' '; )
                name[--k] = 0;
            another(o, &got);
            put_n(o, "{\"name\":", 8);
            put_s(o, name);
            put(o, ",\"score\":%d,\"grade\":%d}", r.slots[i].score,
                ez2_rankgrades_of(&a->grades, mode, e->key, t, r.slots[i].score));
        }
        put_n(o, "],\"players\":[", 13);
        for (i = k = 0; of && i < a->n; i++)
            if (a->p[i].card.name[0] &&
                (of[k] = ez2_skill_find(&a->p[i].book, (ez2_mode)m, e->key, t)) != 0)
                k++;
        if (of)
            qsort((void *)of, (size_t)k, sizeof *of, by_score);
        for (i = 0; i < k; i++) {
            int w;

            for (w = 0; w < a->n && !(of[i] >= a->p[w].book.p && of[i] < a->p[w].book.p + a->p[w].book.n); w++)
                ;
            put_n(o, i ? ",{" : "{", i ? 2 : 1);
            put_who(o, &a->p[w]);
            put(o, ",\"score\":%d,\"grade\":%d,\"ach\":%d,\"all\":%d}", of[i]->score, of[i]->grade, of[i]->ach,
                of[i]->all);
        }
        put_n(o, "]}", 2);
    }
    put_n(o, "]}", 2);
    free((void *)of);
}

static void players(ez2_phoneapi *a, Out *o)
{
    int i, n = 0;

    put_n(o, "{\"players\":[", 12);
    for (i = 0; i < a->n; i++) {
        if (!a->p[i].card.name[0])
            continue;
        another(o, &n);
        put_n(o, "{", 1);
        put_who(o, &a->p[i]);
        put_ranks(o, &a->p[i]);
        put(o, ",\"stages\":%d}", a->p[i].card.stages);
    }
    put_n(o, "]}", 2);
}

static void player(ez2_phoneapi *a, Out *o, const Player *p, int m)
{
    const ez2_songdb *db;
    int i, n = 0;

    if (m < 0)
        m = p->book.mode >= 0 && p->book.mode < EZ2_MODE_COUNT && listed(p->book.mode) ? p->book.mode : EZ2_MODE_STREET;
    put_n(o, "{", 1);
    put_who(o, p);
    put_ranks(o, p);
    put(o, ",\"stages\":%d,\"rivals\":[", p->card.stages);
    for (i = 0; i < EZ2_CARD_RIVALS; i++) {
        const Player *q = player_by(a, p->card.rival[i], 1);

        if (!q)
            continue;
        another(o, &n);
        put_n(o, "{", 1);
        put_who(o, q);
        put_n(o, "}", 1);
    }
    put(o, "],\"of\":{\"mode\":\"%s\"", ez2_mode_name((ez2_mode)m));
    if ((db = songs_of(a, m)) != 0 && ez2_skill_mode((ez2_mode)m)) {
        ez2_skill_rank *r = (ez2_skill_rank *)malloc(sizeof *r);

        if (r) {
            int pct = 0, next = 0, tier;

            ez2_skill_work_out(&p->book, (ez2_mode)m, db, r);
            tier = ez2_skill_tier(r->pts, r->max, &pct, &next);
            put(o, ",\"pts\":%d,\"tier\":%d,\"pct\":%d,\"next\":%d,\"hot\":%d,\"rows\":[", r->pts, tier, pct, next, r->classic);
            for (i = 0; i < r->n; i++) {
                put_n(o, i ? ",{\"key\":" : "{\"key\":", i ? 8 : 7);
                put_s(o, r->row[i].key);
                put(o, ",\"tier\":%d,\"lv\":%d,\"ach\":%d,\"pts\":%d}", r->row[i].tier, r->row[i].level, r->row[i].ach,
                    r->row[i].pts);
            }
            put_n(o, "]", 1);
            free(r);
        }
    }
    put_n(o, ",\"plays\":[", 10);
    for (i = n = 0; i < p->book.n; i++) {
        const ez2_skill_play *q = &p->book.p[i];

        if (q->mode != m)
            continue;
        another(o, &n);
        put_n(o, "{\"key\":", 7);
        put_s(o, q->key);
        put(o, ",\"tier\":%d,\"score\":%d,\"grade\":%d,\"ach\":%d,\"all\":%d}", q->tier, q->score, q->grade, q->ach, q->all);
    }
    put_n(o, "],\"fails\":[", 11);
    for (i = n = 0; i < p->book.nfail; i++) {
        const ez2_skill_fail *q = &p->book.fail[i];

        if (q->mode != m)
            continue;
        another(o, &n);
        put_n(o, "{\"key\":", 7);
        put_s(o, q->key);
        put(o, ",\"tier\":%d}", q->tier);
    }
    put_n(o, "],\"recent\":[", 12);
    for (i = 0; i < EZ2_CARD_RECENT && p->card.recent[m][i][0]; i++) {
        if (i)
            put_n(o, ",", 1);
        put_s(o, p->card.recent[m][i]);
    }
    put_n(o, "]}}", 3);
}

/* Whose card a phone is, and under which file's name: an added one has its own. */
static const Player *who_is(const ez2_phoneapi *a, const char *q, char by[EZ2_CARD_ID + 1])
{
    char who[65], is[65], leaf[64];
    int i, k;

    arg(q, "who", who, sizeof who);
    for (i = 0; who[0] && i < a->n; i++) {
        const Player *p = &a->p[i];

        if (!p->card.name[0])
            continue;
        for (k = -1; k < EZ2_CARD_ALSO; k++) {
            if (k < 0)
                snprintf(leaf, sizeof leaf, "%s", p->leaf);
            else if (!p->card.also[k][0] || !ez2_card_leaf(p->card.also[k], leaf, sizeof leaf))
                continue;
            ez2_phoneapi_who(leaf, is);
            if (strcmp(is, who) == 0) {
                snprintf(by, EZ2_CARD_ID + 1, "%.*s", EZ2_CARD_ID, leaf);
                return p;
            }
        }
    }
    return 0;
}

/* A player and their rivals, those that are here. */
#define KEPT (1 + EZ2_CARD_RIVALS)
static int kept_of(const ez2_phoneapi *a, const Player *p, const Player *of[KEPT])
{
    int i, n = 1;

    of[0] = p;
    for (i = 0; i < EZ2_CARD_RIVALS; i++)
        if ((of[n] = player_by(a, p->card.rival[i], 1)) != 0)
            n++;
    return n;
}

/* Another one when /api/keep would say something else. */
static void stamp_of(const ez2_phoneapi *a, const Player *p, char out[WEB_ID + 1])
{
    const Player *of[KEPT];
    char b[1024], sub[64], path[2048], sum[65];
    long long t = 0, size = 0;
    int i, k, n = kept_of(a, p, of);

    snprintf(sub, sizeof sub, "cards/%s.results", p->leaf);
    if (ez2_cfgfile(sub, path, sizeof path))
        file_is(path, &t, &size);
    k = snprintf(b, sizeof b, "%s/%lld/%lld", a->build, t, size);
    for (i = 0; i < n; i++)
        k += snprintf(b + k, sizeof b - (size_t)k, "/%s/%lld/%lld/%lld/%lld", of[i]->id, of[i]->card_time,
                      of[i]->card_size, of[i]->plays_time, of[i]->plays_size);
    ez2_sha256_hex(b, (size_t)k, sum);
    memcpy(out, sum, WEB_ID);
    out[WEB_ID] = 0;
}

static const Door *door_of(const ez2_phoneapi *a, const char *who, long long now, int *side)
{
    char is[65];
    int i;

    for (i = 0; who[0] && i < 2; i++) {
        const Door *d = &a->door[i];

        if (!d->leaf[0] || now - d->at > DOOR_FOR || now < d->at)
            continue;
        ez2_phoneapi_who(d->leaf, is);
        if (strcmp(is, who) == 0) {
            *side = i + 1;
            return d;
        }
    }
    return 0;
}

static void me(const ez2_phoneapi *a, Out *o, const char *q, long long now)
{
    char by[EZ2_CARD_ID + 1], is[65], who[65];
    const Player *p = who_is(a, q, by);
    const Door *d;
    const Seat *last = 0;
    int i, n = 0, side = 0;

    arg(q, "who", who, sizeof who);
    put_n(o, "{", 1);
    if (p) {
        another(o, &n);
        put_who(o, p);
        stamp_of(a, p, is);
        put(o, ",\"stamp\":\"%.*s\"", WEB_ID, is);
    }
    if ((d = door_of(a, who, now, &side)) != 0) {
        another(o, &n);
        put(o, "\"door\":{\"side\":%d,\"name\":", side);
        put_s(o, d->name);
        put_n(o, "}", 1);
    }
    /* one that came by the code has two: the code's own, and the player's it was for */
    for (i = 0; who[0] && i < SEATS; i++) {
        const Seat *s = &a->seat[i];

        if (!s->leaf[0] || now - s->at > SEAT_FOR || (last && s->turn < last->turn))
            continue;
        ez2_phoneapi_who(s->leaf, is);
        if (strcmp(is, who) == 0 || (p && strcmp(p->leaf, s->leaf) == 0))
            last = s;
    }
    if (last) {
        another(o, &n);
        put(o, "\"seat\":{\"side\":%d,\"is\":", last->side);
        put_s(o, last->is);
        put_n(o, "}", 1);
    }
    put_n(o, "}", 1);
}

/* ---- the settings ----------------------------------------------------------- */

static void unhex(const char *s, unsigned char *out, int n)
{
    for (; n--; s += 2)
        *out++ = (unsigned char)(hex(s[0]) * 16 + hex(s[1]));
}

void ez2_phoneapi_sign(const char *leaf16, const char *what, size_t n, char out[65])
{
    unsigned char *b = (unsigned char *)malloc(64 + n + 32), in[32];
    char sum[65];
    int i;

    out[0] = 0;
    if (!b)
        return;
    memset(b, 0x36, 64);
    for (i = 0; i < 16 && leaf16[i]; i++)
        b[i] ^= (unsigned char)leaf16[i];
    memcpy(b + 64, what, n);
    ez2_sha256_hex(b, 64 + n, sum);
    unhex(sum, in, 32);
    for (i = 0; i < 64; i++)
        b[i] = 0x5c;
    for (i = 0; i < 16 && leaf16[i]; i++)
        b[i] ^= (unsigned char)leaf16[i];
    memcpy(b + 64, in, 32);
    ez2_sha256_hex(b, 96, out);
    free(b);
}

static Want *want_of(ez2_phoneapi *a, const char *leaf, int make, long long now)
{
    Want *w = 0;
    int i;

    for (i = 0; i < WANTS; i++) {
        if (a->want[i].leaf[0] && (now - a->want[i].at > WANT_FOR || now < a->want[i].at))
            a->want[i].leaf[0] = 0;
        if (a->want[i].leaf[0] && strcmp(a->want[i].leaf, leaf) == 0)
            return &a->want[i];
        if (!a->want[i].leaf[0] && !w)
            w = &a->want[i];
    }
    if (!make || !w)
        return 0;
    memset(w, 0, sizeof *w);
    snprintf(w->leaf, sizeof w->leaf, "%s", leaf);
    return w;
}

static const char *new_nonce(ez2_phoneapi *a, long long now)
{
    const int at = (int)(a->nonces % NONCES);
    char b[256], sum[65];
    const int n = snprintf(b, sizeof b, "EZ2PORT nonce/%s/%lld/%llu", a->secret, now, a->nonces++);

    ez2_sha256_hex(b, n > 0 && n < (int)sizeof b ? (size_t)n : 0, sum);
    memcpy(a->nonce[at].is, sum, 32);
    a->nonce[at].is[32] = 0;
    a->nonce[at].at = now;
    return a->nonce[at].is;
}

static void settings(ez2_phoneapi *a, Out *o, const Player *p, long long now)
{
    const Want *w = want_of(a, p->leaf, 0, now);
    ez2_card c = p->card;
    const char *key;
    int i, v, lo, hi;

    for (i = 0; w && i < w->sets; i++)
        ez2_card_set(&c, w->set[i].key, w->set[i].v);
    ez2_covers_clamp(&c.covers);
    put_n(o, "{", 1);
    put_who(o, p);
    put(o, ",\"nonce\":\"%s\",\"waits\":%d,\"covers\":[", new_nonce(a, now), w != 0);
    for (i = 0; i < EZ2_COVER_DESIGNS; i++) {
        put_n(o, ",", i ? 1 : 0);
        put_s(o, ez2_cover_name(i));
    }
    put_n(o, "],\"set\":{", 9);
    for (i = 0; (key = ez2_card_setting(&c, i, &v, &lo, &hi)) != 0; i++)
        put(o, "%s\"%s\":[%d,%d,%d]", i ? "," : "", key, v, lo, hi);
    put_n(o, "}}", 2);
}

/* `q`: signed by `by`, and never seen before? */
static int signed_by(ez2_phoneapi *a, const char *by, const char *q, long long now)
{
    const char *sig = strstr(q, "&sig=");
    char is[65], nonce[40];
    int i, off = 0;

    arg(q, "nonce", nonce, sizeof nonce);
    if (!sig || strlen(sig + 5) != 64 || strlen(nonce) != 32)
        return 0;
    ez2_phoneapi_sign(by, q, (size_t)(sig - q), is);
    for (i = 0; i < 64; i++)
        off |= is[i] ^ sig[5 + i];
    if (off || !is[0])
        return 0;
    for (i = 0; i < NONCES; i++)
        if (strcmp(a->nonce[i].is, nonce) == 0) {
            const long long age = now - a->nonce[i].at;

            a->nonce[i].is[0] = 0;
            return age >= 0 && age <= NONCE_FOR;
        }
    return 0;
}

/* All of it or nothing. */
static int set(ez2_phoneapi *a, const Player *p, const char *by, const char *q, long long now)
{
    ez2_card c = p->card;
    const char *key;
    char b[16];
    Want *w;
    int i, k, v, lo, hi, n = 0;

    if (!signed_by(a, by, q, now))
        return 0;
    for (i = 0; (key = ez2_card_setting(&p->card, i, &v, &lo, &hi)) != 0; i++) {
        arg(q, key, b, sizeof b);
        if (!b[0])
            continue;
        if (strspn(b, "0123456789") != strlen(b) || strlen(b) > 5 || !ez2_card_set(&c, key, atoi(b)))
            return 0;
        n++;
    }
    if (!n || !(w = want_of(a, p->leaf, 1, now)))
        return 0;
    for (i = 0; (key = ez2_card_setting(&p->card, i, &v, &lo, &hi)) != 0; i++) {
        arg(q, key, b, sizeof b);
        for (k = 0; k < w->sets && strcmp(w->set[k].key, key) != 0; k++)
            ;
        if (!b[0] || k == WANT_MAX)
            continue;
        snprintf(w->set[k].key, sizeof w->set[k].key, "%s", key);
        w->set[k].v = atoi(b);
        w->sets += k == w->sets;
    }
    w->at = now;
    w->n = ++a->wants;
    w->told = 0;
    return 1;
}

/* ---- a phone signs in ----------------------------------------------------------- */

static void half(const ez2_phoneapi *a, unsigned char mine[32])
{
    char b[256], sum[65];
    const int n = snprintf(b, sizeof b, "EZ2PORT exchange/%s", a->secret);

    ez2_sha256_hex(b, n > 0 && n < (int)sizeof b ? (size_t)n : 0, sum);
    unhex(sum, mine, 32);
}

/* What a phone needs before it asks to sign in: a number to sign over, and this machine's
 * half of the secret that hides the card's file name, for one that is new here. */
static void door(ez2_phoneapi *a, Out *o, long long now)
{
    unsigned char mine[32];

    if (!a->pub[0] && a->secret[0]) {
        half(a, mine);
        ez2_dh_public(mine, a->pub);
    }
    put(o, "{\"nonce\":\"%s\",\"pub\":\"", new_nonce(a, now));
    put_n(o, a->pub, strlen(a->pub));
    put_n(o, "\"}", 2);
}

/* The file name that a new phone sends: 16 hex digits under 16 others, which are made of
 * the secret both have and the request's own number. */
static int unbox(const ez2_phoneapi *a, const char *q, char leaf[EZ2_CARD_ID + 1])
{
    unsigned char mine[32];
    char pub[EZ2_DH_HEX + 1], box[EZ2_CARD_ID + 1], nonce[40], both[EZ2_DH_HEX + 1], sum[65], *b;
    int i;

    arg(q, "pub", pub, sizeof pub);
    arg(q, "box", box, sizeof box);
    arg(q, "nonce", nonce, sizeof nonce);
    if (!a->secret[0] || !is_leaf(box) || !(b = (char *)malloc(EZ2_DH_HEX + 80)))
        return 0;
    half(a, mine);
    i = ez2_dh_shared(mine, pub, both);
    if (i)
        ez2_sha256_hex(b, (size_t)snprintf(b, EZ2_DH_HEX + 80, "EZ2PORT new/%s/%s", nonce, both), sum);
    free(b);
    for (; i && i <= EZ2_CARD_ID; i++)
        leaf[i - 1] = "0123456789abcdef"[hex(box[i - 1]) ^ hex(sum[i - 1])];
    leaf[EZ2_CARD_ID] = 0;
    return i > 0;
}

static int has_nonce(const ez2_phoneapi *a, const char *q)
{
    char b[40];
    int i;

    arg(q, "nonce", b, sizeof b);
    for (i = 0; b[0] && i < NONCES; i++)
        if (strcmp(a->nonce[i].is, b) == 0)
            return 1;
    return 0;
}

/* To the game it goes: it asks whoever stands there, and says what came of it (Seat). */
static int sign_in(ez2_phoneapi *a, const char *q, long long now)
{
    char by[EZ2_CARD_ID + 1], who[65], is[65], name[EZ2_RANK_NAME + 1] = "", code[8] = "", b[64];
    const Player *p = who_is(a, q, by);
    const Door *d = 0;
    int side, at = 0;
    Seat *s;

    if (!has_nonce(a, q) || a->nplays == (int)(sizeof a->plays / sizeof a->plays[0]))
        return 0;
    arg(q, "who", who, sizeof who);
    arg(q, "side", b, sizeof b);
    side = b[0] && !b[1] ? b[0] - '0' : 0;
    if ((d = door_of(a, who, now, &at)) != 0)
        side = at;
    if (!p && d) {
        memcpy(by, d->leaf, sizeof by);
    } else if (!p) {
        if (!unbox(a, q, by))
            return 0;
        ez2_phoneapi_who(by, is);
        if (strcmp(is, who) != 0)
            return 0;
    }
    if ((side != 1 && side != 2) || !signed_by(a, by, q, now))
        return 0;
    if (!p) {
        arg(q, "name", b, sizeof b);
        ez2_card_name(b, name);
        arg(q, "code", code, sizeof code);
        if (code[0] && (!d || strlen(code) != 6 || strspn(code, "0123456789") != 6))
            return 0;
        if (!name[0] && !code[0] && !(d && d->name[0]))
            return 0;
    }
    snprintf(a->plays[a->nplays++], sizeof a->plays[0],
             "{\"ev\":\"play\",\"id\":\"%s\",\"side\":%d,\"new\":%d,\"door\":%d,\"name\":\"%s\",\"code\":\"%s\"}\n",
             p ? p->leaf : by, side, !p, d != 0, name, code);
    s = seat_of(a, p ? p->leaf : by, now);
    snprintf(s->is, sizeof s->is, "sent");
    s->side = side;
    s->at = now;
    s->turn = ++a->seats;
    return 1;
}

int ez2_phoneapi_tell(ez2_phoneapi *a, char *line, size_t cap)
{
    int i, k;

    if (a->nplays) {
        const int n = snprintf(line, cap, "%s", a->plays[0]);

        memmove(a->plays[0], a->plays[1], (size_t)--a->nplays * sizeof a->plays[0]);
        return n > 0 && (size_t)n < cap;
    }

    for (i = 0; i < WANTS; i++) {
        Want *w = &a->want[i];
        int n;

        if (!w->leaf[0] || w->told)
            continue;
        w->told = 1;
        n = snprintf(line, cap, "{\"ev\":\"set\",\"id\":\"%s\",\"n\":%d", w->leaf, w->n);
        for (k = 0; k < w->sets && n > 0 && (size_t)n < cap; k++)
            n += snprintf(line + n, cap - (size_t)n, ",\"%s\":%d", w->set[k].key, w->set[k].v);
        if (n > 0 && (size_t)n + 3 <= cap) {
            memcpy(line + n, "}\n", 3);
            return 1;
        }
    }
    return 0;
}

/* ---- the last results ---------------------------------------------------------- */

/* The game's file as it is, a line a play: each is JSON already, and looked at no further
 * than that. */
static void results(Out *o, const Player *p)
{
    char sub[64], path[2048], *all, *line, *next;
    size_t n;
    int got = 0;

    put_n(o, "{\"results\":[", 12);
    snprintf(sub, sizeof sub, "cards/%s.results", p->leaf);
    if (ez2_cfgfile(sub, path, sizeof path) && (all = (char *)ez2_file_read(path, &n)) != 0) {
        char *text = (char *)malloc(n + 1);

        if (text) {
            memcpy(text, all, n);
            text[n] = 0;
            for (line = text; line && *line; line = next) {
                const char *err = 0;
                ez2_json *j;

                if ((next = strchr(line, '\n')) != 0)
                    *next++ = 0;
                if (line[0] != '{' || !(j = ez2_json_parse(line, strlen(line), &err)))
                    continue;
                ez2_json_free(j);
                another(o, &got);
                put_n(o, line, strcspn(line, "\r"));
            }
            free(text);
        }
        free(all);
    }
    put_n(o, "]}", 2);
}

/* ---- what a phone keeps ----------------------------------------------------------
 * A player's scores and their rivals', for when there is no game to ask: the answers that
 * /api/player and /api/results give, with the songs that are in them and no others. */

static void mark(ez2_phoneapi *a, unsigned char *in[EZ2_MODE_COUNT], int m, const char *key)
{
    const ez2_songdb *db = m >= 0 && m < EZ2_MODE_COUNT && listed(m) ? songs_of(a, m) : 0;
    const ez2_song_entry *e = db && key[0] ? ez2_songdb_find(db, key) : 0;

    if (e && (in[m] || (in[m] = (unsigned char *)calloc((size_t)db->count, 1)) != 0))
        in[m][e - db->entries] = 1;
}

static int has_any(const Player *p, int m)
{
    int i;

    for (i = 0; i < p->book.n; i++)
        if (p->book.p[i].mode == m)
            return 1;
    for (i = 0; i < p->book.nfail; i++)
        if (p->book.fail[i].mode == m)
            return 1;
    return p->card.recent[m][0][0] != 0;
}

static void keep(ez2_phoneapi *a, Out *o, const Player *p, long long now)
{
    unsigned char *in[EZ2_MODE_COUNT] = { 0 };
    const Player *of[KEPT];
    const ez2_json *r;
    const char *err = 0;
    ez2_json *j;
    Out last = { 0, 0, 0, 0 };
    char is[WEB_ID + 1];
    int i, k, m, n, got, some;

    n = kept_of(a, p, of);
    stamp_of(a, p, is);
    results(&last, p);
    for (i = 0; i < n; i++) {
        for (k = 0; k < of[i]->book.n; k++)
            mark(a, in, of[i]->book.p[k].mode, of[i]->book.p[k].key);
        for (k = 0; k < of[i]->book.nfail; k++)
            mark(a, in, of[i]->book.fail[k].mode, of[i]->book.fail[k].key);
        for (m = 0; m < EZ2_MODE_COUNT; m++)
            for (k = 0; k < EZ2_CARD_RECENT && of[i]->card.recent[m][k][0]; k++)
                mark(a, in, m, of[i]->card.recent[m][k]);
    }
    j = last.bad ? 0 : ez2_json_parse(last.s, last.n, &err);
    for (r = j && ez2_json_get(j, "results") ? ez2_json_get(j, "results")->first : 0; r; r = r->next)
        mark(a, in, (int)ez2_mode_from_name(ez2_json_str(r, "mode", "")), ez2_json_str(r, "key", ""));
    ez2_json_free(j);

    put(o, "{\"machine\":\"%s\",\"stamp\":\"%s\",\"at\":%lld,\"me\":{", a->machine, is, now);
    put_who(o, p);
    put_n(o, "},\"songs\":{", 11);
    for (m = some = 0; m < EZ2_MODE_COUNT; m++) {
        const ez2_songdb *db = in[m] ? songs_of(a, m) : 0;

        if (!db)
            continue;
        put(o, "%s\"%s\":[", some++ ? "," : "", ez2_mode_name((ez2_mode)m));
        for (i = got = 0; i < db->count; i++) {
            if (!in[m][i])
                continue;
            another(o, &got);
            put_n(o, "{", 1);
            put_song(o, &db->entries[i]);
            put_n(o, "}", 1);
        }
        put_n(o, "]", 1);
    }
    put_n(o, "},\"players\":{", 13);
    for (i = 0; i < n; i++) {
        put(o, "%s\"%s\":{", i ? "," : "", of[i]->id);
        for (m = some = 0; m < EZ2_MODE_COUNT; m++) {
            if (!listed(m) || !has_any(of[i], m))
                continue;
            put(o, "%s\"%s\":", some++ ? "," : "", ez2_mode_name((ez2_mode)m));
            player(a, o, of[i], m);
        }
        put_n(o, "}", 1);
    }
    put_n(o, "},\"results\":", 12);
    if (last.bad)
        o->bad = 1;
    else
        put_n(o, last.s, last.n);
    put_n(o, "}", 1);
    free(last.s);
    for (m = 0; m < EZ2_MODE_COUNT; m++)
        free(in[m]);
}

/* ---- the disc ----------------------------------------------------------------- */

static void le(unsigned char *p, unsigned v, int n) { for (; n--; v >>= 8) *p++ = (unsigned char)v; }

/* As a 24-bit BMP, which every browser reads and nothing has to be made for. */
static int disc(ez2_phoneapi *a, const ez2_song_entry *e, int tier, ez2_phonereply *r)
{
    char path[2048] = "", ref[96];
    unsigned char *raw, *out;
    ez2_image im;
    size_t n, row;
    int x, y, ok;

    if (!ez2_usersongs_asset(e->key, "Disc", path, sizeof path)) {
        static const char *const end[EZ2_SONGDB_STEPS] = { "", "-hd", "-shd", "-ex" };

        for (ok = 0; !ok && tier >= 0; tier = tier ? 0 : -1) {
            snprintf(ref, sizeof ref, "system\\disc\\%s%s.abm", e->key, end[tier]);
            ok = ez2_vfs_resolve(a->root, ref, path, sizeof path);
        }
        if (!ok)
            return 0;
    }
    if (!(raw = ez2_file_read(path, &n)))
        return 0;
    ok = ez2_abm_decode(raw, n, &im) == 0;
    free(raw);
    if (!ok)
        return 0;
    row = ((size_t)im.width * 3 + 3) & ~(size_t)3;
    r->n = 54 + row * (size_t)im.height;
    if (im.width > 2048 || im.height > 2048 || !(out = (unsigned char *)calloc(1, r->n))) {
        ez2_image_free(&im);
        return 0;
    }
    memcpy(out, "BM", 2);
    le(out + 2, (unsigned)r->n, 4);
    le(out + 10, 54, 4);
    le(out + 14, 40, 4);
    le(out + 18, (unsigned)im.width, 4);
    le(out + 22, (unsigned)im.height, 4);
    le(out + 26, 1, 2);
    le(out + 28, 24, 2);
    for (y = 0; y < im.height; y++)
        for (x = 0; x < im.width; x++) {
            const unsigned char *s = im.rgba + 4 * ((size_t)(im.height - 1 - y) * (size_t)im.width + (size_t)x);
            unsigned char *d = out + 54 + row * (size_t)y + 3 * (size_t)x;

            d[0] = s[2];
            d[1] = s[1];
            d[2] = s[0];
        }
    ez2_image_free(&im);
    r->body = (char *)out;
    r->type = "image/bmp";
    return 1;
}

/* ---- */

void ez2_phoneapi_ask(ez2_phoneapi *a, const char *target, long long now, ez2_phonereply *r)
{
    const char *q = strchr(target, '?');
    const size_t n = q ? (size_t)(q - target) : strlen(target);
    const ez2_songdb *db;
    const ez2_song_entry *e;
    Out o = { 0, 0, 0, 0 };
    char key[64];
    int m;

#define IS(path) (n == sizeof path - 1 && memcmp(target, path, n) == 0)
    memset(r, 0, sizeof *r);
    r->status = 200;
    r->type = "application/json; charset=utf-8";
    q = q ? q + 1 : "";
    players_look(a, now);
    if (IS("/api/hello")) {
        hello(a, &o);
    } else if (IS("/api/live")) {
        live(a, &o, q, now);
    } else if (IS("/api/players")) {
        players(a, &o);
    } else if (IS("/api/player")) {
        const Player *p;

        arg(q, "id", key, sizeof key);
        if ((p = player_by(a, key, 0)) != 0)
            player(a, &o, p, mode_arg(q));
        else
            r->status = 404;
    } else if (IS("/api/me")) {
        me(a, &o, q, now);
    } else if (IS("/api/door")) {
        door(a, &o, now);
    } else if (IS("/api/play")) {
        if (sign_in(a, q, now))
            put_n(&o, "{\"ok\":1}", 8);
        else
            r->status = 404;
    } else if (IS("/api/results") || IS("/api/keep")) {
        const Player *p;

        arg(q, "id", key, sizeof key);
        if ((p = player_by(a, key, 0)) != 0 && IS("/api/keep"))
            keep(a, &o, p, now);
        else if (p)
            results(&o, p);
        else
            r->status = 404;
    } else if (IS("/api/settings") || IS("/api/set")) {
        char by[EZ2_CARD_ID + 1];
        const Player *p = who_is(a, q, by);

        if (p && IS("/api/settings"))
            settings(a, &o, p, now);
        else if (p && set(a, p, by, q, now))
            put_n(&o, "{\"ok\":1}", 8);
        else
            r->status = 404;
    } else if (IS("/api/songs") || IS("/api/song") || IS("/disc")) {
        m = mode_arg(q);
        db = m >= 0 ? songs_of(a, m) : 0;
        arg(q, "key", key, sizeof key);
        /* a key is one of the table's or nothing: no path is made of what was sent */
        e = db && key[0] ? ez2_songdb_find(db, key) : 0;
        if (db && IS("/api/songs")) {
            songs(db, &o);
        } else if (e && IS("/api/song")) {
            song(a, &o, m, e);
        } else if (e && IS("/disc")) {
            arg(q, "tier", key, sizeof key);
            if (!disc(a, e, key[0] >= '0' && key[0] <= '3' && !key[1] ? key[0] - '0' : 0, r))
                r->status = 404;
        } else {
            r->status = 404;
        }
    } else {
        r->status = 404;
    }
#undef IS
    if (r->body)
        return;
    if (o.bad) {
        free(o.s);
        memset(&o, 0, sizeof o);
        r->status = 500;
    }
    if (r->status != 200) {
        free(o.s);
        memset(&o, 0, sizeof o);
        put_n(&o, "{}", 2);
    }
    r->body = o.s;
    r->n = o.n;
}

ez2_phoneapi *ez2_phoneapi_open(const char *root, const char *exe, const char *build, const char *secret)
{
    ez2_phoneapi *a = (ez2_phoneapi *)calloc(1, sizeof *a);

    if (!a)
        return 0;
    snprintf(a->root, sizeof a->root, "%s", root ? root : "");
    snprintf(a->exe, sizeof a->exe, "%s", exe ? exe : "");
    snprintf(a->build, sizeof a->build, "%s", build ? build : "");
    snprintf(a->secret, sizeof a->secret, "%s", secret ? secret : "");
    if (a->secret[0]) {
        char b[256], sum[65];

        ez2_sha256_hex(b, (size_t)snprintf(b, sizeof b, "EZ2PORT machine/%s", a->secret), sum);
        memcpy(a->machine, sum, WEB_ID);
    }
    return a;
}

void ez2_phoneapi_close(ez2_phoneapi *a)
{
    int i;

    if (!a)
        return;
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        if (a->mode[i].ok)
            ez2_songdb_free(&a->mode[i].db);
    for (i = 0; i < a->n; i++)
        ez2_skill_free(&a->p[i].book);
    for (i = 0; i < LAST; i++)
        free(a->last[i].line);
    free(a->p);
    free(a->live.line);
    ez2_rankgrades_free(&a->grades);
    free(a);
}
