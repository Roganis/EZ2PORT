/* The skin importer's half in the port (SKIN-EDITOR-ROADMAP.md C).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 *   ez2play --export-skin SCREEN --out DIR [--mode MODE]
 *
 * A skin replaces a whole screen (S1), so an author should start from the
 * classic one, not from nothing. This writes a classic screen out as the
 * pieces EZ2SKIN builds a project from (its `ez_game::classic`, the
 * editor's "Import a classic screen", `ez2demoscene --import-classic`):
 *
 *   DIR/skin.json        the layers in draw order, each a plate (EZ2SKIN's
 *                        PlateLayer, field for field) or a text plate, with
 *                        what drives it - the role's `data` (screenspec.h,
 *                        the inventory) turned into conditions, starts,
 *                        numbered cells and links to the game's channels
 *   DIR/cells/NAME.png   every picture, read back from the GL texture the
 *                        port uploaded - colour key punched, an HD pack's
 *                        resolution, native text rendered: what the port
 *                        would draw, not the file on disk
 *   DIR/clips/NAME.ez2clip every clip, baked: each layer's quad on every
 *                        frame exactly as the clip player issues it
 *                        (ez2_bga_clip_blit - the draw's own code path)
 *
 * What the terms cannot say yet (a role marked `code`) is placed as it
 * stands and listed in the file's notes. NOTHING IT WRITES MAY BE
 * COMMITTED: it is the user's game data in another wrapper. */
#include "ez2play.h"
#include "../../scene/bga.h"
#include "../../ez2/abm.h"
#include "../../ez2/screenspec.h"
#include "../../ez2/util.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir_one(p) _mkdir(p)
#else
#define mkdir_one(p) mkdir((p), 0755)
#endif

/* ---- the data terms (ez2/screenspec.h's grammar) ----------------------- */

enum { W_ON, W_OFF, W_IS, W_NOT, W_ATLEAST, W_BELOW };
static const char *const kWhenTest[] = { "On", "Off", "Is", "IsNot", "AtLeast", "Below" };

typedef struct { char chan[64]; int test; float value; } Cond;

typedef struct {
    int   loop, once, hold, backdrop, none, code, phase;
    char  start[64];
    Cond  when[8];
    int   nwhen;
    int   has_at, has_size, has_blend, has_color;
    float at_x, at_y, w, h, spacing;
    int   src, dst;
    unsigned color;
    char  digits[64];
    int   digits_w, digits_zero;
    char  cells[64];
    int   cells_off;
    struct { int layer; char chan[64]; int place; char from[128]; } digit[8];
    int   ndigit;
    char  per[64];
    char  per_v[16][64];
    int   nper;
    char  on[64];
    char  pick[64];
    int   pick_n;
    unsigned pick_color;
} Terms;

static char *trim(char *s)
{
    char *e;
    while (*s && isspace((unsigned char)*s))
        s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

/* "CHANNEL: rest" -> CHANNEL into `out`, and the rest (or "" with no `:`). */
static char *split_chan(char *s, char *out, size_t n)
{
    char *colon = strchr(s, ':');
    if (colon)
        *colon = 0;
    snprintf(out, n, "%s", trim(s));
    return colon ? trim(colon + 1) : s + strlen(s);
}

static void parse_when(Terms *t, char *rest)
{
    static const struct { const char *kw; int test; } kw[] = {
        { " is not ", W_NOT }, { " not ", W_NOT }, { " is ", W_IS },
        { " atleast ", W_ATLEAST }, { " below ", W_BELOW },
    };
    Cond *c;
    size_t i;

    if (t->nwhen >= 8)
        return;
    c = &t->when[t->nwhen++];
    memset(c, 0, sizeof *c);
    rest = trim(rest);
    if (*rest == '!') {
        c->test = W_OFF;
        snprintf(c->chan, sizeof c->chan, "%s", trim(rest + 1));
        return;
    }
    for (i = 0; i < sizeof kw / sizeof kw[0]; i++) {
        char *at = strstr(rest, kw[i].kw);
        if (at) {
            *at = 0;
            c->test = kw[i].test;
            c->value = (float)atof(at + strlen(kw[i].kw));
            snprintf(c->chan, sizeof c->chan, "%s", trim(rest));
            return;
        }
    }
    c->test = W_ON;
    snprintf(c->chan, sizeof c->chan, "%s", rest);
}

static void parse_terms(const char *data, Terms *t)
{
    char buf[EZ2_SCREEN_DATA], *save = 0, *term;

    memset(t, 0, sizeof *t);
    snprintf(buf, sizeof buf, "%s", data ? data : "");
    for (term = strtok_r(buf, ",", &save); term; term = strtok_r(0, ",", &save)) {
        char *s = trim(term), *rest;
        char verb[16];
        size_t k = 0;

        while (s[k] && !isspace((unsigned char)s[k]) && k + 1 < sizeof verb) {
            verb[k] = s[k];
            k++;
        }
        verb[k] = 0;
        rest = trim(s + k);
        if (!strcmp(verb, "loop"))          t->loop = 1;
        else if (!strcmp(verb, "backdrop")) t->backdrop = 1;
        else if (!strcmp(verb, "none"))     t->none = 1;
        else if (!strcmp(verb, "code"))     t->code = 1;
        else if (!strcmp(verb, "phase"))    t->phase = 1;
        else if (!strcmp(verb, "once") || !strcmp(verb, "hold")) {
            if (verb[0] == 'o') t->once = 1; else t->hold = 1;
            snprintf(t->start, sizeof t->start, "%s", rest);
        } else if (!strcmp(verb, "when"))
            parse_when(t, rest);
        else if (!strcmp(verb, "at")) {
            t->has_at = sscanf(rest, "%f %f", &t->at_x, &t->at_y) == 2;
        } else if (!strcmp(verb, "size")) {
            t->has_size = sscanf(rest, "%f %f", &t->w, &t->h) == 2;
        } else if (!strcmp(verb, "spacing")) {
            t->spacing = (float)atof(rest);
        } else if (!strcmp(verb, "blend")) {
            t->has_blend = sscanf(rest, "%d %d", &t->src, &t->dst) == 2;
        } else if (!strcmp(verb, "color")) {
            t->color = (unsigned)strtoul(rest, 0, 16);
            t->has_color = 1;
        } else if (!strcmp(verb, "digits")) {
            char *more = split_chan(rest, t->digits, sizeof t->digits);
            t->digits_w = atoi(more);
            t->digits_zero = strstr(more, "zero") != 0;
        } else if (!strcmp(verb, "cells")) {
            char *plus = strrchr(rest, '+');
            if (plus) {
                t->cells_off = atoi(plus + 1);
                *plus = 0;
            }
            snprintf(t->cells, sizeof t->cells, "%s", trim(rest));
        } else if (!strcmp(verb, "digit") && t->ndigit < 8) {
            int layer = atoi(rest);
            char *chan = rest, *more;
            while (*chan && !isspace((unsigned char)*chan))
                chan++;
            more = split_chan(chan, t->digit[t->ndigit].chan, sizeof t->digit[0].chan);
            t->digit[t->ndigit].layer = layer;
            if (sscanf(more, "%d %127s", &t->digit[t->ndigit].place,
                       t->digit[t->ndigit].from) == 2)
                t->ndigit++;
        } else if (!strcmp(verb, "per")) {
            char *more = split_chan(rest, t->per, sizeof t->per), *s2 = 0, *v;
            for (v = strtok_r(more, " \t", &s2); v && t->nper < 16; v = strtok_r(0, " \t", &s2))
                snprintf(t->per_v[t->nper++], sizeof t->per_v[0], "%s", v);
        } else if (!strcmp(verb, "on"))
            snprintf(t->on, sizeof t->on, "%s", rest);
        else if (!strcmp(verb, "pick")) {
            char *more = split_chan(rest, t->pick, sizeof t->pick);
            if (sscanf(more, "%d %x", &t->pick_n, &t->pick_color) != 2)
                t->pick[0] = 0;
        }
    }
}

static void cond(Cond *c, const char *chan, int test, float value);

/* ---- output -------------------------------------------------------------- */

typedef struct { char *b; size_t n, cap; } Buf;

static void put(Buf *o, const char *fmt, ...)
{
    va_list ap;
    int n;

    for (;;) {
        va_start(ap, fmt);
        n = vsnprintf(o->b ? o->b + o->n : 0, o->b ? o->cap - o->n : 0, fmt, ap);
        va_end(ap);
        if (n < 0)
            return;
        if (o->b && o->n + (size_t)n < o->cap) {
            o->n += (size_t)n;
            return;
        }
        {
            size_t cap = (o->cap ? o->cap * 2 : 8192) + (size_t)n + 1;
            char *b = (char *)realloc(o->b, cap);
            if (!b)
                return;
            o->b = b;
            o->cap = cap;
        }
    }
}

static void put_str(Buf *o, const char *s)
{
    const unsigned char *p;

    put(o, "\"");
    for (p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\')
            put(o, "\\%c", *p);
        else if (*p < 0x20 || *p >= 0x80)
            /* control bytes, and the game's code-page bytes (not UTF-8):
             * escaped one by one, so the file stays valid JSON */
            put(o, "\\u%04x", *p);
        else
            put(o, "%c", *p);
    }
    put(o, "\"");
}

typedef struct {
    const char *root, *mode, *out;
    const ez2_screen_spec *spec;
    Buf layers, notes, sounds;
    int nlayers, nnotes, nsounds;
    /* pictures written, by the game path they were loaded as */
    struct { char name[160]; char rel[200]; int w, h; } *pic;
    int npic, cappic;
    int ncells, nclips;
} Ex;

static void note(Ex *x, const char *fmt, ...)
{
    char line[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    put(&x->notes, "%s", x->nnotes++ ? ",\n    " : "\n    ");
    put_str(&x->notes, line);
    fprintf(stderr, "export-skin: %s\n", line);
}

static int make_dirs(const char *path)
{
    char p[1024];
    size_t i;

    snprintf(p, sizeof p, "%s", path);
    for (i = 1; p[i]; i++)
        if (p[i] == '/' || p[i] == '\\') {
            char c = p[i];
            p[i] = 0;
            if (mkdir_one(p) != 0 && errno != EEXIST)
                return 0;
            p[i] = c;
        }
    return mkdir_one(p) == 0 || errno == EEXIST;
}

/* A game path as a file name: lower case, the separators `_`, `%` kept (a
 * numbered family's pattern fills to the same name its members get). */
static void file_name(const char *game, const char *ext, char *out, size_t n)
{
    size_t k = 0;
    const char *p = game, *dot = strrchr(game, '.');

    for (; *p && p != dot && k + 3 < n; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 0x80) {
            /* a Korean name in the game's code page: ASCII on disk */
            static const char hex[] = "0123456789abcdef";
            out[k++] = hex[c >> 4];
            out[k++] = hex[c & 15];
            continue;
        }
        out[k++] = (char)(c == '\\' || c == '/' || c == ' ' || c == ':' ? '_' : tolower(c));
    }
    out[k] = 0;
    snprintf(out + k, n - k, "%s", ext);
}

/* Write a texture's pixels once; its path relative to DIR, or 0. */
static const char *export_texture(Ex *x, EzTexture *t)
{
    const char *name = t ? ezTextureName(t) : 0;
    char leaf[200], full[1400];
    ez2_image img;
    int i, w, h;

    if (!name || !name[0])
        return 0;
    for (i = 0; i < x->npic; i++)
        if (strcmp(x->pic[i].name, name) == 0)
            return x->pic[i].rel;
    memset(&img, 0, sizeof img);
    img.rgba = ezTexturePixels(t, &w, &h);
    if (!img.rgba)
        return 0;
    img.width = w;
    img.height = h;
    {
        /* named by the game path, whichever way it was loaded: a clip's
         * cells come in resolved, a role's pictures as the game spells them */
        char rel[1024];
        file_name(ezPathAssetRel(name, rel, (int)sizeof rel) ? rel : name, ".png",
                  leaf, sizeof leaf);
    }
    snprintf(full, sizeof full, "%s/cells/%s", x->out, leaf);
    if (!ez2_image_write_png(&img, full)) {
        free(img.rgba);
        note(x, "could not write %s", full);
        return 0;
    }
    free(img.rgba);
    if (x->npic == x->cappic) {
        int cap = x->cappic ? x->cappic * 2 : 64;
        void *p = realloc(x->pic, (size_t)cap * sizeof *x->pic);
        if (!p)
            return 0;
        x->pic = p;
        x->cappic = cap;
    }
    snprintf(x->pic[x->npic].name, sizeof x->pic[0].name, "%s", name);
    snprintf(x->pic[x->npic].rel, sizeof x->pic[0].rel, "cells/%s", leaf);
    ezTextureSize(t, &x->pic[x->npic].w, &x->pic[x->npic].h);
    x->ncells++;
    return x->pic[x->npic++].rel;
}

/* A picture by its game path (the port's own loader and its fallbacks). */
static const char *export_path(Ex *x, const char *game, int *w, int *h)
{
    EzTexture *t = ezTextureLoad(game);
    const char *rel;

    if (!t)
        return 0;
    rel = export_texture(x, t);
    if (w || h)
        ezTextureSize(t, w, h);
    ezTextureFree(t);
    return rel;
}

/* A %d / %02d / %s pattern filled. */
static void fill(const char *pattern, const char *s, int d, char *out, size_t n)
{
    if (strstr(pattern, "%s"))
        snprintf(out, n, pattern, s ? s : "");
    else if (strchr(pattern, '%'))
        snprintf(out, n, pattern, d);
    else
        snprintf(out, n, "%s", pattern);
}

/* Every member of a numbered family (0..99 that load), written; the
 * pattern's own file name (the %d kept) into `rel`. 0 when none loaded. */
static int export_family(Ex *x, const char *pattern, char *rel, size_t n)
{
    char path[EZ2_SCREEN_PATH + 16], leaf[200];
    int v, got = 0;

    for (v = 0; v < 100; v++) {
        fill(pattern, 0, v, path, sizeof path);
        if (export_path(x, path, 0, 0))
            got++;
    }
    file_name(pattern, ".png", leaf, sizeof leaf);
    snprintf(rel, n, "cells/%s", leaf);
    return got;
}

/* ---- clips --------------------------------------------------------------- */

typedef struct {
    int from, to, cell;
    ez2_bga_blit b;
} Run;

static int same_blit(const ez2_bga_blit *a, const ez2_bga_blit *b)
{
    return a->clear == b->clear && a->tex == b->tex && a->argb == b->argb &&
           a->src == b->src && a->dst == b->dst && a->stage == b->stage &&
           memcmp(a->xy, b->xy, sizeof a->xy) == 0 && memcmp(a->uv, b->uv, sizeof a->uv) == 0;
}

/* Bake `c` to clips/<name>.ez2clip. `pattern[L]`, when set, is what clip
 * layer L's cells are really called (a numbered family, "@P" for a digit
 * place) - the texture baked there stands for it. Returns the file's path
 * relative to DIR in `rel`, 0 on failure. */
static int bake_clip(Ex *x, const char *name, const char *source, ez2_bga_clip *c,
                     char (*pattern)[220], int npattern, char *rel, size_t reln)
{
    int frames = ez2_bga_clip_frames(c), period = ez2_bga_clip_period(c);
    int layers = ez2_bga_clip_layers(c), n, f, L, i;
    Run **runs;
    int *nruns, *capruns;
    char (*cell)[200] = 0;          /* copies: export_texture's table moves */
    EzTexture **cell_tex = 0;
    int ncell = 0, capcell = 0;
    char leaf[200], full[1400];
    Buf o = { 0, 0, 0 };
    FILE *fp;

    if (layers <= 0 || frames < 0)
        return 0;
    n = period > frames ? period : frames + 1;
    runs = (Run **)calloc((size_t)layers, sizeof *runs);
    nruns = (int *)calloc((size_t)layers, sizeof *nruns);
    capruns = (int *)calloc((size_t)layers, sizeof *capruns);
    if (!runs || !nruns || !capruns) {
        free(runs); free(nruns); free(capruns);
        return 0;
    }
    for (f = 0; f < n; f++)
        for (L = 0; L < layers; L++) {
            ez2_bga_blit b;
            int ci = -1;

            if (!ez2_bga_clip_blit(c, f, L, &b))
                continue;
            if (!b.clear) {
                for (i = 0; i < ncell; i++)
                    if (cell_tex[i] == b.tex)
                        break;
                if (i == ncell) {
                    const char *r = export_texture(x, b.tex);
                    if (!r)
                        continue;
                    if (ncell == capcell) {
                        void *a, *t2;
                        capcell = capcell ? capcell * 2 : 16;
                        a = realloc(cell, (size_t)capcell * sizeof *cell);
                        if (!a)
                            goto fail;
                        cell = a;
                        t2 = realloc(cell_tex, (size_t)capcell * sizeof *cell_tex);
                        if (!t2)
                            goto fail;
                        cell_tex = t2;
                    }
                    snprintf(cell[ncell], sizeof cell[0], "%s", r);
                    cell_tex[ncell++] = b.tex;
                }
                ci = i;
            }
            if (nruns[L] > 0) {
                Run *last = &runs[L][nruns[L] - 1];
                if (last->to == f - 1 && last->cell == ci && same_blit(&last->b, &b)) {
                    last->to = f;
                    continue;
                }
            }
            if (nruns[L] == capruns[L]) {
                capruns[L] = capruns[L] ? capruns[L] * 2 : 64;
                runs[L] = (Run *)realloc(runs[L], (size_t)capruns[L] * sizeof **runs);
                if (!runs[L])
                    goto fail;
            }
            runs[L][nruns[L]].from = f;
            runs[L][nruns[L]].to = f;
            runs[L][nruns[L]].cell = ci;
            runs[L][nruns[L]].b = b;
            nruns[L]++;
        }

    put(&o, "{\"ez2clip\":1,\"source\":");
    put_str(&o, source);
    put(&o, ",\"fps\":60,\"frames\":%d,\"period\":%d,\"cells\":[", n, period > 0 ? period : n);
    for (i = 0; i < ncell; i++) {
        const char *name_i = cell[i];
        char buf[260];
        /* a layer whose cells are a family: the pattern, not the member */
        for (L = 0; L < layers && L < npattern; L++) {
            int r2;
            if (!pattern[L][0])
                continue;
            for (r2 = 0; r2 < nruns[L]; r2++)
                if (runs[L][r2].cell == i)
                    break;
            if (r2 < nruns[L]) {
                snprintf(buf, sizeof buf, "../%s", pattern[L]);
                name_i = buf;
                break;
            }
        }
        if (name_i == cell[i]) {
            snprintf(buf, sizeof buf, "../%s", cell[i]);
            name_i = buf;
        }
        put(&o, "%s", i ? "," : "");
        put_str(&o, name_i);
    }
    put(&o, "],\"layers\":[");
    for (L = 0; L < layers; L++) {
        put(&o, "%s[", L ? ",\n" : "\n");
        for (i = 0; i < nruns[L]; i++) {
            const Run *r = &runs[L][i];
            const float *q = r->b.xy, *u = r->b.uv;
            put(&o, "%s[%d,%d,%d,%g,%g,%g,%g,%g,%g,%g,%g,%g,%g,%g,%g,%u,%d,%d,%d,0]",
                i ? "," : "", r->from, r->to, r->cell, q[0], q[1], q[2], q[3], q[4], q[5],
                q[6], q[7], u[0], u[1], u[2], u[3], r->b.argb, r->b.src, r->b.dst, r->b.stage);
        }
        put(&o, "]");
    }
    put(&o, "]}\n");

    file_name(name, ".ez2clip", leaf, sizeof leaf);
    snprintf(full, sizeof full, "%s/clips/%s", x->out, leaf);
    fp = fopen(full, "wb");
    if (!fp || fwrite(o.b, 1, o.n, fp) != o.n) {
        if (fp)
            fclose(fp);
        note(x, "could not write %s", full);
        goto fail;
    }
    fclose(fp);
    snprintf(rel, reln, "clips/%s", leaf);
    x->nclips++;
    for (L = 0; L < layers; L++)
        free(runs[L]);
    free(runs); free(nruns); free(capruns); free(cell); free(cell_tex); free(o.b);
    return 1;
fail:
    for (L = 0; L < layers; L++)
        free(runs[L]);
    free(runs); free(nruns); free(capruns); free(cell); free(cell_tex); free(o.b);
    return 0;
}

/* ---- layers ------------------------------------------------------------- */

static const char *anchor_name(int a, int backdrop)
{
    if (backdrop)
        return "Cover";
    switch (a) {
    case EZ2_SCREEN_ANCHOR_LEFT:  return "Left";
    case EZ2_SCREEN_ANCHOR_RIGHT: return "Right";
    case EZ2_SCREEN_ANCHOR_COVER: return "Cover";
    default:                      return "Center";
    }
}

/* The common tail of a plate: conditions, anchor, blend and colour. */
static void put_common(Ex *x, const Terms *t, const Cond *extra, int nextra,
                       int anchor, int with_blend)
{
    Buf *o = &x->layers;
    int i, k;

    put(o, ",\"anchor\":\"%s\"", anchor_name(anchor, t->backdrop));
    if (with_blend && t->has_blend)
        put(o, ",\"blend\":\"Custom\",\"src\":%d,\"dst\":%d", t->src, t->dst);
    if (with_blend && t->has_color) {
        unsigned c = t->color;
        float a = (float)(c >> 24) / 255.0f;
        int src = t->has_blend ? t->src : 5;
        /* the plate multiplies its colour by the opacity unless it blends
         * by alpha (ez_core shade): undo that, so the colour word is exact */
        float k2 = (src == 5 || src == 11) ? 1.0f : (a > 0.0f ? a : 1.0f);
        put(o, ",\"opacity\":%g,\"tint\":[%g,%g,%g]", a,
            (float)((c >> 16) & 0xff) / 255.0f / k2, (float)((c >> 8) & 0xff) / 255.0f / k2,
            (float)(c & 0xff) / 255.0f / k2);
    }
    if (t->nwhen + nextra > 0) {
        put(o, ",\"when\":[");
        for (k = 0, i = 0; i < t->nwhen + nextra; i++) {
            const Cond *c = i < t->nwhen ? &t->when[i] : &extra[i - t->nwhen];
            put(o, "%s{\"channel\":", k++ ? "," : "");
            put_str(o, c->chan);
            put(o, ",\"test\":\"%s\",\"value\":%g}", kWhenTest[c->test], c->value);
        }
        put(o, "]");
    }
}

static void begin_layer(Ex *x, const char *name)
{
    put(&x->layers, "%s{\"name\":", x->nlayers++ ? ",\n    " : "\n    ");
    put_str(&x->layers, name);
}

/* A clip role: baked, then a plate that plays it. */
static void layer_clip(Ex *x, const ez2_screen_clip *rc, const Terms *t,
                       const char *arg, const char *name, const Cond *extra, int nextra,
                       const char *play, const char *start)
{
    char pattern[16][220], rel[256], full[EZ2_SCREEN_PATH + 64];
    const char *ref = ez2_screen_variant_path(rc->path, rc->npath, "");
    ez2_bga_clip *c;
    int k, L;

    memset(pattern, 0, sizeof pattern);
    if (!ref || !ref[0])
        return;
    c = screen_clip_open(x->spec, x->root, x->mode, rc->role, ref, arg);
    if (!c) {
        note(x, "%s: the clip did not open", name);
        return;
    }
    fill(ref, arg, 0, full, sizeof full);
    /* numbered cells: the clip's layers named by the manifest (cell.N),
     * baked with one member, written with the family's pattern */
    for (k = 0; k < rc->ncell; k++) {
        L = rc->cell[k].layer;
        if (L < 0 || L >= 16 || !strchr(rc->cell[k].path, '%'))
            continue;
        {
            char member[EZ2_SCREEN_PATH + 16];
            fill(rc->cell[k].path, 0, 1, member, sizeof member);
            ez2_bga_clip_set_texture(c, L, 0, member);
            export_family(x, rc->cell[k].path, pattern[L], sizeof pattern[L]);
        }
    }
    for (k = 0; k < t->ndigit; k++) {
        const ez2_screen_texture *from = ez2_screen_texture_get(x->spec, t->digit[k].from);
        const char *fp2 = from ? ez2_screen_variant_path(from->path, from->npath, "") : 0;
        char member[EZ2_SCREEN_PATH + 16];

        L = t->digit[k].layer;
        if (!fp2 || L < 0 || L >= 16) {
            note(x, "%s: digit layer %d has no family", name, L);
            continue;
        }
        fill(fp2, 0, 0, member, sizeof member);
        ez2_bga_clip_set_texture(c, L, 0, member);
        export_family(x, fp2, pattern[L], sizeof pattern[L]);
        snprintf(pattern[L] + strlen(pattern[L]), sizeof pattern[L] - strlen(pattern[L]),
                 "@%d", t->digit[k].place);
    }
    if (!bake_clip(x, name, full, c, pattern, 16, rel, sizeof rel)) {
        ez2_bga_clip_free(c);
        return;
    }
    ez2_bga_clip_free(c);
    begin_layer(x, name);
    put(&x->layers, ",\"plate\":{\"source\":\"Clip\",\"clip\":");
    put_str(&x->layers, rel);
    put(&x->layers, ",\"x\":%g,\"y\":%g,\"play\":\"%s\"", rc->has_xy ? rc->x : 0.0f,
        rc->has_xy ? rc->y : 0.0f, play);
    if (start && start[0]) {
        put(&x->layers, ",\"start\":");
        put_str(&x->layers, start);
    }
    if (t->cells[0] || t->ndigit) {
        put(&x->layers, ",\"cell_channel\":");
        put_str(&x->layers, t->cells[0] ? t->cells : t->digit[0].chan);
        if (t->cells_off)
            put(&x->layers, ",\"cell_offset\":%d", t->cells_off);
    }
    put_common(x, t, extra, nextra, rc->anchor, 0);
    put(&x->layers, "}}");
}

static const char *clip_play(const Terms *t, int hold_past_end)
{
    if (t->hold || (t->once && hold_past_end))
        return "OnceHold";
    if (t->once)
        return "Once";
    return "Loop";
}

/* A picture plate at x, y. */
static void layer_picture(Ex *x, const char *name, const char *rel, float px, float py,
                          const Terms *t, const Cond *extra, int nextra, int anchor)
{
    int i;

    begin_layer(x, name);
    put(&x->layers, ",\"plate\":{\"source\":\"Image\",\"image\":");
    put_str(&x->layers, rel);
    put(&x->layers, ",\"x\":%g,\"y\":%g", px, py);
    if (t->has_size)
        put(&x->layers, ",\"width\":%g,\"height\":%g", t->w, t->h);
    else
        /* the LOGICAL size, what the port draws it at: an HD pack's or a
         * native text plate's pixels are more than that */
        for (i = 0; i < x->npic; i++)
            if (strcmp(x->pic[i].rel, rel) == 0 && x->pic[i].w > 0) {
                put(&x->layers, ",\"width\":%d,\"height\":%d", x->pic[i].w, x->pic[i].h);
                break;
            }
    put_common(x, t, extra, nextra, anchor, 1);
    put(&x->layers, "}}");
}

/* A numbered family's members 0..count-1 side by side in one picture (a
 * digit strip, a sprite sheet of one row), written once; its path in
 * `rel` and one member's LOGICAL size (what the port draws it at). */
static int strip_family(Ex *x, const char *pattern, int count, char *rel, size_t reln,
                        float *cell_w, float *cell_h)
{
    unsigned char *px[16] = { 0 };
    int w[16], h[16], d, gw = 0, gh = 0, lw = 0, lh = 0, y, ok = 0;
    ez2_image strip;
    char leaf[200], full[1400];

    if (count > 16)
        count = 16;
    for (d = 0; d < count; d++) {
        char member[EZ2_SCREEN_PATH + 16];
        EzTexture *tx;

        fill(pattern, 0, d, member, sizeof member);
        tx = ezTextureLoad(member);
        px[d] = tx ? ezTexturePixels(tx, &w[d], &h[d]) : 0;
        if (tx && !lw)
            ezTextureSize(tx, &lw, &lh);
        ezTextureFree(tx);
        if (px[d]) {
            if (w[d] > gw) gw = w[d];
            if (h[d] > gh) gh = h[d];
        }
    }
    memset(&strip, 0, sizeof strip);
    if (gw > 0 && gh > 0)
        strip.rgba = (unsigned char *)calloc((size_t)gw * (size_t)count * (size_t)gh, 4);
    if (strip.rgba) {
        char suffix[24];

        strip.width = gw * count;
        strip.height = gh;
        for (d = 0; d < count; d++)
            for (y = 0; px[d] && y < h[d]; y++)
                memcpy(strip.rgba + ((size_t)y * strip.width + (size_t)d * gw) * 4,
                       px[d] + (size_t)y * w[d] * 4, (size_t)w[d] * 4);
        snprintf(suffix, sizeof suffix, "_strip%d.png", count);
        file_name(pattern, suffix, leaf, sizeof leaf);
        snprintf(full, sizeof full, "%s/cells/%s", x->out, leaf);
        if (ez2_image_write_png(&strip, full)) {
            snprintf(rel, reln, "cells/%s", leaf);
            *cell_w = (float)(lw ? lw : gw);
            *cell_h = (float)(lh ? lh : gh);
            x->ncells++;
            ok = 1;
        }
        free(strip.rgba);
    }
    for (d = 0; d < count; d++)
        free(px[d]);
    return ok;
}

/* A %d glyph family showing a number: the ten glyphs as one strip. */
static void layer_digits(Ex *x, const ez2_screen_texture *rt, const Terms *t)
{
    const char *ref = ez2_screen_variant_path(rt->path, rt->npath, "");
    char rel[256];
    float gw, gh;

    if (!ref)
        return;
    {
        if (strip_family(x, ref, 10, rel, sizeof rel, &gw, &gh)) {
            begin_layer(x, rt->role);
            put(&x->layers, ",\"plate\":{\"source\":\"Digits\",\"image\":");
            put_str(&x->layers, rel);
            put(&x->layers, ",\"x\":%g,\"y\":%g", t->has_at ? t->at_x : rt->x,
                t->has_at ? t->at_y : rt->y);
            put(&x->layers, ",\"width\":%g,\"height\":%g", t->has_size ? t->w : gw,
                t->has_size ? t->h : gh);
            put(&x->layers, ",\"digits\":%d,\"zero_pad\":%s,\"spacing\":%g",
                t->digits_w, t->digits_zero ? "true" : "false", t->spacing);
            put_common(x, t, 0, 0, rt->anchor, 1);
            put(&x->layers, "},\"links\":[{\"param\":\"value\",\"channel\":");
            put_str(&x->layers, t->digits);
            put(&x->layers, "}]}");
        } else {
            note(x, "%s: no glyphs loaded", rt->role);
        }
    }
}

/* ---- the credit plate ---------------------------------------------------
 *
 * Not a manifest role: every non-game screen's ShowCredit (core.c's
 * credit_plate_draw, which this mirrors - its textures, places, blends),
 * drawn last. Credits and coins are data (P3): the free-play and coin-mode
 * variants both come in, each shown by `Free play`, the numbers linked. */
static void cond(Cond *c, const char *chan, int test, float value)
{
    memset(c, 0, sizeof *c);
    snprintf(c->chan, sizeof c->chan, "%s", chan);
    c->test = test;
    c->value = value;
}

static void credit_picture(Ex *x, const char *name, const char *game, float px, float py,
                           int src, int dst, const Cond *when, int nwhen)
{
    Terms t;
    const char *rel = export_path(x, game, 0, 0);

    if (!rel)
        return;
    memset(&t, 0, sizeof t);
    t.has_blend = 1;
    t.src = src;
    t.dst = dst;
    layer_picture(x, name, rel, px, py, &t, when, nwhen, 0);
}

/* A sheet of `count` pictures, the one shown picked by `chan` (Still). */
static void credit_sheet(Ex *x, const char *name, const char *pattern, int count,
                         const char *chan, float px, float py, const Cond *when, int nwhen)
{
    char rel[256];
    float cw, ch;
    Terms t;

    if (!strip_family(x, pattern, count, rel, sizeof rel, &cw, &ch))
        return;
    memset(&t, 0, sizeof t);
    t.has_blend = 1;
    t.src = t.dst = 2;
    begin_layer(x, name);
    put(&x->layers, ",\"plate\":{\"source\":\"Image\",\"image\":");
    put_str(&x->layers, rel);
    put(&x->layers, ",\"x\":%g,\"y\":%g,\"width\":%g,\"height\":%g,\"columns\":%d,"
                    "\"play\":\"Still\"", px, py, cw, ch, count);
    put_common(x, &t, when, nwhen, 0, 1);
    put(&x->layers, "},\"links\":[{\"param\":\"frame\",\"channel\":");
    put_str(&x->layers, chan);
    put(&x->layers, "}]}");
}

static void export_credit_plate(Ex *x)
{
    static const char *const kSprite[2] = { "system\\Common\\Freeplay.bmp",
                                            "system\\Common\\Credits.bmp" };
    int v;

    for (v = 0; v < 2; v++) {
        Cond when[3];
        EzTexture *sp = ezTextureLoad(kSprite[v]);
        int w = 0, h = 0;
        float px, py = 440.0f;

        if (sp)
            ezTextureSize(sp, &w, &h);
        ezTextureFree(sp);
        px = (640.0f - (float)w) * 0.5f;
        cond(&when[0], "Credit shown", W_ON, 0);
        cond(&when[1], "Free play", v == 0 ? W_ON : W_OFF, 0);
        credit_picture(x, v ? "credit plate mask" : "free play mask",
                       "system\\Common\\Credits_mask.bmp", px, py, 1, 3, when, 2);
        credit_picture(x, v ? "credit plate" : "free play plate", kSprite[v], px, py, 2, 2,
                       when, 2);
        if (v == 0)
            continue;
        /* the credit count: one digit at +130, two at +124 / +133 */
        {
            char rel[256];
            float gw, gh;

            if (strip_family(x, "system\\Common\\Credits_%d.bmp", 10, rel, sizeof rel, &gw, &gh)) {
                Terms t;
                int two;

                memset(&t, 0, sizeof t);
                t.has_blend = 1;
                t.src = t.dst = 2;
                for (two = 0; two < 2; two++) {
                    cond(&when[2], "Credits", two ? W_ATLEAST : W_BELOW, 10.0f);
                    begin_layer(x, two ? "credits (two digits)" : "credits");
                    put(&x->layers, ",\"plate\":{\"source\":\"Digits\",\"image\":");
                    put_str(&x->layers, rel);
                    put(&x->layers, ",\"x\":%g,\"y\":%g,\"width\":%g,\"height\":%g,"
                                    "\"digits\":%d,\"spacing\":%g",
                        px + (two ? 124.0f : 130.0f), py + 8.0f, gw, gh, two ? 2 : 1,
                        two ? 9.0f : 0.0f);
                    put_common(x, &t, when, 3, 0, 1);
                    put(&x->layers, "},\"links\":[{\"param\":\"value\",\"channel\":\"Credits\"}]}");
                }
            }
        }
        credit_sheet(x, "coins", "system\\Common\\Credits_S%d.bmp", 11, "Coins",
                     px + 150.0f - 2.5f, py + 9.0f, when, 2);
        credit_sheet(x, "coins per credit", "system\\Common\\Credits_Sb%d.bmp", 11,
                     "Coins per credit", px + 168.0f - 1.0f, py + 9.0f, when, 2);
    }
}

/* ---- the screen ---------------------------------------------------------- */

static void export_clip(Ex *x, int i)
{
    const ez2_screen_spec *s = x->spec;
    int p;

    {
        const ez2_screen_clip *rc = &s->clip[i];
        Terms t;

        parse_terms(rc->data, &t);
        if (!rc->data[0])
            note(x, "clip.%s has no data (the inventory is incomplete)", rc->role);
        if (t.none)
            return;
        if (t.phase) {
            /* a clip screen's: on each page (phase) that names it, from the
             * page's start - the first page's is the screen's start */
            for (p = 0; p < s->nphase; p++) {
                Cond page;
                char nm[EZ2_SCREEN_ROLE + 16];

                if (!ez2_ci_equal(s->phase[p].clip, rc->role))
                    continue;
                memset(&page, 0, sizeof page);
                snprintf(page.chan, sizeof page.chan, "Menu page");
                page.test = W_IS;
                page.value = (float)p;
                snprintf(nm, sizeof nm, "%s (phase %d)", rc->role, p + 1);
                layer_clip(x, rc, &t, 0, nm, &page, 1, rc->hold ? "OnceHold" : "Once",
                           p ? "Menu page" : "");
            }
            return;
        }
        if (t.nper > 0) {
            int k;
            for (k = 0; k < t.nper; k++) {
                Cond per;
                char nm[EZ2_SCREEN_ROLE + 80];

                memset(&per, 0, sizeof per);
                snprintf(per.chan, sizeof per.chan, "%s", t.per);
                per.test = W_IS;
                per.value = (float)k;
                snprintf(nm, sizeof nm, "%s %s", rc->role, t.per_v[k]);
                layer_clip(x, rc, &t, t.per_v[k], nm, &per, 1, clip_play(&t, rc->hold), t.start);
            }
            return;
        }
        if (t.code)
            note(x, "clip.%s: drawn by code the terms do not cover - placed as it stands", rc->role);
        layer_clip(x, rc, &t, 0, rc->role, 0, 0, clip_play(&t, rc->hold), t.start);
    }
}

static void export_texture_role(Ex *x, int i)
{
    const ez2_screen_spec *s = x->spec;
    int j;

    do {
        const ez2_screen_texture *rt = &s->texture[i];
        const char *ref = ez2_screen_variant_path(rt->path, rt->npath, "");
        const ez2_screen_texture *family = 0;
        Terms t;
        char base[EZ2_SCREEN_ROLE];

        parse_terms(rt->data, &t);
        /* a member of a %s family: `plate.basicmode_5KeyMix` under `plate` */
        snprintf(base, sizeof base, "%s", rt->role);
        if (strchr(base, '.')) {
            *strrchr(base, '.') = 0;
            family = ez2_screen_texture_get(s, base);
        }
        if (!rt->data[0])
            note(x, "texture.%s has no data (the inventory is incomplete)", rt->role);
        if (t.none)
            continue;
        if (family && (!ref || !ref[0])) {
            const char *fref = ez2_screen_variant_path(family->path, family->npath, "");
            const char *leaf = rt->role + strlen(base) + 1, *rel;
            char member[EZ2_SCREEN_PATH + 64];
            Terms ft;

            if (!fref)
                continue;
            parse_terms(family->data, &ft);
            if (!t.has_blend && ft.has_blend) { t.has_blend = 1; t.src = ft.src; t.dst = ft.dst; }
            if (!t.has_color && ft.has_color) { t.has_color = 1; t.color = ft.color; }
            fill(fref, leaf, 0, member, sizeof member);
            rel = export_path(x, member, 0, 0);
            if (!rel) {
                note(x, "texture.%s: %s did not load", rt->role, member);
                continue;
            }
            if (t.pick[0]) {
                /* the entry, and the entry when it is the selection */
                Cond sel;
                char nm[EZ2_SCREEN_ROLE + 16];
                Terms hi = t;

                cond(&sel, t.pick, W_NOT, (float)t.pick_n);
                layer_picture(x, rt->role, rel, rt->x, rt->y, &t, &sel, 1, rt->anchor);
                cond(&sel, t.pick, W_IS, (float)t.pick_n);
                hi.has_color = 1;
                hi.color = t.pick_color;
                snprintf(nm, sizeof nm, "%s (selected)", rt->role);
                layer_picture(x, nm, rel, rt->x, rt->y, &hi, &sel, 1, rt->anchor);
            } else {
                layer_picture(x, rt->role, rel, rt->x, rt->y, &t, 0, 0, rt->anchor);
            }
            continue;
        }
        if (!ref || !ref[0])
            continue;
        if (t.digits[0]) {
            layer_digits(x, rt, &t);
            continue;
        }
        if (t.nper > 0) {
            int k;
            for (k = 0; k < t.nper; k++) {
                Cond per;
                char member[EZ2_SCREEN_PATH + 64], nm[EZ2_SCREEN_ROLE + 80];
                const char *rel;

                memset(&per, 0, sizeof per);
                snprintf(per.chan, sizeof per.chan, "%s", t.per);
                per.test = W_IS;
                per.value = (float)k;
                fill(ref, t.per_v[k], 0, member, sizeof member);
                snprintf(nm, sizeof nm, "%s %s", rt->role, t.per_v[k]);
                rel = export_path(x, member, 0, 0);
                if (rel)
                    layer_picture(x, nm, rel, t.has_at ? t.at_x : rt->x,
                                  t.has_at ? t.at_y : rt->y, &t, &per, 1, rt->anchor);
            }
            continue;
        }
        if (strchr(ref, '%')) {
            /* a family placed by its members (above) or by the code */
            int members = 0;
            for (j = 0; j < s->ntexture; j++)
                if (strncmp(s->texture[j].role, rt->role, strlen(rt->role)) == 0 &&
                    s->texture[j].role[strlen(rt->role)] == '.')
                    members++;
            if (!members)
                note(x, "texture.%s: a family the code fills - not placed", rt->role);
            continue;
        }
        {
            const char *rel = export_path(x, ref, 0, 0);
            if (t.code)
                note(x, "texture.%s: drawn by code the terms do not cover - placed as it stands", rt->role);
            if (rel)
                layer_picture(x, rt->role, rel, t.has_at ? t.at_x : rt->x,
                              t.has_at ? t.at_y : rt->y, &t, 0, 0, rt->anchor);
            else
                note(x, "texture.%s: %s did not load", rt->role, ref);
        }
    } while (0);
}

static void export_movie(Ex *x, int i)
{
    {
        const ez2_screen_movie *m = &x->spec->movie[i];
        Terms t;
        char slot[EZ2_SCREEN_ROLE + 8];

        parse_terms(m->data, &t);
        if (t.none)
            return;
        snprintf(slot, sizeof slot, "movie.%s", m->role);
        begin_layer(x, slot);
        put(&x->layers, ",\"plate\":{\"source\":\"Slot\",\"slot\":");
        put_str(&x->layers, slot);
        put(&x->layers, ",\"width\":640,\"height\":480");
        put_common(x, &t, 0, 0, 0, 0);
        put(&x->layers, "}}");
        note(x, "movie.%s: a picture slot the port fills (SKIN-EDITOR-ROADMAP.md A3)", m->role);
    }
}

static void export_text(Ex *x, int i)
{
    {
        const ez2_screen_text *tp = &x->spec->text[i];

        begin_layer(x, tp->role);
        put(&x->layers, ",\"text\":{\"words\":\"{text.%s}\",\"x\":%g,\"y\":%g,\"size\":%g,"
                        "\"align\":%d,\"color\":%u,\"phase\":%d}}",
            tp->role, tp->x, tp->y, tp->size, tp->align, tp->color, tp->phase);
    }
}

static void export_sounds(Ex *x)
{
    int i;

    for (i = 0; i < x->spec->nsound; i++) {
        const ez2_screen_sound *sd = &x->spec->sound[i];
        const char *ref = ez2_screen_variant_path(sd->path, sd->npath, "");

        put(&x->sounds, "%s{\"role\":", x->nsounds++ ? ",\n    " : "\n    ");
        put_str(&x->sounds, sd->role);
        put(&x->sounds, ",\"path\":");
        put_str(&x->sounds, ref ? ref : "");
        put(&x->sounds, ",\"data\":");
        put_str(&x->sounds, sd->data);
        put(&x->sounds, "}");
    }
}

static const char *manifest_of(const char *screen)
{
    if (!strcmp(screen, "mode") || !strcmp(screen, "modeselect"))
        return "modeselect.ini";
    return 0;
}

int skin_export(const char *root, const char *mode_name, const char *screen, const char *outdir)
{
    char file[96], path[1400];
    ez2_screen_spec *spec;
    Ex x;
    FILE *f;
    Buf o = { 0, 0, 0 };

    if (!screen || !outdir)
        return 2;
    if (manifest_of(screen))
        snprintf(file, sizeof file, "%s", manifest_of(screen));
    else
        snprintf(file, sizeof file, "%s.ini", screen);
    spec = screen_spec_reload(0, file);
    if (!spec) {
        fprintf(stderr, "export-skin: no screens/%s\n", file);
        return 2;
    }
    snprintf(path, sizeof path, "%s/cells", outdir);
    if (!make_dirs(path)) {
        fprintf(stderr, "export-skin: cannot make %s\n", path);
        free(spec);
        return 2;
    }
    snprintf(path, sizeof path, "%s/clips", outdir);
    make_dirs(path);

    memset(&x, 0, sizeof x);
    x.root = root;
    x.mode = mode_name;
    x.out = outdir;
    x.spec = spec;
    if (root && root[0])
        screen_spec_set_root(root);
    /* DRAW ORDER IS THE MANIFEST'S: its roles are listed the way the
     * screen draws them (the movie, the scanline, the gradient, the
     * layout ...), across the kinds - `order` keeps that */
    {
        int k, i, n = spec->nroles;

        for (k = 0; k < n; k++) {
            for (i = 0; i < spec->nmovie; i++)
                if (spec->movie[i].order == k) export_movie(&x, i);
            for (i = 0; i < spec->nclip; i++)
                if (spec->clip[i].order == k) export_clip(&x, i);
            for (i = 0; i < spec->ntexture; i++)
                if (spec->texture[i].order == k) export_texture_role(&x, i);
            for (i = 0; i < spec->ntext; i++)
                if (spec->text[i].order == k) export_text(&x, i);
        }
    }
    /* the credit plate, last - on a clip screen that asks for it, and on
     * every C screen that carries ShowCredit */
    if (spec->credit || strcmp(file, "title.ini") == 0 || strcmp(file, "modeselect.ini") == 0 ||
        strcmp(file, "select.ini") == 0 || strcmp(file, "result.ini") == 0 ||
        strcmp(file, "ranking.ini") == 0)
        export_credit_plate(&x);
    export_sounds(&x);

    put(&o, "{\"ez2classic\":1,\"screen\":");
    put_str(&o, spec->name[0] ? spec->name : screen);
    put(&o, ",\"manifest\":");
    put_str(&o, file);
    put(&o, ",\"mode\":");
    put_str(&o, mode_name ? mode_name : "");
    put(&o, ",\"clear\":%u", spec->clear ? spec->clear : 0xff000000u);
    put(&o, ",\"credit\":%s,\n  \"layers\":[%s\n  ],\n  \"sounds\":[%s\n  ],\n  \"notes\":[%s\n  ]}\n",
        spec->credit ? "true" : "false", x.layers.b ? x.layers.b : "",
        x.sounds.b ? x.sounds.b : "", x.notes.b ? x.notes.b : "");
    snprintf(path, sizeof path, "%s/skin.json", outdir);
    f = fopen(path, "wb");
    if (!f || fwrite(o.b, 1, o.n, f) != o.n) {
        fprintf(stderr, "export-skin: cannot write %s\n", path);
        if (f)
            fclose(f);
        return 2;
    }
    fclose(f);
    printf("export-skin: %s - %d layers, %d pictures, %d clips, %d notes -> %s\n",
           screen, x.nlayers, x.ncells, x.nclips, x.nnotes, path);
    free(o.b);
    free(x.layers.b);
    free(x.notes.b);
    free(x.sounds.b);
    free(x.pic);
    free(spec);
    return 0;
}
