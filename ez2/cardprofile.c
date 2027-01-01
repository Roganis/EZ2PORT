/* What a card keeps. See cardprofile.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "cardprofile.h"
#include "json.h"
#include "pluginmsg.h"
#include "savefile.h"
#include "update.h"                     /* the SHA-256 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ez2_card_defaults(ez2_card *c)
{
    memset(c, 0, sizeof *c);
    c->speed_cv2 = -1;
    c->reader.plays = -1;
    ez2_search_clear(&c->search);
    ez2_covers_clamp(&c->covers);
}

void ez2_card_played(ez2_card *c, ez2_mode m, const char *key)
{
    char (*r)[EZ2_SONGDB_KEY + 1];
    int i;

    if (m < 0 || m >= EZ2_MODE_COUNT || !key[0] || strlen(key) > EZ2_SONGDB_KEY)
        return;
    r = c->recent[m];
    for (i = 0; i < EZ2_CARD_RECENT - 1 && r[i][0] && strcmp(r[i], key) != 0; i++)
        ;
    memmove(r + 1, r, (size_t)i * sizeof *r);
    memset(r[0], 0, sizeof r[0]);
    memcpy(r[0], key, strlen(key));
}

int ez2_card_leaf(const char *uid, char *out, size_t n)
{
    char id[64], sum[65];
    size_t k = 0;

    for (; uid && *uid && k < sizeof id - 1; uid++)
        if (isalnum((unsigned char)*uid))
            id[k++] = (char)toupper((unsigned char)*uid);
    id[k] = 0;
    if (!k)
        return 0;
    ez2_sha256_hex(id, k, sum);
    return snprintf(out, n, "%.16s.ini", sum) < (int)n;
}

int ez2_card_uid(const char *from, char out[EZ2_CARD_UID + 1])
{
    int k = 0;

    out[0] = 0;
    for (; from && *from && *from != '\r' && *from != '\n'; from++) {
        if (!isxdigit((unsigned char)*from) || k == EZ2_CARD_UID) {
            out[0] = 0;
            return 0;
        }
        out[k++] = (char)toupper((unsigned char)*from);
    }
    out[k] = 0;
    if (k < 8 || k % 2)
        out[0] = 0;
    return out[0] != 0;
}

int ez2_card_also(const ez2_card *c, const char *uid)
{
    int i;

    for (i = 0; i < EZ2_CARD_ALSO && c->also[i][0]; i++)
        if (strcmp(c->also[i], uid) == 0)
            return i;
    return -1;
}

/* The numbers, in the file's order. The panel skins have their mode's name. */
static const struct { const char *key; size_t at; int lo, hi; } kInt[] = {
    { "NoteSpeed",       offsetof(ez2_card, note_speed),       1, 99999 },
    { "NoteSpeedCatch",  offsetof(ez2_card, note_speed_catch), 1, 99999 },
    { "Speed",           offsetof(ez2_card, speed),       50, 999 },
    { "SpeedCatch",      offsetof(ez2_card, speed_catch), 50, 999 },
    { "SpeedCV2",        offsetof(ez2_card, speed_cv2),    0, 20 },
    { "NoteSkin",        offsetof(ez2_card, note_skin),    0, 11 },
    { "NoteSkinCV2",     offsetof(ez2_card, note_cv2),     0, 1 },
    { "Fader",           offsetof(ez2_card, fader),        0, 3 },
    { "PanelEffect",     offsetof(ez2_card, panel),        0, 3 },
    { "Background",      offsetof(ez2_card, bga),          0, 2 },
    { "JudgementChange", offsetof(ez2_card, judge),        0, 1 },
    { "Catcher",         offsetof(ez2_card, catcher),      0, 6 },
    { "CatchSkin",       offsetof(ez2_card, catch_skin),   0, 9 },
    { "BassBoost",       offsetof(ez2_card, bass),         0, 1 },
    { "TrebleBoost",     offsetof(ez2_card, treble),       0, 1 },
    { "LaneCover",       offsetof(ez2_card, covers.cover.on),     0, 1 },
    { "LaneCoverSkin",   offsetof(ez2_card, covers.cover.design), 0, EZ2_COVER_DESIGNS - 1 },
    { "LaneCoverAt",     offsetof(ez2_card, covers.cover.at),     EZ2_COVER_MIN, EZ2_COVER_MAX },
    { "ComboSeeThrough", offsetof(ez2_card, covers.combo),        0, 100 },
    { "JudgeSeeThrough", offsetof(ez2_card, covers.judge),        0, 100 },
    { "Lift",            offsetof(ez2_card, covers.lift.on),      0, 1 },
    { "LiftSkin",        offsetof(ez2_card, covers.lift.design),  0, EZ2_COVER_DESIGNS - 1 },
    { "LiftAt",          offsetof(ez2_card, covers.lift.at),      EZ2_COVER_MIN, EZ2_COVER_MAX },
    { "FromPhone",       offsetof(ez2_card, from_phone),   0, 1 },
    { "SearchShown",     offsetof(ez2_card, search_on),    0, 1 },
    { "Stages",          offsetof(ez2_card, stages),       0, 1000000000 },
    { "ReaderPlays",     offsetof(ez2_card, reader.plays), 0, 1000000000 }
};
#define INTS ((int)(sizeof kInt / sizeof kInt[0]))

static int *field(ez2_card *c, int i)
{
    return (int *)((char *)c + kInt[i].at);
}

const char *ez2_card_setting(const ez2_card *c, int i, int *v, int *lo, int *hi)
{
    static char skin[EZ2_MODE_COUNT][40];
    int k;

    for (k = 0; k < INTS; k++) {
        const char *key = kInt[k].key;

        if (!strcmp(key, "Speed") || !strcmp(key, "SpeedCatch") || !strcmp(key, "FromPhone") ||
            !strcmp(key, "SearchShown") || !strcmp(key, "Stages") || !strcmp(key, "ReaderPlays") || i-- > 0)
            continue;
        *v  = *field((ez2_card *)c, k);
        *lo = kInt[k].lo;
        *hi = kInt[k].hi;
        if (!strncmp(key, "NoteSpeed", 9)) {        /* the file takes any; these are ones to play with */
            *lo = 50;
            *hi = 3000;
        }
        return key;
    }
    for (k = 0; k < EZ2_MODE_COUNT; k++)
        if (k != EZ2_MODE_CATCH && k != EZ2_MODE_CV2 && ez2_mode_style_count((ez2_mode)k) > 1 && i-- == 0) {
            snprintf(skin[k], sizeof skin[k], "PanelSkin.%s", ez2_mode_name((ez2_mode)k));
            *v  = c->style[k];
            *lo = 0;
            *hi = ez2_mode_style_count((ez2_mode)k) - 1;
            return skin[k];
        }
    return 0;
}

int ez2_card_set(ez2_card *c, const char *key, int v)
{
    const char *is;
    int i, was, lo, hi;

    for (i = 0; (is = ez2_card_setting(c, i, &was, &lo, &hi)) != 0; i++) {
        if (strcmp(is, key) != 0)
            continue;
        if (v < lo || v > hi)
            return 0;
        if (strncmp(key, "PanelSkin.", 10) == 0)
            c->style[ez2_mode_from_name(key + 10)] = v;
        else
            for (i = 0; i < INTS; i++)
                if (strcmp(kInt[i].key, key) == 0)
                    *field(c, i) = v;
        return 1;
    }
    return 0;
}

/* A PIN's hash as a reader says it, or nothing. */
static void pin_copy(char out[EZ2_CARD_PIN + 1], const char *from)
{
    if (strlen(from) == EZ2_CARD_PIN && strspn(from, "0123456789abcdef") == EZ2_CARD_PIN)
        memcpy(out, from, EZ2_CARD_PIN + 1);
    else
        out[0] = 0;
}

int ez2_card_load(const char *path, ez2_card *c)
{
    char line[256];
    FILE *f;

    ez2_card_defaults(c);
    f = path ? fopen(path, "rb") : 0;
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='), *key = line, *val, *end;
        long v;
        int i;

        if (!eq || line[0] == ';')
            continue;
        for (end = eq; end > key && isspace((unsigned char)end[-1]); end--)
            ;
        *end = 0;
        val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        while (*val == ' ')
            val++;
        if (strcmp(key, "Name") == 0) {
            ez2_card_name(val, c->name);
            continue;
        }
        if (strcmp(key, "ReaderName") == 0) {
            snprintf(c->reader.name, sizeof c->reader.name, "%.23s", val);
            continue;
        }
        if (strcmp(key, "ReaderPin") == 0) {
            pin_copy(c->reader.pin, val);
            continue;
        }
        if (strcmp(key, "AddedCard") == 0) {
            char id[EZ2_CARD_UID + 1];

            for (i = 0; i < EZ2_CARD_ALSO && c->also[i][0]; i++)
                ;
            if (i < EZ2_CARD_ALSO && ez2_card_uid(val, id) && ez2_card_also(c, id) < 0)
                memcpy(c->also[i], id, sizeof id);
            continue;
        }
        if (strcmp(key, "Rival") == 0) {
            for (i = 0; i < EZ2_CARD_RIVALS && c->rival[i][0] && strcmp(c->rival[i], val) != 0; i++)
                ;
            if (i < EZ2_CARD_RIVALS && strlen(val) == EZ2_CARD_ID && strspn(val, "0123456789abcdef") == EZ2_CARD_ID)
                memcpy(c->rival[i], val, EZ2_CARD_ID + 1);
            continue;
        }
        if (strcmp(key, "PhoneCode") == 0) {
            char id[32], secret[EZ2_TOTP_SECRET + 2], code[7];
            int skew;

            if (sscanf(val, "%31s %33s %d", id, secret, &skew) == 3 && ez2_totp_code(secret, 0, code) &&
                skew > -2000 && skew < 2000 && ez2_card_uid(id, c->code_uid)) {
                memcpy(c->code_secret, secret, sizeof c->code_secret);
                c->code_skew = skew;
            }
            continue;
        }
        if (strcmp(key, "ReaderOptions") == 0) {
            for (i = 0; i < EZ2_CARD_OPTWORDS; i++, val = end) {
                v = strtol(val, &end, 10);
                if (end == val)
                    break;
                c->reader.opts[i] = v >= 0 && v <= 255 ? (int)v : 0;
            }
            continue;
        }
        if (strcmp(key, "Search") == 0) {
            ez2_search_parse(&c->search, val);
            continue;
        }
        v = strtol(val, &end, 10);
        if (end == val)
            continue;
        if (strncmp(key, "PanelSkin.", 10) == 0) {
            for (i = 0; i < EZ2_MODE_COUNT; i++)
                if (strcmp(key + 10, ez2_mode_name((ez2_mode)i)) == 0 &&
                    v >= 1 && v <= ez2_mode_style_count((ez2_mode)i))
                    c->style[i] = (int)v - 1;
            continue;
        }
        if (strncmp(key, "LastSong.", 9) == 0) {        /* its category, its name */
            while (*end == ' ')
                end++;
            for (i = 0; i < EZ2_MODE_COUNT; i++)
                if (strcmp(key + 9, ez2_mode_name((ez2_mode)i)) == 0 && v >= 0 && v < 1000 &&
                    strlen(end) < sizeof c->last[i]) {
                    snprintf(c->last[i], sizeof c->last[i], "%s", end);
                    c->last_cat[i] = (int)v;
                }
            continue;
        }
        if (strncmp(key, "Recent.", 7) == 0) {          /* its place, which the order says too */
            while (*end == ' ')
                end++;
            for (i = 0; i < EZ2_MODE_COUNT; i++) {
                int k = 0;

                if (strcmp(key + 7, ez2_mode_name((ez2_mode)i)) != 0 || !*end || strlen(end) > EZ2_SONGDB_KEY)
                    continue;
                while (k < EZ2_CARD_RECENT && c->recent[i][k][0])
                    k++;
                if (k < EZ2_CARD_RECENT)
                    memcpy(c->recent[i][k], end, strlen(end));
            }
            continue;
        }
        for (i = 0; i < INTS; i++)
            if (strcmp(key, kInt[i].key) == 0 && v >= kInt[i].lo && v <= kInt[i].hi)
                *field(c, i) = (int)v;
    }
    fclose(f);
    return 1;
}

int ez2_card_save(const char *path, const ez2_card *c)
{
    ez2_savefile s;
    FILE *f = ez2_savefile_open(&s, path);
    ez2_card t = *c;
    int i;

    if (!f)
        return 0;
    fprintf(f, "; EZ2PORT - a card's settings\nName = %s\n", c->name);
    for (i = 0; i < INTS; i++) {
        int v = *field(&t, i);

        if (v >= kInt[i].lo && v <= kInt[i].hi)     /* else "its own" */
            fprintf(f, "%s = %d\n", kInt[i].key, v);
    }
    if (c->reader.plays >= 0) {
        fprintf(f, "ReaderName = %s\n", c->reader.name);
        if (c->reader.pin[0])
            fprintf(f, "ReaderPin = %s\n", c->reader.pin);
        fprintf(f, "ReaderOptions =");
        for (i = 0; i < EZ2_CARD_OPTWORDS; i++)
            fprintf(f, " %d", c->reader.opts[i]);
        fprintf(f, "\n");
    }
    for (i = 0; i < EZ2_CARD_ALSO && c->also[i][0]; i++)
        fprintf(f, "AddedCard = %s\n", c->also[i]);
    for (i = 0; i < EZ2_CARD_RIVALS && c->rival[i][0]; i++)
        fprintf(f, "Rival = %s\n", c->rival[i]);
    if (c->code_uid[0])
        fprintf(f, "PhoneCode = %s %s %d\n", c->code_uid, c->code_secret, c->code_skew);
    if (ez2_search_any(&c->search)) {
        char line[96];

        ez2_search_print(&c->search, line, sizeof line);
        fprintf(f, "Search = %s\n", line);
    }
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        if (c->style[i] > 0)
            fprintf(f, "PanelSkin.%s = %d\n", ez2_mode_name((ez2_mode)i), c->style[i] + 1);
    for (i = 0; i < EZ2_MODE_COUNT; i++)
        if (c->last[i][0])
            fprintf(f, "LastSong.%s = %d %s\n", ez2_mode_name((ez2_mode)i), c->last_cat[i],
                    c->last[i]);
    for (i = 0; i < EZ2_MODE_COUNT; i++) {
        int k;

        for (k = 0; k < EZ2_CARD_RECENT && c->recent[i][k][0]; k++)
            fprintf(f, "Recent.%s = %d %s\n", ez2_mode_name((ez2_mode)i), k + 1, c->recent[i][k]);
    }
    return ez2_savefile_commit(&s);
}

/* ---- the reader's option block -------------------------------------------- */

static const char *const kOpt[EZ2_CARDOPT_COUNT] = {
    "NoteArrange", "NoteSkin", "Fader", "BgaDisplay", "PanelEffect", "AutoAssist",
    "Switch", "Dimension", "AutoPlay", "FixTargetBar", "CatchJudging",
    "AutoScratchL", "AutoScratchR", "AutoPedal"
};

void ez2_card_take(ez2_card *c, const ez2_card_opts *o)
{
    const int *v = o->v;

    if (!o->have)
        return;
    /* its note skin runs to 12 and its panel effect has 9 and 10, which the
     * game never shows: those are off here */
    c->note_skin = v[EZ2_CARDOPT_NOTE_SKIN] <= 11 ? v[EZ2_CARDOPT_NOTE_SKIN] : 0;
    c->fader     = v[EZ2_CARDOPT_FADER] <= 3 ? v[EZ2_CARDOPT_FADER] : 0;
    c->bga       = v[EZ2_CARDOPT_BGA] <= 2 ? v[EZ2_CARDOPT_BGA] : 0;
    c->panel     = v[EZ2_CARDOPT_PANEL] <= 3 ? v[EZ2_CARDOPT_PANEL] : 0;
    c->judge     = v[EZ2_CARDOPT_JUDGE] != 0;
}

void ez2_card_give(const ez2_card *c, ez2_card_opts *o)
{
    o->v[EZ2_CARDOPT_NOTE_SKIN] = c->note_skin;
    o->v[EZ2_CARDOPT_FADER]     = c->fader;
    o->v[EZ2_CARDOPT_BGA]       = c->bga;
    o->v[EZ2_CARDOPT_PANEL]     = c->panel;
    o->v[EZ2_CARDOPT_JUDGE]     = c->judge;
}

static int skin_mode(ez2_mode m)
{
    return m != EZ2_MODE_CATCH && m != EZ2_MODE_CV2 && ez2_mode_style_count(m) > 0;
}

void ez2_card_take_skins(ez2_card *c, const ez2_card_skins *s)
{
    int i;

    for (i = 0; s->have && i < EZ2_MODE_COUNT; i++)
        if (skin_mode((ez2_mode)i) && s->v[i] >= 0 && s->v[i] < ez2_mode_style_count((ez2_mode)i))
            c->style[i] = s->v[i];
}

/* ---- the lines ------------------------------------------------------------- */

static const int kStep[3] = { 1, 10, 25 };      /* the game's own */

static void cover_read(const ez2_json *j, const char *on, const char *skin, const char *at, ez2_cover *c)
{
    double s = ez2_json_num(j, skin, 0.0), a = ez2_json_num(j, at, 0.0);

    c->on = ez2_json_num(j, on, 0.0) != 0.0;
    c->design = s >= 0.0 && s < 1000.0 ? (int)s : 0;
    c->at = a > 0.0 && a < 1000.0 ? (int)a : 0;
}

/* A percent of what is behind the combo or the judgement; 0 when it is not said. */
static int through_read(const ez2_json *j, const char *key, int *pct)
{
    double c = ez2_json_num(j, key, -1.0);

    *pct = c >= 0.0 && c <= 100.0 ? (int)c : 0;
    return c >= 0.0 && c <= 100.0;
}

int ez2_card_event_parse(const char *line, ez2_card_event *e)
{
    const char *err, *ev;
    ez2_json *j;
    const ez2_json *o;
    int i;

    memset(e, 0, sizeof *e);
    j = line && line[0] == '{' ? ez2_json_parse(line, strlen(line), &err) : 0;
    if (!j)
        return 0;
    ev = ez2_json_str(j, "ev", "");
    e->what = strcmp(ev, "signin") == 0  ? EZ2_CARD_SIGNIN
            : strcmp(ev, "options") == 0 ? EZ2_CARD_OPTIONS
            : strcmp(ev, "signout") == 0 ? EZ2_CARD_SIGNOUT
            : strcmp(ev, "hello") == 0   ? EZ2_CARD_HELLO
            : strcmp(ev, "card") == 0    ? EZ2_CARD_TAP
            : strcmp(ev, "player") == 0  ? EZ2_CARD_PLAYER
            : strcmp(ev, "cover") == 0   ? EZ2_CARD_COVER
            : strcmp(ev, "rank") == 0    ? EZ2_CARD_RANK
            : strcmp(ev, "search") == 0  ? EZ2_CARD_SEARCH
            : strcmp(ev, "link") == 0    ? EZ2_CARD_LINK
            : strcmp(ev, "rivals") == 0  ? EZ2_CARD_RIVALLIST
            : strcmp(ev, "rival") == 0   ? EZ2_CARD_RIVAL
            : strcmp(ev, "totp") == 0    ? EZ2_CARD_TOTP
            : strcmp(ev, "code") == 0    ? EZ2_CARD_CODE
            : strcmp(ev, "update") == 0  ? EZ2_CARD_UPDATE
            : strcmp(ev, "speed") == 0   ? EZ2_CARD_SPEED : EZ2_CARD_NONE;
    if (e->what == EZ2_CARD_HELLO || e->what == EZ2_CARD_SPEED) {
        double side = ez2_json_num(j, "side", 1.0), step = ez2_json_num(j, "step", 0.0);

        e->side = side == 2.0 ? 2 : 1;
        for (i = 0; i < 3; i++)
            if (step == kStep[i] || step == -kStep[i])
                e->step = (int)step;
        ez2_json_free(j);
        return 1;
    }
    if (e->what == EZ2_CARD_CODE || e->what == EZ2_CARD_TOTP) {
        const char *code = ez2_json_str(j, "code", "");

        if (ez2_totp_digits(code))
            memcpy(e->code, code, 7);
        else if (e->what == EZ2_CARD_CODE || ez2_json_num(j, "new", 0.0) != 1.0)
            e->what = EZ2_CARD_NONE;
        if (e->what != EZ2_CARD_TOTP) {
            ez2_json_free(j);
            return e->what != EZ2_CARD_NONE;
        }
    }
    if (e->what == EZ2_CARD_UPDATE) {
        double pct = ez2_json_num(j, "pct", -1.0);

        e->pct = pct >= 0.0 && pct <= 100.0 ? (int)pct : -1;
        ez2_json_free(j);
        return 1;
    }
    if (e->what == EZ2_CARD_RANK) {
        double at = ez2_json_num(j, "at", 0.0);

        e->at = at >= 0.0 && at < 2 * EZ2_SKILL_HALF ? (int)at : 0;
        ez2_json_free(j);
        return 1;
    }
    if (e->what == EZ2_CARD_SEARCH) {
        const double at = ez2_json_num(j, "at", -1.0), lo = ez2_json_num(j, "lo", 0.0), hi = ez2_json_num(j, "hi", 0.0),
                     step = ez2_json_num(j, "step", 0.0);

        e->at = at >= 0.0 && at < EZ2_SEARCH_ROWS ? (int)at : -1;
        e->lo = lo >= 0.0 && lo < 1000.0 ? (int)lo : 0;
        e->hi = hi >= 0.0 && hi < 1000.0 ? (int)hi : 0;
        e->turn = step > 0.0 ? 1 : step < 0.0 ? -1 : 0;
        e->show = ez2_json_num(j, "show", 0.0) != 0.0;
        e->clear = ez2_json_num(j, "clear", 0.0) != 0.0;
        ez2_json_free(j);
        return 1;
    }
    if (e->what == EZ2_CARD_COVER) {
        cover_read(j, "on", "skin", "at", &e->covers.cover);
        cover_read(j, "lon", "lskin", "lat", &e->covers.lift);
        e->combo = through_read(j, "combo", &e->covers.combo);
        e->judge = through_read(j, "judge", &e->covers.judge);
        ez2_covers_clamp(&e->covers);
        ez2_json_free(j);
        return 1;
    }
    snprintf(e->uid, sizeof e->uid, "%s", ez2_json_str(j, "uid", ""));
    snprintf(e->name, sizeof e->name, "%s", ez2_json_str(j, "name", ""));
    {
        const double plays = ez2_json_num(j, "plays", -1.0);

        e->plays = plays >= 0.0 && plays <= 1e9 ? (int)plays : -1;
    }
    o = ez2_json_get(j, "pin");
    if (o && o->type == EZ2_JSON_STRING) {
        pin_copy(e->pin, ez2_json_str(j, "pin", ""));
        e->has_pin = e->pin[0] || !ez2_json_str(j, "pin", "")[0];
    }
    o = ez2_json_get(j, "opts");
    if (o && o->type == EZ2_JSON_OBJECT) {
        e->opts.have = 1;
        for (i = 0; i < EZ2_CARDOPT_COUNT; i++) {
            double v = ez2_json_num(o, kOpt[i], 0.0);

            e->opts.v[i] = v >= 0.0 && v <= 255.0 ? (int)v : 0;
        }
    }
    o = ez2_json_get(j, "skins");
    if (o && o->type == EZ2_JSON_OBJECT) {
        e->skins.have = 1;
        for (i = 0; i < EZ2_MODE_COUNT; i++) {
            double v = ez2_json_num(o, ez2_mode_name((ez2_mode)i), 0.0);

            e->skins.v[i] = v >= 1.0 && v <= 99.0 ? (int)v - 1 : -1;
        }
    }
    if (e->what == EZ2_CARD_RIVALLIST) {
        const double at = ez2_json_num(j, "at", 0.0);

        e->at = at >= 0.0 && at < 10000.0 ? (int)at : 0;
    }
    if (e->what == EZ2_CARD_RIVAL) {
        const char *who = ez2_json_str(j, "who", "");

        if (strlen(who) == EZ2_CARD_ID && strspn(who, "0123456789abcdef") == EZ2_CARD_ID)
            memcpy(e->card, who, EZ2_CARD_ID + 1);
        else
            e->what = EZ2_CARD_NONE;
        e->show = ez2_json_num(j, "on", 0.0) == 1.0;
    }
    if (e->what == EZ2_CARD_LINK && !ez2_card_uid(ez2_json_str(j, "card", ""), e->card) && ez2_json_num(j, "drop", 0.0) != 1.0)
        e->what = EZ2_CARD_NONE;
    ez2_json_free(j);
    if (!e->uid[0])
        e->what = EZ2_CARD_NONE;
    return e->what != EZ2_CARD_NONE;
}

void ez2_card_name(const char *from, char out[EZ2_RANK_NAME + 1])
{
    /* the name entry's own characters (ranking.c), its two marks aside */
    static const char ok[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>()*^_/-;. ";
    int k = 0;

    while (from && *from == ' ')
        from++;
    for (; from && *from && k < EZ2_RANK_NAME; from++) {
        int ch = toupper((unsigned char)*from);

        if (strchr(ok, ch))
            out[k++] = (char)ch;
    }
    while (k > 0 && out[k - 1] == ' ')
        k--;
    out[k] = 0;
}

int ez2_card_learn(ez2_card *c, const ez2_card_event *e, int known)
{
    if (!e->has_pin || e->plays <= c->reader.plays)
        return 0;
    c->reader.plays = e->plays;
    snprintf(c->reader.name, sizeof c->reader.name, "%.23s", e->name);
    memcpy(c->reader.pin, e->pin, sizeof c->reader.pin);
    if (!c->name[0])
        ez2_card_name(e->name, c->name);
    if (!known) {
        ez2_card_take(c, &e->opts);
        ez2_card_take_skins(c, &e->skins);
        if (e->opts.have)
            memcpy(c->reader.opts, e->opts.v, sizeof c->reader.opts);
    }
    return 1;
}

static size_t line_upto(char *out, size_t n, int k, int most)
{
    if (k > 0 && (size_t)k < n && k <= most)
        return (size_t)k;
    if (n)
        out[0] = 0;
    return 0;
}

static size_t line_done(char *out, size_t n, int k)
{
    return line_upto(out, n, k, EZ2_CARD_LINE);
}

/* `"opts":{..}` */
static void put_opts(char *t, size_t n, const ez2_card_opts *o)
{
    int i, k = snprintf(t, n, "\"opts\":{"), any = 0;

    for (i = 0; i < EZ2_CARDOPT_COUNT; i++)
        if (o->v[i])
            k += snprintf(t + k, n - (size_t)k, "%s\"%s\":%d", any++ ? "," : "", kOpt[i], o->v[i]);
    snprintf(t + k, n - (size_t)k, "}");
}

size_t ez2_card_msg_options(char *out, size_t n, const ez2_card_opts *o)
{
    char t[1024];

    put_opts(t, sizeof t, o);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"options\",%s}\n", t));
}

/* The first skin is left out: a mode not named has it. */
static void put_skins(char *t, size_t n, const ez2_card *c)
{
    int i, k = snprintf(t, n, "\"skins\":{"), any = 0;

    for (i = 0; i < EZ2_MODE_COUNT; i++)
        if (skin_mode((ez2_mode)i) && c->style[i] > 0)
            k += snprintf(t + k, n - (size_t)k, "%s\"%s\":%d", any++ ? "," : "",
                          ez2_mode_name((ez2_mode)i), c->style[i] + 1);
    snprintf(t + k, n - (size_t)k, "}");
}

size_t ez2_card_msg_skins(char *out, size_t n, const ez2_card *c)
{
    char t[1024];

    put_skins(t, sizeof t, c);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"skins\",%s}\n", t));
}

size_t ez2_card_msg_player(char *out, size_t n, const char *uid, const char *card, const ez2_card *c)
{
    char id[80], via[EZ2_CARD_UID + 16] = "", name[64], opts[1024], skins[1024];
    ez2_card_opts o;

    ez2_plugin_json_escape(id, sizeof id, uid);
    if (!c || c->reader.plays < 0)
        return line_done(out, n, snprintf(out, n, "{\"cmd\":\"player\",\"uid\":\"%s\"}\n", id));
    if (card)
        snprintf(via, sizeof via, "\"card\":\"%.*s\",", EZ2_CARD_UID, card);
    memcpy(o.v, c->reader.opts, sizeof o.v);
    ez2_card_give(c, &o);
    put_opts(opts, sizeof opts, &o);
    put_skins(skins, sizeof skins, c);
    ez2_plugin_json_escape(name, sizeof name, c->reader.name);
    return line_upto(out, n, snprintf(out, n, "{\"cmd\":\"player\",\"uid\":\"%s\",%s\"name\":\"%s\",\"pin\":\"%s\","
                                              "\"plays\":%d,%s,%s}\n",
                                      id, via, name, c->reader.pin, c->reader.plays, opts, skins), card ? EZ2_CARD_LONG : EZ2_CARD_LONG - 40);
}

size_t ez2_card_msg_rivals(char *out, size_t n, int mine, int all)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"rivals\",\"mine\":%d,\"n\":%d}\n", mine, all));
}

size_t ez2_card_msg_rival_row(char *out, size_t n, int at, const char *id, const char *name, int on)
{
    char e[6 * EZ2_RANK_NAME + 1];

    ez2_plugin_json_escape(e, sizeof e, name);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"rivalrow\",\"at\":%d,\"who\":\"%s\",\"name\":\"%s\",\"is\":%d}\n", at, id, e, on));
}

size_t ez2_card_msg_totp(char *out, size_t n, const char *key, const char *value)
{
    char e[200];

    ez2_plugin_json_escape(e, sizeof e, value);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"totp\",\"%s\":\"%s\"}\n", key, e));
}

size_t ez2_card_totp_uri(char *out, size_t n, const char *name, const char *secret)
{
    char id[3 * EZ2_RANK_NAME + 1];
    int k = 0;

    for (; *name && k + 3 < (int)sizeof id; name++)
        k += snprintf(id + k, sizeof id - (size_t)k, isalnum((unsigned char)*name) ? "%c" : "%%%02X", (unsigned char)*name);
    id[k] = 0;
    return line_done(out, n, snprintf(out, n, "otpauth://totp/EZ2PORT:%s?secret=%s&issuer=EZ2PORT", k ? id : "PLAYER", secret));
}

size_t ez2_card_msg_link(char *out, size_t n, int added, int code, const char *text)
{
    char e[96], t[128] = "";

    if (text) {
        ez2_plugin_json_escape(e, sizeof e, text);
        snprintf(t, sizeof t, ",\"text\":\"%s\"", e);
    }
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"link\",\"n\":%d,\"code\":%d%s}\n", added, code, t));
}

size_t ez2_card_msg_players(char *out, size_t n)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"players\"}\n"));
}

size_t ez2_card_msg_text(char *out, size_t n, const char *cmd, const char *text)
{
    char e[128];

    ez2_plugin_json_escape(e, sizeof e, text);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"%s\",\"text\":\"%s\"}\n", cmd, e));
}

size_t ez2_card_msg_result(char *out, size_t n, const char *song, long score,
                           int grade, int place)
{
    char e[96];

    ez2_plugin_json_escape(e, sizeof e, song);
    return line_done(out, n, snprintf(out, n,
        "{\"cmd\":\"result\",\"song\":\"%s\",\"score\":%ld,\"grade\":%d,\"place\":%d}\n",
        e, score, grade, place));
}

size_t ez2_card_msg_rank(char *out, size_t n, ez2_mode m, int pts, int max, int plus, int rows, int classic)
{
    int pct, next, tier = ez2_skill_tier(pts, max, &pct, &next);

    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"rank\",\"mode\":\"%s\",\"pts\":%d,\"tier\":%d,\"pct\":%d,"
                                              "\"next\":%d,\"plus\":%d,\"rows\":%d,\"hot\":%d}\n",
                                      ez2_mode_name(m), pts, tier, pct, next, plus, rows, classic));
}

size_t ez2_card_msg_rank_row(char *out, size_t n, int at, const ez2_skill_row *r, const char *title)
{
    char e[96];

    ez2_plugin_json_escape(e, sizeof e, title);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"rankrow\",\"at\":%d,\"hot\":%d,\"song\":\"%s\",\"t\":%d,"
                                              "\"lv\":%d,\"ach\":%d,\"pts\":%d}\n",
                                      at, r->classic, e, r->tier, r->level, r->ach, r->pts));
}

size_t ez2_card_msg_search(char *out, size_t n, int found, int any)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"search\",\"n\":%d,\"any\":%d}\n", found, any != 0));
}

size_t ez2_card_msg_search_row(char *out, size_t n, const ez2_search *s, int row)
{
    char text[64], e[96];
    const int max = ez2_search_max(row), *r = s->range[row == EZ2_SEARCH_BPM];

    ez2_search_text(s, row, text, sizeof text);
    ez2_plugin_json_escape(e, sizeof e, text);
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"searchrow\",\"at\":%d,\"label\":\"%s\",\"text\":\"%s\","
                                              "\"lo\":%d,\"hi\":%d,\"max\":%d}\n",
                                      row, ez2_search_label(row), e, max ? r[0] : 0, max ? r[1] : 0, max));
}

size_t ez2_card_msg_signout(char *out, size_t n)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"signout\"}\n"));
}

size_t ez2_card_msg_side(char *out, size_t n, int side)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"side\",\"side\":%d}\n", side == 2 ? 2 : 1));
}

size_t ez2_card_msg_hello(char *out, size_t n)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"hello\"}\n"));
}

size_t ez2_card_msg_speed(char *out, size_t n, const char *song, int pct, int rungs)
{
    char e[96] = "", t[128] = "";

    if (song) {
        ez2_plugin_json_escape(e, sizeof e, song);
        snprintf(t, sizeof t, ",\"song\":\"%s\"%s", e, rungs ? ",\"rungs\":1" : "");
    }
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"speed\",\"pct\":%d%s}\n", pct, t));
}

size_t ez2_card_msg_cover(char *out, size_t n, const ez2_covers *c)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"cover\",\"on\":%d,\"skin\":%d,\"at\":%d,"
                                              "\"lon\":%d,\"lskin\":%d,\"lat\":%d,\"combo\":%d,\"judge\":%d}\n",
                                      c->cover.on, c->cover.design, c->cover.at,
                                      c->lift.on, c->lift.design, c->lift.at, c->combo, c->judge));
}

size_t ez2_card_msg_green(char *out, size_t n, int number)
{
    return line_done(out, n, snprintf(out, n, "{\"cmd\":\"green\",\"n\":%d}\n", number));
}
