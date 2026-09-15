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

enum { S_NONE, S_SCREEN, S_CLIP, S_SOUND, S_PHASE };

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

/* One key of one section. `art_only` is the overlay's rule: a timing key
 * is refused and counted. Returns 1 when applied. */
static int apply(ez2_screen_spec *s, int sec, int idx, char *k, char *v,
                 int art_only)
{
    if (sec == S_SCREEN) {
        if (art_only) { s->refused++; return 0; }
        if (ez2_ci_equal(k, "name"))   snprintf(s->name, sizeof s->name, "%s", v);
        else if (ez2_ci_equal(k, "credit")) s->credit = yes(v);
        else if (ez2_ci_equal(k, "coins"))  s->coins = yes(v);
        else return 0;
        return 1;
    }
    if (sec == S_CLIP) {
        ez2_screen_clip *c;
        if (idx < 1 || idx > EZ2_SCREEN_CLIPS)
            return 0;
        c = &s->clip[idx - 1];
        if (idx > s->nclip) {
            if (art_only)            /* an overlay may not add a clip */
                { s->refused++; return 0; }
            s->nclip = idx;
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
        if (ez2_ci_equal(k, "x")) { c->x = (float)atof(v); return 1; }
        if (ez2_ci_equal(k, "y")) { c->y = (float)atof(v); return 1; }
        if (ez2_ci_equal(k, "past_end")) {
            if (art_only) { s->refused++; return 0; }
            c->hold = ez2_ci_equal(v, "hold");
            return 1;
        }
        return 0;
    }
    if (sec == S_SOUND) {
        ez2_screen_sound *d;
        if (idx < 1 || idx > EZ2_SCREEN_SOUNDS)
            return 0;
        d = &s->sound[idx - 1];
        if (idx > s->nsound) {
            if (art_only) { s->refused++; return 0; }
            s->nsound = idx;
        }
        if (ez2_ci_equal(k, "path")) { set_variant(d->path, &d->npath, "", v); return 1; }
        if (strncmp(k, "path.", 5) == 0) { set_variant(d->path, &d->npath, k + 5, v); return 1; }
        if (ez2_ci_equal(k, "loop")) {
            if (art_only) { s->refused++; return 0; }
            d->loop = yes(v);
            return 1;
        }
        return 0;
    }
    if (sec == S_PHASE) {
        ez2_screen_phase *p;
        if (art_only) { s->refused++; return 0; }
        if (idx < 1 || idx > EZ2_SCREEN_PHASES)
            return 0;
        p = &s->phase[idx - 1];
        if (idx > s->nphase)
            s->nphase = idx;
        if (ez2_ci_equal(k, "clip"))         p->clip = atoi(v);
        else if (ez2_ci_equal(k, "sound"))   p->sound = atoi(v);
        else if (ez2_ci_equal(k, "min"))     p->min_ticks = atoi(v);
        else if (ez2_ci_equal(k, "end"))     parse_end(p, v);
        else if (ez2_ci_equal(k, "press"))
            p->press = ez2_ci_equal(v, "start") ? EZ2_SCREEN_PRESS_START
                     : ez2_ci_equal(v, "playkey") ? EZ2_SCREEN_PRESS_PLAYKEY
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
    int sec = S_NONE, idx = 0, applied = 0;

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
            idx = dot ? atoi(dot + 1) : 0;
            if (dot) *dot = 0;
            if (ez2_ci_equal(line + 1, "screen"))      sec = S_SCREEN;
            else if (ez2_ci_equal(line + 1, "clip"))   sec = S_CLIP;
            else if (ez2_ci_equal(line + 1, "sound"))  sec = S_SOUND;
            else if (ez2_ci_equal(line + 1, "phase"))  sec = S_PHASE;
            else sec = S_NONE;
            continue;
        }
        eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        ez2_trim(line);
        ez2_trim(eq + 1);
        applied += apply(s, sec, idx, line, eq + 1, art_only);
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
    return out->nphase >= 1;
}

int ez2_screenspec_load(const char *path, ez2_screen_spec *out)
{
    size_t n = 0;
    char *d = slurp(path, &n);
    int rc;

    if (!d) { memset(out, 0, sizeof *out); return 0; }
    rc = ez2_screenspec_parse(d, n, out);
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
    free(d);
    return rc;
}
