/* The screen composer's model. See screens.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * Ported from tools/editor/screens.py and common.py (read_ini, ini_merge,
 * game_rel, matcher) line by line, with Python's dict orders kept: an INI's
 * sections in file order, a repeated one merged into the first; a theme's
 * keys as they come; round() half to even. */
#include "screens.h"

#include "tree.h"
#include "../../../ez2/file.h"
#include "../../../ez2/vfs.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ---- the screens: review.SCREENS in play order -------------------------------- */

static const ez2_screen_recipe kRecipes[] = {
    { "warning", "warning", "warning.ini", "warning", { "--start", "warning", "--frames", "90" }, 0, 1 },
    { "title", "title", "title.ini", "title", { "--start", "title" }, 200, 3 },
    { "mode", "mode select", "modeselect.ini", "mode", { "--start", "mode" }, 0, 1 },
    { "modeintro", "mode intro", "modeintro.ini", "modeintro", { "--start", "modeintro", "--frames", "90" }, 0, 1 },
    { "select", "song select", "select.ini", "select", { "--select", "--auto", "--mode", "5KeyMix" }, 150, 8 },
    { "play", "play", "play.ini", "play", { "--select", "--auto", "--mode", "5KeyMix" }, 600, 8 },
    { "result", "result", "result.ini", "result", { "--select", "--auto", "--mode", "5KeyMix" }, 0, 8 },
    { "interlude", "interlude", "interlude.ini", "modeintro", { "--start", "interlude", "--frames", "90" }, 0, 1 },
    { "gameover", "game over", "gameover.ini", "gameover", { "--start", "gameover", "--frames", "90" }, 0, 1 },
    { "ending", "ending", "ending.ini", "ending", { "--start", "ending", "--frames", "90" }, 0, 1 },
    { "name", "ranking / name entry", "ranking.ini", "name", { "--start", "name", "--frames", "90" }, 0, 1 },
    { "test", "test menu", "testmenu.ini", "test", { "--start", "test", "--frames", "2" }, 0, 1 },
    { "warningshort", "warning (short)", "warningshort.ini", "warningshort",
      { "--start", "warningshort", "--frames", "90" }, 0, 1 },
    { "tutorial", "tutorial", "tutorial.ini", 0, { "--start", "tutorial", "--frames", "90" }, 0, 1 },
    { "totalresult", "total result (Radio)", "totalresult.ini", "totalresult",
      { "--start", "totalresult", "--mode", "5RadioMix", "--frames", "90" }, 0, 1 },
};

int ez2_screen_recipes(const ez2_screen_recipe **out)
{
    *out = kRecipes;
    return (int)(sizeof kRecipes / sizeof *kRecipes);
}

const ez2_screen_recipe *ez2_screen_recipe_find(const char *name)
{
    size_t i;
    for (i = 0; i < sizeof kRecipes / sizeof *kRecipes; i++)
        if (!strcmp(kRecipes[i].name, name))
            return &kRecipes[i];
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

int ez2_screen_list(const char *screens_dir, ez2_screen_entry *out, int max)
{
    int n = 0, i, nf = 0, k;
    char **files = 0;
    DIR *d;
    struct dirent *e;
    for (i = 0; i < (int)(sizeof kRecipes / sizeof *kRecipes) && n < max; i++) {
        if (!kRecipes[i].manifest)
            continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", kRecipes[i].name);
        snprintf(out[n].manifest, sizeof out[n].manifest, "%s", kRecipes[i].manifest);
        snprintf(out[n].label, sizeof out[n].label, "%s", kRecipes[i].label);
        n++;
    }
    if ((d = opendir(screens_dir)) != 0) {
        while ((e = readdir(d)) != 0) {
            size_t l = strlen(e->d_name);
            if (l > 4 && !strcmp(e->d_name + l - 4, ".ini")) {
                files = (char **)realloc(files, (size_t)(nf + 1) * sizeof *files);
                files[nf] = (char *)malloc(l + 1);
                memcpy(files[nf++], e->d_name, l + 1);
            }
        }
        closedir(d);
    }
    qsort(files, (size_t)nf, sizeof *files, cmp_str);
    for (i = 0; i < nf; i++) {
        int seen = !strcmp(files[i], "flow.ini");
        for (k = 0; k < n && !seen; k++)
            seen = !strcmp(out[k].manifest, files[i]);
        if (!seen && n < max) {
            snprintf(out[n].name, sizeof out[n].name, "%.*s", (int)strlen(files[i]) - 4, files[i]);
            snprintf(out[n].manifest, sizeof out[n].manifest, "%s", files[i]);
            snprintf(out[n].label, sizeof out[n].label, "%s (custom)", out[n].name);
            n++;
        }
        free(files[i]);
    }
    free(files);
    return n;
}

int ez2_screen_manifest(const char *screens_dir, const char *name, char *out, size_t n)
{
    ez2_screen_entry e[64];
    int c = ez2_screen_list(screens_dir, e, 64), i;
    for (i = 0; i < c; i++)
        if (!strcmp(e[i].name, name)) {
            snprintf(out, n, "%s", e[i].manifest);
            return 1;
        }
    return 0;
}

/* ---- INI: common.read_ini ------------------------------------------------------- */

typedef struct { char *k, *v; } kv_t;
typedef struct { char *name; kv_t *kv; int n; } sec_t;
typedef struct { sec_t *s; int n; } ini_t;

static char *sdup(const char *s, size_t n)
{
    char *d = (char *)malloc(n + 1);
    memcpy(d, s, n);
    d[n] = 0;
    return d;
}

static void trim(const char **a, const char **b)
{
    while (*a < *b && isspace((unsigned char)**a)) (*a)++;
    while (*b > *a && isspace((unsigned char)(*b)[-1])) (*b)--;
}

/* the text's lines, as Python's splitlines (\n, \r\n, \r) */
static char **split_lines(const char *text, size_t len, int *count)
{
    char **lines = 0;
    int n = 0;
    size_t i = 0, start = 0;
    while (i <= len) {
        if (i == len || text[i] == '\n' || text[i] == '\r') {
            if (i == len && start == len)
                break;
            lines = (char **)realloc(lines, (size_t)(n + 1) * sizeof *lines);
            lines[n++] = sdup(text + start, i - start);
            if (i < len && text[i] == '\r' && i + 1 < len && text[i + 1] == '\n')
                i++;
            start = i + 1;
        }
        i++;
    }
    *count = n;
    return lines;
}

static void free_lines(char **l, int n)
{
    int i;
    for (i = 0; i < n; i++) free(l[i]);
    free(l);
}

static char *read_text(const char *path, size_t *len)
{
    unsigned char *b = ez2_file_read(path, len);
    if (b && *len >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) {
        memmove(b, b + 3, *len - 3);
        *len -= 3;
    }
    return (char *)b;
}

static sec_t *ini_sec(ini_t *ini, const char *name)
{
    int i;
    for (i = 0; i < ini->n; i++)
        if (!strcmp(ini->s[i].name, name))
            return &ini->s[i];
    return 0;
}

static const char *sec_get(const sec_t *s, const char *k)
{
    int i;
    if (!s) return 0;
    for (i = 0; i < s->n; i++)
        if (!strcmp(s->kv[i].k, k))
            return s->kv[i].v;
    return 0;
}

static void read_ini(const char *path, ini_t *ini)
{
    size_t len = 0;
    char *text = read_text(path, &len);
    char **lines;
    int n, i;
    sec_t *cur = 0;
    memset(ini, 0, sizeof *ini);
    if (!text)
        return;
    lines = split_lines(text, len, &n);
    for (i = 0; i < n; i++) {
        const char *a = lines[i], *b = strchr(lines[i], ';');
        if (!b) b = a + strlen(a);
        trim(&a, &b);
        if (a == b)
            continue;
        if (*a == '[' && memchr(a, ']', (size_t)(b - a))) {
            const char *na = a + 1, *nb = (const char *)memchr(a, ']', (size_t)(b - a));
            char *name;
            trim(&na, &nb);
            name = sdup(na, (size_t)(nb - na));
            if (!(cur = ini_sec(ini, name))) {
                ini->s = (sec_t *)realloc(ini->s, (size_t)(ini->n + 1) * sizeof *ini->s);
                cur = &ini->s[ini->n++];
                cur->name = name;
                cur->kv = 0;
                cur->n = 0;
            } else {
                free(name);
            }
        } else if (memchr(a, '=', (size_t)(b - a)) && cur) {
            const char *eq = (const char *)memchr(a, '=', (size_t)(b - a));
            const char *ka = a, *kb = eq, *va = eq + 1, *vb = b;
            char *k;
            trim(&ka, &kb);
            trim(&va, &vb);
            k = sdup(ka, (size_t)(kb - ka));
            if (sec_get(cur, k)) {       /* setdefault? no: a later value replaces */
                int j;
                for (j = 0; j < cur->n; j++)
                    if (!strcmp(cur->kv[j].k, k)) {
                        free(cur->kv[j].v);
                        cur->kv[j].v = sdup(va, (size_t)(vb - va));
                    }
                free(k);
            } else {
                cur->kv = (kv_t *)realloc(cur->kv, (size_t)(cur->n + 1) * sizeof *cur->kv);
                cur->kv[cur->n].k = k;
                cur->kv[cur->n++].v = sdup(va, (size_t)(vb - va));
            }
        }
    }
    free_lines(lines, n);
    free(text);
}

static void free_ini(ini_t *ini)
{
    int i, j;
    for (i = 0; i < ini->n; i++) {
        for (j = 0; j < ini->s[i].n; j++) {
            free(ini->s[i].kv[j].k);
            free(ini->s[i].kv[j].v);
        }
        free(ini->s[i].kv);
        free(ini->s[i].name);
    }
    free(ini->s);
    memset(ini, 0, sizeof *ini);
}

/* ---- INI: common.ini_merge ------------------------------------------------------- */

typedef struct { const char *k, *v; int done; } pk_t;
typedef struct { const char *name; int remove; pk_t *k; int n; } ps_t;

static ps_t *pend_find(ps_t *p, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(p[i].name, name))
            return &p[i];
    return 0;
}

/* the keys still owed (Python's truthy dict) */
static int pend_live(const ps_t *p)
{
    int i;
    if (!p || p->remove)
        return 0;
    for (i = 0; i < p->n; i++)
        if (!p->k[i].done)
            return 1;
    return 0;
}

typedef struct { char **l; int n, cap; } out_t;

static void out_add(out_t *o, char *line)
{
    if (o->n == o->cap) {
        o->cap = o->cap ? o->cap * 2 : 64;
        o->l = (char **)realloc(o->l, (size_t)o->cap * sizeof *o->l);
    }
    o->l[o->n++] = line;
}

static char *fmt_kv(const char *k, const char *v)
{
    size_t n = strlen(k) + strlen(v) + 4;
    char *s = (char *)malloc(n);
    snprintf(s, n, "%s = %s", k, v);
    return s;
}

static void flush(out_t *o, ps_t *p)
{
    int i;
    if (!pend_live(p))
        return;
    for (i = 0; i < p->n; i++)
        if (!p->k[i].done) {
            if (p->k[i].v)
                out_add(o, fmt_kv(p->k[i].k, p->k[i].v));
            p->k[i].done = 1;
        }
}

static int blank(const char *s)
{
    for (; *s; s++)
        if (!isspace((unsigned char)*s))
            return 0;
    return 1;
}

int ez2_ini_merge(const char *path, const ez2_ini_update *u, int n, const char *const *header)
{
    size_t len = 0;
    char *text = read_text(path, &len), *sec = 0, tmp[1300];
    char **lines;
    int nl = 0, i, j, drop = 0, np = 0, ok;
    ps_t *pend = 0;
    out_t o;
    FILE *f;

    memset(&o, 0, sizeof o);
    if (text) {
        lines = split_lines(text, len, &nl);
    } else {
        lines = 0;
        for (i = 0; header && header[i]; i++) {
            lines = (char **)realloc(lines, (size_t)(nl + 1) * sizeof *lines);
            lines[nl++] = sdup(header[i], strlen(header[i]));
        }
    }
    /* the pending updates, sections and keys in the order given */
    for (i = 0; i < n; i++) {
        ps_t *p = pend_find(pend, np, u[i].section);
        if (!p) {
            pend = (ps_t *)realloc(pend, (size_t)(np + 1) * sizeof *pend);
            p = &pend[np++];
            p->name = u[i].section;
            p->remove = 0;
            p->k = 0;
            p->n = 0;
        }
        if (u[i].remove_section) {
            p->remove = 1;
            continue;
        }
        for (j = 0; j < p->n; j++)
            if (!strcmp(p->k[j].k, u[i].key))
                break;
        if (j == p->n) {
            p->k = (pk_t *)realloc(p->k, (size_t)(p->n + 1) * sizeof *p->k);
            p->n++;
        }
        p->k[j].k = u[i].key;
        p->k[j].v = u[i].value;
        p->k[j].done = 0;
    }

    for (i = 0; i < nl; i++) {
        const char *line = lines[i], *a = line, *b = strchr(line, ';');
        if (!b) b = a + strlen(a);
        trim(&a, &b);
        if (a < b && *a == '[' && memchr(a, ']', (size_t)(b - a))) {
            const char *na = a + 1, *nb = (const char *)memchr(a, ']', (size_t)(b - a));
            ps_t *p;
            if (sec && !drop) {
                /* before the next header: what the previous section still
                 * owes, after its last key rather than after trailing blanks */
                int t0 = o.n, k;
                while (o.n && blank(o.l[o.n - 1]))
                    o.n--;
                {
                    int nt = t0 - o.n;
                    char **tail = (char **)malloc((size_t)(nt ? nt : 1) * sizeof *tail);
                    for (k = 0; k < nt; k++)
                        tail[k] = o.l[o.n + k];
                    flush(&o, pend_find(pend, np, sec));
                    for (k = 0; k < nt; k++)
                        out_add(&o, tail[k]);
                    free(tail);
                }
            }
            trim(&na, &nb);
            free(sec);
            sec = sdup(na, (size_t)(nb - na));
            p = pend_find(pend, np, sec);
            drop = p && p->remove;
            if (!drop)
                out_add(&o, sdup(line, strlen(line)));
            continue;
        }
        if (drop)
            continue;
        if (sec && pend_live(pend_find(pend, np, sec)) && memchr(a, '=', (size_t)(b - a))) {
            ps_t *p = pend_find(pend, np, sec);
            const char *ka = a, *kb = (const char *)memchr(a, '=', (size_t)(b - a));
            char key[256];
            trim(&ka, &kb);
            snprintf(key, sizeof key, "%.*s", (int)(kb - ka), ka);
            for (j = 0; j < p->n; j++)
                if (!p->k[j].done && !strcmp(p->k[j].k, key))
                    break;
            if (j < p->n) {
                p->k[j].done = 1;
                if (p->k[j].v) {
                    const char *c = strchr(line, ';');
                    char *s = fmt_kv(key, p->k[j].v);
                    if (c) {
                        size_t sl = strlen(s), cl = strlen(c);
                        s = (char *)realloc(s, sl + 4 + cl + 1);
                        memcpy(s + sl, "    ", 4);
                        memcpy(s + sl + 4, c, cl + 1);
                    }
                    out_add(&o, s);
                }
                continue;
            }
        }
        out_add(&o, sdup(line, strlen(line)));
    }
    if (sec && !drop)
        flush(&o, pend_find(pend, np, sec));
    for (i = 0; i < np; i++) {
        int any = 0;
        if (!pend_live(&pend[i]))
            continue;
        for (j = 0; j < pend[i].n; j++)
            any |= !pend[i].k[j].done && pend[i].k[j].v != 0;
        if (!any)
            continue;
        if (o.n && !blank(o.l[o.n - 1]))
            out_add(&o, sdup("", 0));
        snprintf(tmp, sizeof tmp, "[%s]", pend[i].name);
        out_add(&o, sdup(tmp, strlen(tmp)));
        for (j = 0; j < pend[i].n; j++)
            if (!pend[i].k[j].done && pend[i].k[j].v)
                out_add(&o, fmt_kv(pend[i].k[j].k, pend[i].k[j].v));
    }
    /* written to a .tmp and moved over */
    ez2_vfs_makedirs(path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "wb");
    ok = f != 0;
    for (i = 0; f && i < o.n; i++) {
        fputs(o.l[i], f);
        fputc('\n', f);
    }
    if (f && o.n == 0)
        fputc('\n', f);                  /* "\n".join([]) + "\n" */
    if (f)
        ok = fclose(f) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    for (i = 0; i < o.n; i++) free(o.l[i]);
    free(o.l);
    for (i = 0; i < np; i++) free(pend[i].k);
    free(pend);
    free(sec);
    free_lines(lines, nl);
    free(text);
    return ok;
}

/* ---- roles ------------------------------------------------------------------------ */

static int pathish(const char *r) { return strchr(r, '/') || strchr(r, '\\'); }

static int is_kind(const char *k)
{
    return !strcmp(k, "clip") || !strcmp(k, "texture") || !strcmp(k, "sound") || !strcmp(k, "movie");
}

static void theme_manifest(const char *theme, const char *manifest, char *out, size_t n)
{
    snprintf(out, n, "%s/screens/%s", theme, manifest);
}

static int file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

static int ends_nocase(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcasecmp(s + a - b, t);
}

static void scene_walk(const char *theme, const char *rel, char (*out)[512], int max, int *n, int depth)
{
    char dir[1600];
    DIR *d;
    struct dirent *e;
    snprintf(dir, sizeof dir, "%s%s%s", theme, rel[0] ? "/" : "", rel);
    if (depth > 6 || !(d = opendir(dir)))
        return;
    while ((e = readdir(d)) != 0 && *n < max) {
        char sub[512], full[2200];
        struct stat st;
        if (e->d_name[0] == '.')
            continue;
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        snprintf(full, sizeof full, "%s/%s", theme, sub);
        if (stat(full, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            scene_walk(theme, sub, out, max, n, depth + 1);
        else if (ends_nocase(sub, ".ez2.json") || ends_nocase(sub, ".ez2pack"))
            snprintf(out[(*n)++], 512, "%s", sub);
    }
    closedir(d);
}

static int cmp_path512(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

int ez2_screen_scene_files(const char *theme, char (*out)[512], int max)
{
    int n = 0;
    if (!theme || !theme[0] || max <= 0)
        return 0;
    scene_walk(theme, "", out, max, &n, 0);
    qsort(out, (size_t)n, 512, cmp_path512);
    return n;
}

int ez2_screen_roles(const char *screens_dir, const char *theme, const char *name, ez2_screen_info *out)
{
    char mpath[1200];
    ini_t def, th;
    int i, k;

    memset(out, 0, sizeof *out);
    if (!ez2_screen_manifest(screens_dir, name, out->manifest, sizeof out->manifest))
        return 0;
    snprintf(out->name, sizeof out->name, "%s", name);
    snprintf(mpath, sizeof mpath, "%s/%s", screens_dir, out->manifest);
    read_ini(mpath, &def);
    theme_manifest(theme ? theme : "", out->manifest, out->theme_file, sizeof out->theme_file);
    memset(&th, 0, sizeof th);
    if (theme && theme[0])
        read_ini(out->theme_file, &th);
    out->theme_has = theme && theme[0] && file_exists(out->theme_file);
    for (i = 0; i < def.n; i++)
        out->phases |= !strncmp(def.s[i].name, "phase.", 6);
    out->scene_ok = strcmp(name, "test") != 0;
    out->roles = (ez2_screen_role *)calloc((size_t)(def.n + th.n) + 1u, sizeof *out->roles);
    for (i = 0; i < def.n; i++) {
        const sec_t *kv = &def.s[i], *tkv = ini_sec(&th, kv->name);
        ez2_screen_role *r = &out->roles[out->nroles];
        const char *dot = strchr(kv->name, '.'), *path, *v;
        char kind[64];
        if (dot)
            snprintf(kind, sizeof kind, "%.*s", (int)(dot - kv->name), kv->name);
        else
            snprintf(kind, sizeof kind, "%s", kv->name);
        if (!is_kind(kind))
            continue;
        out->nroles++;
        snprintf(r->section, sizeof r->section, "%s", kv->name);
        snprintf(r->kind, sizeof r->kind, "%s", kind);
        snprintf(r->role, sizeof r->role, "%s", dot ? dot + 1 : "");
        path = sec_get(tkv, "path");
        if (!path || !path[0])
            path = sec_get(kv, "path");
        snprintf(r->path, sizeof r->path, "%s", path ? path : "");
        v = sec_get(kv, "path");
        snprintf(r->default_path, sizeof r->default_path, "%s", v ? v : "");
        if (!r->path[0] && strchr(r->role, '.') && !pathish(r->role)) {
            const char *last = strrchr(r->role, '.');
            char pname[256];
            const char *pp;
            snprintf(pname, sizeof pname, "%s.%.*s", kind, (int)(last - r->role), r->role);
            pp = sec_get(ini_sec(&th, pname), "path");
            if (!pp)
                pp = sec_get(ini_sec(&def, pname), "path");
            if (pp && strstr(pp, "%s")) {
                const char *at = strstr(pp, "%s");
                snprintf(r->path, sizeof r->path, "%.*s%s%s", (int)(at - pp), pp, last + 1, at + 2);
                r->inherited = 1;
            }
        }
        if (!r->path[0] && pathish(r->role)) {
            snprintf(r->path, sizeof r->path, "%s", r->role);
            r->inherited = 1;
        }
        r->pattern = strchr(r->path, '%') != 0;
        {
            const char *x = sec_get(tkv, "x") ? sec_get(tkv, "x") : sec_get(kv, "x");
            const char *y = sec_get(tkv, "y") ? sec_get(tkv, "y") : sec_get(kv, "y");
            const char *an = sec_get(tkv, "anchor") ? sec_get(tkv, "anchor") : sec_get(kv, "anchor");
            r->has_xy = x || y;
            r->x = x && x[0] ? atof(x) : 0;
            r->y = y && y[0] ? atof(y) : 0;
            snprintf(r->anchor, sizeof r->anchor, "%s", an ? an : "");
            for (k = 0; r->anchor[k]; k++)
                r->anchor[k] = (char)tolower((unsigned char)r->anchor[k]);
        }
        v = sec_get(kv, "x");
        r->has_default_x = v != 0;
        snprintf(r->default_x, sizeof r->default_x, "%s", v ? v : "");
        v = sec_get(kv, "y");
        r->has_default_y = v != 0;
        snprintf(r->default_y, sizeof r->default_y, "%s", v ? v : "");
        if (tkv) {
            char **keys = (char **)malloc((size_t)(tkv->n ? tkv->n : 1) * sizeof *keys);
            for (k = 0; k < tkv->n; k++)
                keys[k] = tkv->kv[k].k;
            qsort(keys, (size_t)tkv->n, sizeof *keys, cmp_str);
            for (k = 0; k < tkv->n; k++)
                snprintf(r->theme_keys + strlen(r->theme_keys), sizeof r->theme_keys - strlen(r->theme_keys),
                         "%s%s", k ? "," : "", keys[k]);
            free(keys);
        }
        r->absolute = !strcmp(kind, "texture") && !pathish(r->role) && !out->phases;
        r->movable = !strcmp(kind, "clip") || !strcmp(kind, "texture");
    }
    /* the theme's scene: a role the theme adds (screens.h) */
    for (i = 0; out->scene_ok && i < th.n; i++) {
        const char *p;
        ez2_screen_role *r;
        if (strcmp(th.s[i].name, EZ2_SCENE_SECTION) || ini_sec(&def, th.s[i].name))
            continue;
        r = &out->roles[out->nroles++];
        snprintf(r->section, sizeof r->section, "%s", th.s[i].name);
        snprintf(r->kind, sizeof r->kind, "scene");
        snprintf(r->role, sizeof r->role, "%s", th.s[i].name + 6);
        p = sec_get(&th.s[i], "path");
        snprintf(r->path, sizeof r->path, "%s", p ? p : "");
        snprintf(r->theme_keys, sizeof r->theme_keys, "path");
        r->added = 1;
        /* first in the list: it is what the screen is drawn over */
        if (out->nroles > 1) {
            ez2_screen_role sc = *r;
            memmove(&out->roles[1], &out->roles[0], (size_t)(out->nroles - 1) * sizeof *out->roles);
            out->roles[0] = sc;
        }
    }
    {
        char **un = (char **)malloc((size_t)(th.n ? th.n : 1) * sizeof *un);
        int nu = 0;
        for (i = 0; i < th.n; i++)
            if (!ini_sec(&def, th.s[i].name) && strcmp(th.s[i].name, "screen") &&
                !(out->scene_ok && !strcmp(th.s[i].name, EZ2_SCENE_SECTION)))
                un[nu++] = th.s[i].name;
        qsort(un, (size_t)nu, sizeof *un, cmp_str);
        for (i = 0; i < nu; i++)
            snprintf(out->unknown + strlen(out->unknown), sizeof out->unknown - strlen(out->unknown),
                     "%s%s", i ? ", " : "", un[i]);
        free(un);
    }
    free_ini(&def);
    free_ini(&th);
    return 1;
}

void ez2_screen_info_free(ez2_screen_info *info)
{
    free(info->roles);
    memset(info, 0, sizeof *info);
}

static const ez2_screen_role *role_of(const ez2_screen_info *info, const char *section)
{
    int i;
    for (i = 0; i < info->nroles; i++)
        if (!strcmp(info->roles[i].section, section))
            return &info->roles[i];
    return 0;
}

int ez2_screen_save(const char *screens_dir, const char *theme, const char *name,
                    const ez2_screen_change *ch, int n, char *err, size_t errn)
{
    ez2_screen_info info;
    ez2_ini_update *u;
    char (*vals)[128];
    int i, ok;
    static const char *const header[] = {
        "; a theme's copy of screens/%s - art keys only (MODDING.md section 5)",
        "; written by the screen composer (ez2edit's Screen panel)", 0 };
    char h0[300];
    const char *hdr[3];

    if (err && errn) err[0] = 0;
    if (!theme || !theme[0]) {
        snprintf(err, errn, "no theme to write into");
        return 0;
    }
    if (!ez2_screen_roles(screens_dir, theme, name, &info)) {
        snprintf(err, errn, "no such screen");
        return 0;
    }
    u = (ez2_ini_update *)calloc((size_t)(n ? n : 1), sizeof *u);
    vals = (char (*)[128])calloc((size_t)(n ? n : 1), 128);
    for (i = 0; i < n; i++) {
        const ez2_screen_role *r = role_of(&info, ch[i].section);
        const char *k = ch[i].key, *v = ch[i].value;
        if (!strcmp(ch[i].section, EZ2_SCENE_SECTION) && info.scene_ok) {
            /* the theme's scene: its path alone, as the theme's own file */
            if (strcmp(k, "path")) {
                snprintf(err, errn, "%s: a scene has a path and nothing else", k);
                goto fail;
            }
            if (v && (strstr(v, "..") || v[0] == '/' || v[0] == '\\' || (v[0] && v[1] == ':'))) {
                snprintf(err, errn, "scene '%s': a path inside the theme's folder", v);
                goto fail;
            }
            u[i].section = ch[i].section;
            u[i].key = k;
            if (v && v[0]) {
                size_t j;
                snprintf(vals[i], sizeof vals[i], "%s", v);
                for (j = 0; vals[i][j]; j++)
                    if (vals[i][j] == '\\') vals[i][j] = '/';
                u[i].value = vals[i];
            } else {
                u[i].value = 0;
            }
            continue;
        }
        if (!r) {
            snprintf(err, errn, "%s is not a role of %s (a theme may only re-point or move existing roles)",
                     ch[i].section, info.manifest);
            goto fail;
        }
        u[i].section = ch[i].section;
        u[i].key = k;
        if (strcmp(k, "path") && strcmp(k, "x") && strcmp(k, "y") && strcmp(k, "anchor")) {
            snprintf(err, errn, "%s: only path, x, y and anchor are a theme's to set", k);
            goto fail;
        }
        if (!strcmp(k, "anchor")) {
            if (!r->movable) {
                snprintf(err, errn, "%s has no position", ch[i].section);
                goto fail;
            }
            if (v && v[0] && strcmp(v, "left") && strcmp(v, "center") && strcmp(v, "right") && strcmp(v, "cover")) {
                snprintf(err, errn, "anchor '%s': left, center, right or cover (WIDESCREEN.md section 4)", v);
                goto fail;
            }
            u[i].value = v && v[0] ? v : 0;
        } else if (!strcmp(k, "x") || !strcmp(k, "y")) {
            if (!r->movable) {
                snprintf(err, errn, "%s has no position", ch[i].section);
                goto fail;
            }
            if (v && v[0]) {
                char *end;
                double d = strtod(v, &end);
                while (*end && isspace((unsigned char)*end)) end++;
                if (end == v || *end) {
                    snprintf(err, errn, "%s = '%s' is not a number", k, v);
                    goto fail;
                }
                snprintf(vals[i], sizeof vals[i], "%g", rint(d));   /* Python's round: half to even */
                if (!strcmp(vals[i], "-0"))
                    snprintf(vals[i], sizeof vals[i], "0");
                u[i].value = vals[i];
            } else {
                u[i].value = 0;
            }
        } else if (v) {
            size_t j;
            snprintf(vals[i], sizeof vals[i], "%s", v);
            for (j = 0; vals[i][j]; j++)
                if (vals[i][j] == '/') vals[i][j] = '\\';
            u[i].value = vals[i];
        } else {
            u[i].value = 0;
        }
    }
    snprintf(h0, sizeof h0, header[0], info.manifest);
    hdr[0] = h0;
    hdr[1] = header[1];
    hdr[2] = 0;
    ok = ez2_ini_merge(info.theme_file, u, n, hdr);
    if (!ok)
        snprintf(err, errn, "cannot write %s", info.theme_file);
    free(u);
    free(vals);
    ez2_screen_info_free(&info);
    return ok;
fail:
    free(u);
    free(vals);
    ez2_screen_info_free(&info);
    return 0;
}

int ez2_screen_reset(const char *screens_dir, const char *theme, const char *name, const char *section)
{
    char manifest[128], path[1200];
    ez2_ini_update u;
    ini_t left;
    int empty;
    if (!theme || !theme[0] || !ez2_screen_manifest(screens_dir, name, manifest, sizeof manifest))
        return 1;
    theme_manifest(theme, manifest, path, sizeof path);
    if (!file_exists(path))
        return 1;
    memset(&u, 0, sizeof u);
    u.section = section;
    u.remove_section = 1;
    if (!ez2_ini_merge(path, &u, 1, 0))
        return 0;
    /* a copy with nothing left is removed: an empty theme is the original */
    read_ini(path, &left);
    empty = left.n == 0;
    free_ini(&left);
    if (empty)
        remove(path);
    return 1;
}

/* ---- ez2play ------------------------------------------------------------------------ */

int ez2_screen_argv(const char *play, const char *exe, const char *root, const char *theme,
                    const char *name, int launch, const char *bmp, const char *draws, int wide,
                    const char **argv, int max, char *buf, size_t bufn)
{
    const ez2_screen_recipe *r = ez2_screen_recipe_find(name);
    const char *fallback[5] = { "--start", 0, "--frames", "90", 0 };
    const char *const *extra;
    int n = 0, i, skip = r ? r->skip : 0;
    const char *want = r ? r->shot_screen : 0;
    char *exe_buf = buf, *skip_buf;
    size_t used;

#define PUT(s) do { if (n < max - 1) argv[n++] = (s); } while (0)
    fallback[1] = name;
    if (launch)
        fallback[2] = 0;
    extra = r ? r->args : fallback;
    if (!exe || !exe[0]) {
        snprintf(exe_buf, bufn, "%s/EZ2AC_Unpacked.exe", root);
        exe = exe_buf;
    } else {
        exe_buf[0] = 0;
    }
    used = strlen(exe_buf) + 1;
    skip_buf = buf + used;
    snprintf(skip_buf, bufn > used ? bufn - used : 0, "%d", skip);
    PUT(play);
    PUT("--exe");
    PUT(exe);
    PUT("--root");
    PUT(root);
    if (theme && theme[0]) {
        PUT("--theme");
        PUT(theme);
    }
    if (launch) {
        PUT("--windowed");              /* the real game: settings.ini's themes too */
    } else {
        PUT("--only-themes");           /* the picture of this theme alone, or of none */
        PUT("--fast");
        if (theme && theme[0]) {
            /* a theme's scene behind its screen (SCENE-RENDERER.md step 5):
             * the theme's picture has it, whatever settings.ini says */
            PUT("--scenes");
            PUT("on");
        }
    }
    for (i = 0; extra[i]; i++) {
        if (launch && !strcmp(extra[i], "--frames") && extra[i + 1]) {
            i++;
            continue;
        }
        PUT(extra[i]);
    }
    if (!launch) {
        if (want) {
            PUT("--screen");
            PUT(want);
        }
        PUT("--shot-skip");
        PUT(skip_buf);
        PUT("--shot");
        PUT(bmp);
        PUT("--shot-exit");
        PUT("--shot-draws");
        PUT(draws);
        if (wide) {
            PUT("--wide");
            PUT("1");
        }
    }
#undef PUT
    argv[n] = 0;
    return n;
}

/* ---- hit boxes ------------------------------------------------------------------------ */

/* common.game_rel: a draw's texture as a norm()ed game path */
static void game_rel(const char *tex, const char *const *bases, int nbases, char *out, size_t n)
{
    char p[1200], r[1200];
    size_t i, l;
    int b;
    snprintf(p, sizeof p, "%s", tex);
    for (i = 0; p[i]; i++)
        if (p[i] == '\\') p[i] = '/';
    if (p[0] == '/' || (isalpha((unsigned char)p[0]) && p[1] == ':' && p[2] == '/')) {
        int hit = 0;
        for (b = 0; b < nbases; b++) {
            char bb[1200];
            if (!bases[b] || !bases[b][0])
                continue;
            snprintf(bb, sizeof bb, "%s", bases[b]);
            for (i = 0; bb[i]; i++)
                if (bb[i] == '\\') bb[i] = '/';
            l = strlen(bb);
            while (l > 1 && bb[l - 1] == '/')
                bb[--l] = 0;
            bb[l++] = '/';
            bb[l] = 0;
            if (!strncasecmp(p, bb, l)) {
                memmove(p, p + l, strlen(p + l) + 1);
                hit = 1;
                break;
            }
        }
        if (!hit) {
            ez2_tree_norm(p, out, n);
            return;
        }
    }
    ez2_tree_norm(p, r, sizeof r);
    l = strlen(r);
    if (l >= 4 && !strcmp(r + l - 4, ".dds"))
        memcpy(r + l - 4, ".abm", 4);
    snprintf(out, n, "%s", r);
}

static void polygon(const float *xy, float *out)
{
    float cx = (xy[0] + xy[2] + xy[4] + xy[6]) / 4, cy = (xy[1] + xy[3] + xy[5] + xy[7]) / 4;
    double ang[4];
    int idx[4] = { 0, 1, 2, 3 }, i, j;
    for (i = 0; i < 4; i++)
        ang[i] = atan2((double)xy[i * 2 + 1] - cy, (double)xy[i * 2] - cx);
    for (i = 1; i < 4; i++)                    /* stable, as Python's sort */
        for (j = i; j > 0 && ang[idx[j - 1]] > ang[idx[j]]; j--) {
            int t = idx[j];
            idx[j] = idx[j - 1];
            idx[j - 1] = t;
        }
    for (i = 0; i < 4; i++) {
        out[i * 2] = xy[idx[i] * 2];
        out[i * 2 + 1] = xy[idx[i] * 2 + 1];
    }
}

/* one "key": value from a draw line (the writer's own format) */
static int field_str(const char *line, const char *key, char *out, size_t n)
{
    char pat[32];
    const char *p;
    size_t o = 0;
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    if (!(p = strstr(line, pat)))
        return 0;
    p += strlen(pat);
    while (*p && *p != '"' && o + 1 < n) {
        if (*p == '\\' && p[1])
            p++;
        out[o++] = *p++;
    }
    out[o] = 0;
    return 1;
}

int ez2_screen_boxes_from(const ez2_screen_info *info, const ez2_screen_draw *d, int nd,
                          const char *const *bases, int nbases, ez2_screen_box **out)
{
    int i, j, nb = 0, nt = 0;
    const ez2_screen_role **tests;
    char (*pats)[512];
    ez2_screen_box *box = 0;

    *out = 0;
    tests = (const ez2_screen_role **)malloc((size_t)(info->nroles ? info->nroles : 1) * sizeof *tests);
    pats = (char (*)[512])malloc((size_t)(info->nroles ? info->nroles : 1) * 512);
    /* the movable roles with a path; exact paths before patterns */
    for (j = 0; j < 2; j++)
        for (i = 0; i < info->nroles; i++) {
            const ez2_screen_role *r = &info->roles[i];
            if (r->movable && r->path[0] && r->pattern == j) {
                tests[nt] = r;
                ez2_tree_norm(r->path, pats[nt], sizeof pats[nt]);
                nt++;
            }
        }
    for (i = 0; i < nd; i++) {
        char ntex[1200], nclip[1200];
        float poly[8];
        int k;
        ez2_tree_norm(d[i].clip ? d[i].clip : "", nclip, sizeof nclip);
        game_rel(d[i].tex ? d[i].tex : "", bases, nbases, ntex, sizeof ntex);
        /* A THEME'S EDITED CLIP is drawn from its <clip>.json and tagged so;
         * it stands for the clip itself (the browser editor matched the tag
         * as it came, and lost the box of every clip a theme had edited) */
        {
            size_t l = strlen(nclip);
            if (l > 5 && !strcmp(nclip + l - 5, ".json"))
                nclip[l - 5] = 0;
        }
        for (j = 0; j < nt; j++) {
            const ez2_screen_role *r = tests[j];
            int hit;
            const char *what = !strcmp(r->kind, "clip") ? nclip : ntex;
            if (strcmp(r->kind, "clip") && nclip[0])
                continue;
            hit = strchr(pats[j], '%') ? ez2_tree_pattern_match(pats[j], what) : !strcmp(pats[j], what);
            if (!hit)
                continue;
            for (k = 0; k < nb; k++)
                if (!strcmp(box[k].section, r->section))
                    break;
            if (k == nb) {
                box = (ez2_screen_box *)realloc(box, (size_t)(nb + 1) * sizeof *box);
                memset(&box[nb], 0, sizeof box[nb]);
                snprintf(box[nb].section, sizeof box[nb].section, "%s", r->section);
                nb++;
            }
            polygon(d[i].xy, poly);
            box[k].quads = (float (*)[8])realloc(box[k].quads, (size_t)(box[k].nquads + 1) * sizeof *box[k].quads);
            memcpy(box[k].quads[box[k].nquads++], poly, sizeof poly);
            break;
        }
    }
    for (i = 0; i < nb; i++) {
        float mx = 1e30f, my = 1e30f;
        int k;
        for (j = 0; j < box[i].nquads; j++)
            for (k = 0; k < 4; k++) {
                if (box[i].quads[j][k * 2] < mx) mx = box[i].quads[j][k * 2];
                if (box[i].quads[j][k * 2 + 1] < my) my = box[i].quads[j][k * 2 + 1];
            }
        /* the quad emitter's one-pixel bias: a texture at 0,100 is drawn from -1,99 */
        box[i].anchor[0] = (int)rint((double)mx + 1);
        box[i].anchor[1] = (int)rint((double)my + 1);
    }
    free(tests);
    free(pats);
    *out = box;
    return nb;
}

int ez2_screen_boxes(const ez2_screen_info *info, const char *draws, const char *const *bases, int nbases,
                     ez2_screen_box **out)
{
    size_t len = 0;
    char *text = read_text(draws, &len);
    char **lines;
    int nl = 0, i, n = 0, nb;
    ez2_screen_draw *d;
    char (*tex)[1200], (*clip)[1200];

    *out = 0;
    if (!text)
        return 0;
    lines = split_lines(text, len, &nl);
    d = (ez2_screen_draw *)calloc((size_t)(nl ? nl : 1), sizeof *d);
    tex = (char (*)[1200])malloc((size_t)(nl ? nl : 1) * 1200);
    clip = (char (*)[1200])malloc((size_t)(nl ? nl : 1) * 1200);
    for (i = 0; i < nl; i++) {
        const char *xy = strstr(lines[i], "\"xy\":[");
        int k;
        if (!xy || !field_str(lines[i], "tex", tex[n], sizeof tex[n]))
            continue;
        if (!field_str(lines[i], "clip", clip[n], sizeof clip[n]))
            clip[n][0] = 0;
        xy += 6;
        for (k = 0; k < 8; k++) {
            char *end;
            d[n].xy[k] = strtof(xy, &end);
            xy = end;
            while (*xy == ',' || *xy == ' ')
                xy++;
        }
        d[n].tex = tex[n];
        d[n].clip = clip[n];
        n++;
    }
    nb = ez2_screen_boxes_from(info, d, n, bases, nbases, out);
    free(d);
    free(tex);
    free(clip);
    free_lines(lines, nl);
    free(text);
    return nb;
}

void ez2_screen_boxes_free(ez2_screen_box *b, int n)
{
    int i;
    for (i = 0; i < n; i++)
        free(b[i].quads);
    free(b);
}
