/* The screen manifest reader. See screenspec.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "screenspec.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { S_NONE, S_SCREEN, S_CLIP, S_SOUND, S_TEXTURE, S_MOVIE, S_TEXT, S_PHASE, S_SCENE };

static int yes(const char *v)
{
    return ez2_ci_equal(v, "yes") || ez2_ci_equal(v, "on") || ez2_ci_equal(v, "1") ||
           ez2_ci_equal(v, "true");
}

static void set_variant(ez2_screen_variant *v, int *n, const char *family,
                        const char *path)
{
    int i;
    for (i = 0; i < *n; i++)
        if (ez2_ci_equal(v[i].family, family)) {
            snprintf(v[i].path, sizeof v[i].path, "%s", path);
            return;
        }
    if (*n < EZ2_SCREEN_VARIANTS) {
        snprintf(v[*n].family, sizeof v[*n].family, "%s", family);
        snprintf(v[*n].path, sizeof v[*n].path, "%s", path);
        (*n)++;
    }
}

const char *ez2_screen_variant_path(const ez2_screen_variant *v, int n,
                                    const char *family)
{
    int i;
    if (family && family[0])
        for (i = 0; i < n; i++)
            if (ez2_ci_equal(v[i].family, family))
                return v[i].path;
    for (i = 0; i < n; i++)
        if (v[i].family[0] == 0)
            return v[i].path;
    return 0;
}

/* Roles compare ignoring case, with `\\` and `/` the same separator. */
static int role_eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x == '\\') x = '/';
        if (y == '\\') y = '/';
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return 0;
    }
    return *a == 0 && *b == 0;
}

const ez2_screen_clip *ez2_screen_clip_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->nclip; i++)
            if (role_eq(s->clip[i].role, role))
                return &s->clip[i];
    return 0;
}

const ez2_screen_sound *ez2_screen_sound_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->nsound; i++)
            if (role_eq(s->sound[i].role, role))
                return &s->sound[i];
    return 0;
}

const ez2_screen_texture *ez2_screen_texture_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->ntexture; i++)
            if (role_eq(s->texture[i].role, role))
                return &s->texture[i];
    return 0;
}

const ez2_screen_movie *ez2_screen_movie_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->nmovie; i++)
            if (role_eq(s->movie[i].role, role))
                return &s->movie[i];
    return 0;
}

const ez2_screen_scene *ez2_screen_scene_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->nscene; i++)
            if (role_eq(s->scene[i].role, role))
                return &s->scene[i];
    return 0;
}

int ez2_screen_scene_file(const ez2_screen_spec *s, const char *role, char *out, size_t n)
{
    const ez2_screen_scene *sc = ez2_screen_scene_get(s, role);
    const char *p;
    int absolute;

    if (!sc || !sc->path[0] || !out || n == 0)
        return 0;
    p = sc->path;
    absolute = p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':');
    if (absolute || sc->base[0] == 0 || sc->base[0] == 1)
        snprintf(out, n, "%s", p);
    else
        snprintf(out, n, "%s/%s", sc->base, p);
    return 1;
}

const ez2_screen_text *ez2_screen_text_get(const ez2_screen_spec *s, const char *role)
{
    int i;
    if (s && role)
        for (i = 0; i < s->ntext; i++)
            if (role_eq(s->text[i].role, role))
                return &s->text[i];
    return 0;
}

/* A role pattern against the tail of a path. `%s` matches within one
 * component, `%d` and `%0Nd` a run of digits; letters ignore case and the
 * two separators are one. */
static int pat_match(const char *p, const char *t)
{
    while (*p) {
        if (p[0] == '%') {
            const char *q = p + 1;
            while (*q >= '0' && *q <= '9') q++;
            if (*q == 's') {
                const char *rest = q + 1;
                const char *e = t;
                /* the shortest run first, then longer, within the component */
                for (;;) {
                    if (pat_match(rest, e))
                        return 1;
                    if (*e == 0 || *e == '/' || *e == '\\')
                        return 0;
                    e++;
                }
            }
            if (*q == 'd') {
                const char *rest = q + 1, *e = t;
                if (!(*e >= '0' && *e <= '9'))
                    return 0;
                while (*e >= '0' && *e <= '9') {
                    e++;
                    if (pat_match(rest, e))
                        return 1;
                }
                return 0;
            }
            /* a stray percent is itself */
        }
        {
            int a = (unsigned char)*p, b = (unsigned char)*t;
            if (b == 0) return 0;
            if (a == '\\') a = '/';
            if (b == '\\') b = '/';
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) return 0;
        }
        p++;
        t++;
    }
    return *t == 0;
}

static int tail_matches(const char *pattern, const char *path)
{
    const char *t;
    if (!pattern || !pattern[0] || !path)
        return 0;
    for (t = path; *t; t++)
        if ((t == path || t[-1] == '/' || t[-1] == '\\') && pat_match(pattern, t))
            return 1;
    return 0;
}

int ez2_screen_role_offset(const ez2_screen_spec *s, const char *path,
                           float *x, float *y)
{
    int i;
    if (!s || !path)
        return 0;
    for (i = 0; i < s->ntexture; i++)
        if (s->texture[i].has_xy && tail_matches(s->texture[i].role, path)) {
            *x = s->texture[i].x;
            *y = s->texture[i].y;
            return 1;
        }
    for (i = 0; i < s->nclip; i++)
        if (s->clip[i].has_xy && tail_matches(s->clip[i].role, path)) {
            *x = s->clip[i].x;
            *y = s->clip[i].y;
            return 1;
        }
    return 0;
}

int ez2_screen_role_anchor(const ez2_screen_spec *s, const char *path)
{
    int i;
    if (!s || !path)
        return 0;
    for (i = 0; i < s->ntexture; i++)
        if (s->texture[i].anchor && tail_matches(s->texture[i].role, path))
            return s->texture[i].anchor;
    for (i = 0; i < s->nclip; i++)
        if (s->clip[i].anchor && tail_matches(s->clip[i].role, path))
            return s->clip[i].anchor;
    return 0;
}

static int parse_anchor(const char *v)
{
    if (ez2_ci_equal(v, "left"))   return EZ2_SCREEN_ANCHOR_LEFT;
    if (ez2_ci_equal(v, "center") || ez2_ci_equal(v, "centre")) return EZ2_SCREEN_ANCHOR_CENTER;
    if (ez2_ci_equal(v, "right"))  return EZ2_SCREEN_ANCHOR_RIGHT;
    if (ez2_ci_equal(v, "cover"))  return EZ2_SCREEN_ANCHOR_COVER;
    return -1;
}

const char *ez2_screen_any_ref(const ez2_screen_spec *s, const char *literal)
{
    const ez2_screen_clip *c = ez2_screen_clip_get(s, literal);
    const ez2_screen_texture *t = c ? 0 : ez2_screen_texture_get(s, literal);
    const ez2_screen_sound *d = c || t ? 0 : ez2_screen_sound_get(s, literal);
    const ez2_screen_movie *m = c || t || d ? 0 : ez2_screen_movie_get(s, literal);
    const char *p = 0;

    if (c) p = ez2_screen_variant_path(c->path, c->npath, "");
    else if (t) p = ez2_screen_variant_path(t->path, t->npath, "");
    else if (d) p = ez2_screen_variant_path(d->path, d->npath, "");
    else if (m) p = ez2_screen_variant_path(m->path, m->npath, "");
    return p && p[0] ? p : 0;
}

/* `end = done|ticks 460|coin` */
static void parse_end(ez2_screen_phase *p, char *v)
{
    char *tok, *save = 0;
    p->end_done = p->end_ticks = p->end_coin = 0;
    for (tok = strtok_r(v, "|", &save); tok; tok = strtok_r(0, "|", &save)) {
        ez2_trim(tok);
        if (ez2_ci_equal(tok, "done"))
            p->end_done = 1;
        else if (ez2_ci_equal(tok, "coin"))
            p->end_coin = 1;
        else if (strncmp(tok, "ticks", 5) == 0)
            p->end_ticks = atoi(tok + 5);
    }
}

/* `data = ...` (the inventory, screenspec.h): the port's key, refused from
 * an overlay. Returns 1 when `k` was it (applied or refused). */
static int data_key(ez2_screen_spec *s, const char *k, const char *v, int art_only,
                    char *out, size_t n, int *applied)
{
    if (!ez2_ci_equal(k, "data"))
        return 0;
    if (art_only) {
        s->refused++;
        *applied = 0;
    } else {
        snprintf(out, n, "%s", v);
        *applied = 1;
    }
    return 1;
}

/* One key of one section. `art_only` is the overlay's rule: a timing key
 * is refused and counted. Returns 1 when applied. */
static int apply(ez2_screen_spec *s, int sec, const char *role, char *k, char *v,
                 int art_only)
{
    if (sec == S_SCREEN) {
        if (art_only) { s->refused++; return 0; }
        if (ez2_ci_equal(k, "name"))   snprintf(s->name, sizeof s->name, "%s", v);
        else if (ez2_ci_equal(k, "credit")) s->credit = yes(v);
        else if (ez2_ci_equal(k, "coins"))  s->coins = yes(v);
        else if (ez2_ci_equal(k, "clear"))  s->clear = 0xff000000u | (unsigned)strtoul(v, 0, 16);
        else return 0;
        return 1;
    }
    if (sec == S_CLIP) {
        ez2_screen_clip *c = (ez2_screen_clip *)ez2_screen_clip_get(s, role);
        if (!c) {
            if (art_only || s->nclip >= EZ2_SCREEN_CLIPS)  /* an overlay may not add a role */
                { if (art_only) s->refused++; return 0; }
            c = &s->clip[s->nclip++];
            c->order = s->nroles++;
            snprintf(c->role, sizeof c->role, "%s", role);
        }
        if (ez2_ci_equal(k, "path")) { set_variant(c->path, &c->npath, "", v); return 1; }
        if (strncmp(k, "path.", 5) == 0) { set_variant(c->path, &c->npath, k + 5, v); return 1; }
        if (strncmp(k, "cell.", 5) == 0) {
            int layer = atoi(k + 5), i;
            for (i = 0; i < c->ncell; i++)
                if (c->cell[i].layer == layer) break;
            if (i == c->ncell) {
                if (c->ncell >= EZ2_SCREEN_CELLS) return 0;
                c->ncell++;
            }
            c->cell[i].layer = layer;
            snprintf(c->cell[i].path, sizeof c->cell[i].path, "%s", v);
            return 1;
        }
        if (ez2_ci_equal(k, "x")) { c->x = (float)atof(v); c->has_xy = 1; return 1; }
        if (ez2_ci_equal(k, "y")) { c->y = (float)atof(v); c->has_xy = 1; return 1; }
        if (ez2_ci_equal(k, "anchor")) {
            int a = parse_anchor(v);
            if (a < 0) { s->refused++; return 0; }
            c->anchor = a;
            return 1;
        }
        {
            int ap;
            if (data_key(s, k, v, art_only, c->data, sizeof c->data, &ap))
                return ap;
        }
        if (ez2_ci_equal(k, "past_end")) {
            if (art_only) { s->refused++; return 0; }
            c->hold = ez2_ci_equal(v, "hold");
            return 1;
        }
        return 0;
    }
    if (sec == S_SOUND) {
        ez2_screen_sound *d = (ez2_screen_sound *)ez2_screen_sound_get(s, role);
        if (!d) {
            if (art_only || s->nsound >= EZ2_SCREEN_SOUNDS)
                { if (art_only) s->refused++; return 0; }
            d = &s->sound[s->nsound++];
            d->order = s->nroles++;
            snprintf(d->role, sizeof d->role, "%s", role);
        }
        if (ez2_ci_equal(k, "path")) { set_variant(d->path, &d->npath, "", v); return 1; }
        if (strncmp(k, "path.", 5) == 0) { set_variant(d->path, &d->npath, k + 5, v); return 1; }
        if (ez2_ci_equal(k, "loop")) {
            if (art_only) { s->refused++; return 0; }
            d->loop = yes(v);
            return 1;
        }
        {
            int ap;
            if (data_key(s, k, v, art_only, d->data, sizeof d->data, &ap))
                return ap;
        }
        return 0;
    }
    if (sec == S_TEXTURE) {
        ez2_screen_texture *t = (ez2_screen_texture *)ez2_screen_texture_get(s, role);
        if (!t) {
            /* A TEXTURE ROLE MAY BE ADDED BY AN OVERLAY - unlike a clip, a
             * sound or a phase - because a texture role is art and nothing
             * else: a position for a texture INSIDE a clip has no default
             * entry to overlay, and adding one changes no rule. */
            if (s->ntexture >= EZ2_SCREEN_TEXTURES)
                return 0;
            t = &s->texture[s->ntexture++];
            t->order = s->nroles++;
            snprintf(t->role, sizeof t->role, "%s", role);
        }
        if (ez2_ci_equal(k, "path")) { set_variant(t->path, &t->npath, "", v); return 1; }
        if (strncmp(k, "path.", 5) == 0) { set_variant(t->path, &t->npath, k + 5, v); return 1; }
        if (ez2_ci_equal(k, "x")) { t->x = (float)atof(v); t->has_xy = 1; return 1; }
        if (ez2_ci_equal(k, "y")) { t->y = (float)atof(v); t->has_xy = 1; return 1; }
        if (ez2_ci_equal(k, "anchor")) {
            int a = parse_anchor(v);
            if (a < 0) { s->refused++; return 0; }
            t->anchor = a;
            return 1;
        }
        {
            int ap;
            if (data_key(s, k, v, art_only, t->data, sizeof t->data, &ap))
                return ap;
        }
        return 0;
    }
    if (sec == S_MOVIE) {
        ez2_screen_movie *mv = (ez2_screen_movie *)ez2_screen_movie_get(s, role);
        if (!mv) {
            if (art_only || s->nmovie >= EZ2_SCREEN_MOVIES)
                { if (art_only) s->refused++; return 0; }
            mv = &s->movie[s->nmovie++];
            mv->order = s->nroles++;
            snprintf(mv->role, sizeof mv->role, "%s", role);
        }
        if (ez2_ci_equal(k, "path")) { set_variant(mv->path, &mv->npath, "", v); return 1; }
        if (strncmp(k, "path.", 5) == 0) { set_variant(mv->path, &mv->npath, k + 5, v); return 1; }
        {
            int ap;
            if (data_key(s, k, v, art_only, mv->data, sizeof mv->data, &ap))
                return ap;
        }
        return 0;
    }
    if (sec == S_SCENE) {
        /* A theme may add one (see ez2_screen_scene): only `path`. The
         * base is set by whoever read the file (ez2_screenspec_load /
         * _overlay), for the entries this read touched. */
        ez2_screen_scene *sc = (ez2_screen_scene *)ez2_screen_scene_get(s, role);
        if (!ez2_ci_equal(k, "path"))
            return 0;
        if (!sc) {
            if (s->nscene >= EZ2_SCREEN_SCENES)
                return 0;
            sc = &s->scene[s->nscene++];
            snprintf(sc->role, sizeof sc->role, "%s", role);
        }
        snprintf(sc->path, sizeof sc->path, "%s", v);
        sc->base[0] = 1;                    /* "touched by this read": see set_scene_base */
        return 1;
    }
    if (sec == S_TEXT) {
        /* A THEME MAY PLACE AND STYLE A PLATE, NEVER WORD IT (decision 8):
         * the words are the language layer's. */
        ez2_screen_text *t = (ez2_screen_text *)ez2_screen_text_get(s, role);
        if (!t) {
            if (art_only || s->ntext >= EZ2_SCREEN_TEXTS)
                { if (art_only) s->refused++; return 0; }
            t = &s->text[s->ntext++];
            t->order = s->nroles++;
            snprintf(t->role, sizeof t->role, "%s", role);
            t->size = 16.0f;
            t->color = 0xffffffffu;
        }
        if (ez2_ci_equal(k, "string") || ez2_ci_equal(k, "text") || ez2_ci_equal(k, "phase")) {
            if (art_only) { s->refused++; return 0; }
            if (ez2_ci_equal(k, "string"))     snprintf(t->key, sizeof t->key, "%s", v);
            else if (ez2_ci_equal(k, "text"))  snprintf(t->text, sizeof t->text, "%s", v);
            else                               t->phase = atoi(v);
            return 1;
        }
        if (ez2_ci_equal(k, "x"))     { t->x = (float)atof(v); return 1; }
        if (ez2_ci_equal(k, "y"))     { t->y = (float)atof(v); return 1; }
        if (ez2_ci_equal(k, "size"))  { t->size = (float)atof(v); return 1; }
        if (ez2_ci_equal(k, "align")) {
            t->align = ez2_ci_equal(v, "center") ? 1 : ez2_ci_equal(v, "right") ? 2 : 0;
            return 1;
        }
        if (ez2_ci_equal(k, "color")) { t->color = (unsigned)strtoul(v, 0, 16); return 1; }
        {
            int ap;
            if (data_key(s, k, v, art_only, t->data, sizeof t->data, &ap))
                return ap;
        }
        return 0;
    }
    if (sec == S_PHASE) {
        ez2_screen_phase *p;
        int idx = atoi(role);
        if (art_only) { s->refused++; return 0; }
        if (idx < 1 || idx > EZ2_SCREEN_PHASES)
            return 0;
        p = &s->phase[idx - 1];
        if (idx > s->nphase)
            s->nphase = idx;
        if (ez2_ci_equal(k, "clip"))         snprintf(p->clip, sizeof p->clip, "%s", v);
        else if (ez2_ci_equal(k, "sound"))   snprintf(p->sound, sizeof p->sound, "%s", v);
        else if (ez2_ci_equal(k, "min"))     p->min_ticks = atoi(v);
        else if (ez2_ci_equal(k, "end"))     parse_end(p, v);
        else if (ez2_ci_equal(k, "press"))
            p->press = ez2_ci_equal(v, "start") ? EZ2_SCREEN_PRESS_START
                     : ez2_ci_equal(v, "playkey") ? EZ2_SCREEN_PRESS_PLAYKEY
                     : ez2_ci_equal(v, "any") ? EZ2_SCREEN_PRESS_ANY
                     : EZ2_SCREEN_PRESS_NONE;
        else if (ez2_ci_equal(k, "press_leaves")) p->press_leaves = yes(v);
        else if (ez2_ci_equal(k, "fade_at")) p->fade_at = atoi(v);
        else if (ez2_ci_equal(k, "fade"))    p->fade = atoi(v);
        else return 0;
        return 1;
    }
    return 0;
}

static int walk(const char *text, size_t n, ez2_screen_spec *s, int art_only)
{
    char *buf = (char *)malloc(n + 1), *line, *save = 0;
    char role[EZ2_SCREEN_ROLE] = "";
    int sec = S_NONE, applied = 0;

    if (buf == 0)
        return 0;
    memcpy(buf, text, n);
    buf[n] = 0;
    for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(0, "\n", &save)) {
        char *c = strchr(line, ';'), *eq;

        if (c) *c = 0;
        ez2_trim(line);
        if (line[0] == 0)
            continue;
        if (line[0] == '[') {
            char *end = strchr(line, ']'), *dot;
            if (!end) continue;
            *end = 0;
            dot = strchr(line + 1, '.');
            snprintf(role, sizeof role, "%s", dot ? ez2_trim(dot + 1) : "");
            if (dot) *dot = 0;
            ez2_trim(line + 1);
            if (ez2_ci_equal(line + 1, "screen"))        sec = S_SCREEN;
            else if (ez2_ci_equal(line + 1, "clip"))     sec = S_CLIP;
            else if (ez2_ci_equal(line + 1, "sound"))    sec = S_SOUND;
            else if (ez2_ci_equal(line + 1, "texture"))  sec = S_TEXTURE;
            else if (ez2_ci_equal(line + 1, "movie"))    sec = S_MOVIE;
            else if (ez2_ci_equal(line + 1, "text"))     sec = S_TEXT;
            else if (ez2_ci_equal(line + 1, "phase"))    sec = S_PHASE;
            else if (ez2_ci_equal(line + 1, "scene"))    sec = S_SCENE;
            else sec = S_NONE;
            if (role[0] == 0 && sec != S_SCREEN)
                sec = S_NONE;                       /* a role-less section is nothing */
            continue;
        }
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        ez2_trim(line);
        ez2_trim(eq + 1);
        applied += apply(s, sec, role, line, eq + 1, art_only);
    }
    free(buf);
    return applied;
}

static char *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    long sz;
    char *d;

    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return 0; }
    d = (char *)malloc((size_t)sz + 1);
    if (!d) { fclose(f); return 0; }
    *n = fread(d, 1, (size_t)sz, f);
    fclose(f);
    d[*n] = 0;
    return d;
}

int ez2_screenspec_parse(const char *text, size_t n, ez2_screen_spec *out)
{
    memset(out, 0, sizeof *out);
    walk(text, n, out, 0);
    return out->nphase >= 1 || out->nclip > 0 || out->nsound > 0 ||
           out->ntexture > 0 || out->nmovie > 0 || out->ntext > 0 ||
           out->nscene > 0 || out->name[0];
}

/* The scene entries the last read touched (marked by base[0] == 1) take
 * the folder holding the manifest's screens/ directory as their base:
 * <root>/screens/<file>.ini -> <root>. */
static void set_scene_base(ez2_screen_spec *s, const char *manifest)
{
    char dir[256];
    char *slash;
    int i, up;

    snprintf(dir, sizeof dir, "%s", manifest ? manifest : "");
    for (up = 0; up < 2; up++) {
        slash = strrchr(dir, '/');
        if (!slash)
            slash = strrchr(dir, '\\');
        if (slash)
            *slash = 0;
        else
            dir[0] = 0;
    }
    for (i = 0; i < s->nscene; i++)
        if (s->scene[i].base[0] == 1)
            snprintf(s->scene[i].base, sizeof s->scene[i].base, "%s", dir);
}

int ez2_screenspec_load(const char *path, ez2_screen_spec *out)
{
    size_t n = 0;
    char *d = slurp(path, &n);
    int rc;

    if (!d) { memset(out, 0, sizeof *out); return 0; }
    rc = ez2_screenspec_parse(d, n, out);
    set_scene_base(out, path);
    free(d);
    return rc;
}

int ez2_screenspec_overlay_text(const char *text, size_t n, ez2_screen_spec *spec)
{
    return walk(text, n, spec, 1);
}

int ez2_screenspec_overlay(const char *path, ez2_screen_spec *spec)
{
    size_t n = 0;
    char *d = slurp(path, &n);
    int rc;

    if (!d) return 0;
    rc = ez2_screenspec_overlay_text(d, n, spec);
    set_scene_base(spec, path);
    free(d);
    return rc;
}
