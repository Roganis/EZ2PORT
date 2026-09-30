/* Text plates. See plates.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * Ported from tools/editor/text.py line by line (read_manifest,
 * parse_line, format_line, plate, clean_lines, write_section, save). */
#include "plates.h"

#include "tree.h"
#include "../../../ez2/abm.h"
#include "../../../ez2/file.h"
#include "../../../ez2/textspec.h"
#include "../../../ez2/vfs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *const MANIFESTS[] = { "manifest.ini", "manifest.songs.ini", "manifest.lift.ini" };
static const char *const FACES[] = { "bold", "light", "cjk", "cjkbold" };
static const char *const ALIGNS[] = { "left", "center", "right" };

/* ---- text helpers ------------------------------------------------------------ */

static void trim_span(const char **a, const char **b)
{
    while (*a < *b && isspace((unsigned char)**a)) (*a)++;
    while (*b > *a && isspace((unsigned char)(*b)[-1])) (*b)--;
}

static char *read_text(const char *path, size_t *len)
{
    unsigned char *b = ez2_file_read(path, len);
    if (b && *len >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf) {
        memmove(b, b + 3, *len - 3);
        *len -= 3;
    }
    if (b) {
        unsigned char *t = (unsigned char *)realloc(b, *len + 1);
        if (t) {
            b = t;
            b[*len] = 0;
        }
    }
    return (char *)b;
}

/* Python's splitlines (\n, \r\n, \r) */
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
            lines[n] = (char *)malloc(i - start + 1);
            memcpy(lines[n], text + start, i - start);
            lines[n][i - start] = 0;
            n++;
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

/* a ';' outside quotes ends the line */
static size_t comment_at(const char *s)
{
    int quoted = 0;
    size_t i;
    for (i = 0; s[i]; i++) {
        if (s[i] == '"')
            quoted = !quoted;
        else if (s[i] == ';' && !quoted)
            return i;
    }
    return i;
}

static void norm_of(const char *p, char *out, size_t n) { ez2_tree_norm(p, out, n); }

/* ---- a line ---------------------------------------------------------------------- */

static void span_copy(char *out, size_t n, const char *a, const char *b)
{
    trim_span(&a, &b);
    snprintf(out, n, "%.*s", (int)(b - a), a);
}

int ez2_plate_parse_line(const char *val, ez2_plate_line *l)
{
    const char *parts[8][2];
    int np = 0;
    const char *p = val, *bar;
    char tmp[256], *c1, *c2;
    size_t i;

    memset(l, 0, sizeof *l);
    for (;;) {
        bar = strchr(p, '|');
        if (np < 8) {
            parts[np][0] = p;
            parts[np][1] = bar ? bar : p + strlen(p);
            np++;
        }
        if (!bar)
            break;
        p = bar + 1;
    }
    if (np < 5)
        return 0;
    for (i = 0; i < (size_t)np; i++)
        trim_span(&parts[i][0], &parts[i][1]);
    /* x,baseline,cap - exactly three numbers */
    span_copy(tmp, sizeof tmp, parts[1][0], parts[1][1]);
    {
        char *s = tmp, *e;
        double v[3];
        int k;
        for (k = 0; k < 3; k++) {
            char *comma = strchr(s, ',');
            if (k < 2 && !comma)
                return 0;
            if (k == 2 && comma)
                return 0;
            if (comma) *comma = 0;
            v[k] = strtod(s, &e);
            while (*e && isspace((unsigned char)*e)) e++;
            if (e == s || *e)
                return 0;
            s = comma ? comma + 1 : s;
        }
        l->x = v[0];
        l->baseline = v[1];
        l->cap = v[2];
    }
    span_copy(tmp, sizeof tmp, parts[2][0], parts[2][1]);
    c1 = strchr(tmp, '+');
    if (c1) {
        const char *a = c1 + 1, *b = c1 + strlen(c1);
        char st[32];
        *c1 = 0;
        span_copy(st, sizeof st, a, b);
        l->oblique = !strcmp(st, "oblique");
    }
    span_copy(l->face, sizeof l->face, tmp, tmp + strlen(tmp));
    span_copy(tmp, sizeof tmp, parts[3][0], parts[3][1]);
    c2 = strchr(tmp, '/');
    if (c2) {
        *c2 = 0;
        span_copy(l->halo, sizeof l->halo, c2 + 1, c2 + 1 + strlen(c2 + 1));
    }
    span_copy(l->colour, sizeof l->colour, tmp, tmp + strlen(tmp));
    for (i = 0; l->colour[i]; i++) l->colour[i] = (char)tolower((unsigned char)l->colour[i]);
    for (i = 0; l->halo[i]; i++) l->halo[i] = (char)tolower((unsigned char)l->halo[i]);
    span_copy(l->align, sizeof l->align, parts[4][0], parts[4][1]);
    for (i = 0; l->align[i]; i++) l->align[i] = (char)tolower((unsigned char)l->align[i]);
    if (np > 5 && parts[5][1] > parts[5][0]) {
        span_copy(tmp, sizeof tmp, parts[5][0], parts[5][1]);
        l->max_width = (int)strtod(tmp, 0);
    }
    /* the word: a "literal" or a key */
    if (parts[0][0] < parts[0][1] && parts[0][0][0] == '"') {
        /* text.py: s[1:s.rfind('"')] - empty when the only quote is the first */
        const char *a = parts[0][0], *q = parts[0][1] - 1;
        while (q > a && *q != '"') q--;
        snprintf(l->lit, sizeof l->lit, "%.*s", q > a ? (int)(q - a - 1) : 0, a + 1);
        l->is_lit = 1;
    } else {
        span_copy(l->key, sizeof l->key, parts[0][0], parts[0][1]);
    }
    return 1;
}

void ez2_plate_format_line(const ez2_plate_line *l, char *out, size_t n)
{
    char word[200], face[40], col[20];
    if (l->is_lit)
        snprintf(word, sizeof word, "\"%s\"", l->lit);
    else
        snprintf(word, sizeof word, "%s", l->key);
    snprintf(face, sizeof face, "%s%s", l->face, l->oblique ? "+oblique" : "");
    snprintf(col, sizeof col, "%s%s%s", l->colour, l->halo[0] ? "/" : "", l->halo);
    snprintf(out, n, "%s | %g,%g,%g | %s | %s | %s | %d", word, l->x, l->baseline, l->cap, face, col,
             l->align, l->max_width);
}

/* ---- a manifest ------------------------------------------------------------------- */

typedef struct { char norm[512]; ez2_plate p; } entry;
typedef struct { entry *e; int n; } manifest;

static entry *find(manifest *m, const char *norm)
{
    int i;
    for (i = 0; i < m->n; i++)
        if (!strcmp(m->e[i].norm, norm))
            return &m->e[i];
    return 0;
}

static void add_line(ez2_plate *p, const ez2_plate_line *l)
{
    p->lines = (ez2_plate_line *)realloc(p->lines, (size_t)(p->nlines + 1) * sizeof *p->lines);
    p->lines[p->nlines++] = *l;
}

static void read_manifest(const char *path, manifest *m)
{
    size_t len = 0;
    char *text = read_text(path, &len);
    char **lines;
    int nl, i;
    entry *cur = 0;
    if (!text)
        return;
    lines = split_lines(text, len, &nl);
    for (i = 0; i < nl; i++) {
        const char *a = lines[i], *b = lines[i] + comment_at(lines[i]);
        trim_span(&a, &b);
        if (a == b)
            continue;
        if (*a == '[' && memchr(a, ']', (size_t)(b - a))) {
            const char *na = a + 1, *nb = (const char *)memchr(a, ']', (size_t)(b - a));
            char name[512], n[512];
            span_copy(name, sizeof name, na, nb);
            if (!strcmp(name, "fonts")) {
                cur = 0;
                continue;
            }
            norm_of(name, n, sizeof n);
            if (!(cur = find(m, n))) {
                m->e = (entry *)realloc(m->e, (size_t)(m->n + 1) * sizeof *m->e);
                cur = &m->e[m->n++];
                memset(cur, 0, sizeof *cur);
                snprintf(cur->norm, sizeof cur->norm, "%s", n);
                snprintf(cur->p.section, sizeof cur->p.section, "%s", name);
            }
            continue;
        }
        {
            const char *eq = (const char *)memchr(a, '=', (size_t)(b - a));
            char k[64], v[1024];
            if (!cur || !eq)
                continue;
            span_copy(k, sizeof k, a, eq);
            span_copy(v, sizeof v, eq + 1, b);
            if (!strcmp(k, "line")) {
                ez2_plate_line l;
                if (ez2_plate_parse_line(v, &l))
                    add_line(&cur->p, &l);
            } else if (!strcmp(k, "size")) {
                snprintf(cur->p.size, sizeof cur->p.size, "%s", v);
                cur->p.has_size = 1;
            } else if (!strcmp(k, "mask")) {
                snprintf(cur->p.mask, sizeof cur->p.mask, "%s", v);
                cur->p.has_mask = 1;
            } else if (!strcmp(k, "base")) {
                snprintf(cur->p.base, sizeof cur->p.base, "%s", v);
                cur->p.has_base = 1;
            }
        }
    }
    free_lines(lines, nl);
    free(text);
}

static void free_manifest(manifest *m)
{
    int i;
    for (i = 0; i < m->n; i++)
        free(m->e[i].p.lines);
    free(m->e);
    memset(m, 0, sizeof *m);
}

/* the port's plates: the three manifests, the first to name one wins */
static void defaults(const char *text_dir, manifest *d)
{
    size_t k;
    memset(d, 0, sizeof *d);
    for (k = 0; k < sizeof MANIFESTS / sizeof *MANIFESTS; k++) {
        manifest one;
        char p[2048];
        int i;
        memset(&one, 0, sizeof one);
        snprintf(p, sizeof p, "%s/%s", text_dir, MANIFESTS[k]);
        read_manifest(p, &one);
        for (i = 0; i < one.n; i++) {
            if (find(d, one.e[i].norm)) {
                free(one.e[i].p.lines);
                continue;
            }
            d->e = (entry *)realloc(d->e, (size_t)(d->n + 1) * sizeof *d->e);
            d->e[d->n++] = one.e[i];
        }
        free(one.e);
    }
}

static void theme_file(const char *theme, char *out, size_t n)
{
    snprintf(out, n, "%s/text/manifest.ini", theme);
}

static void copy_plate(ez2_plate *dst, const ez2_plate *src)
{
    *dst = *src;
    dst->lines = (ez2_plate_line *)malloc((size_t)(src->nlines ? src->nlines : 1) * sizeof *dst->lines);
    if (src->nlines)
        memcpy(dst->lines, src->lines, (size_t)src->nlines * sizeof *dst->lines);
}

static int cmp_entry(const void *a, const void *b)
{
    return strcmp(((const entry *)a)->norm, ((const entry *)b)->norm);
}

int ez2_plates_list(const char *text_dir, ez2_plate **out)
{
    manifest d;
    int i;
    defaults(text_dir, &d);
    qsort(d.e, (size_t)d.n, sizeof *d.e, cmp_entry);
    *out = (ez2_plate *)calloc((size_t)(d.n ? d.n : 1), sizeof **out);
    for (i = 0; i < d.n; i++)
        (*out)[i] = d.e[i].p;
    free(d.e);
    return d.n;
}

void ez2_plates_free(ez2_plate *p, int n)
{
    int i;
    for (i = 0; i < n; i++)
        free(p[i].lines);
    free(p);
}

void ez2_plate_free(ez2_plate *p)
{
    free(p->lines);
    memset(p, 0, sizeof *p);
}

static int same_word(const ez2_plate_line *a, const ez2_plate_line *b)
{
    return a->is_lit ? (b->is_lit && !strcmp(a->lit, b->lit)) : (!b->is_lit && !strcmp(a->key, b->key));
}

int ez2_plate_get(const char *text_dir, const char *theme, const char *rel,
                  ez2_plate *def, ez2_plate *eff, int *theme_has)
{
    manifest d, t;
    char n[512], tf[2048];
    entry *de, *te;
    int i, j;
    char *used;

    memset(def, 0, sizeof *def);
    memset(eff, 0, sizeof *eff);
    *theme_has = 0;
    defaults(text_dir, &d);
    norm_of(rel, n, sizeof n);
    if (!(de = find(&d, n))) {
        free_manifest(&d);
        return 0;
    }
    memset(&t, 0, sizeof t);
    if (theme && theme[0]) {
        theme_file(theme, tf, sizeof tf);
        read_manifest(tf, &t);
    }
    te = find(&t, n);
    *theme_has = te != 0;
    copy_plate(def, &de->p);
    copy_plate(eff, &de->p);
    used = (char *)calloc((size_t)(te && te->p.nlines ? te->p.nlines : 1), 1);
    /* each default line restyled by the theme's first unused line of the
     * same word, as ez2_textspec_overlay does */
    for (i = 0; i < de->p.nlines; i++) {
        eff->lines[i].themed = 0;
        for (j = 0; te && j < te->p.nlines; j++)
            if (!used[j] && same_word(&te->p.lines[j], &de->p.lines[i])) {
                used[j] = 1;
                eff->lines[i] = te->p.lines[j];
                eff->lines[i].themed = 1;
                break;
            }
    }
    free(used);
    free_manifest(&d);
    free_manifest(&t);
    return 1;
}

/* ---- words ----------------------------------------------------------------------- */

const char *ez2_plate_word(const char *text_dir, const char *lang, const char *key)
{
    static char word[512];
    const char *leaves[2];
    int k, nl = 0;
    char l2[64];
    word[0] = 0;
    leaves[nl++] = "strings.ini";
    if (lang && lang[0]) {
        snprintf(l2, sizeof l2, "strings.%s.ini", lang);
        leaves[nl++] = l2;
    }
    for (k = 0; k < nl; k++) {
        char p[2048];
        size_t len = 0;
        char *text, **lines;
        int n, i;
        snprintf(p, sizeof p, "%s/%s", text_dir, leaves[k]);
        if (!(text = read_text(p, &len)))
            continue;
        lines = split_lines(text, len, &n);
        for (i = 0; i < n; i++) {
            const char *s = lines[i], *eq = strchr(s, '=');
            const char *a = s;
            char kk[128];
            while (*a && isspace((unsigned char)*a)) a++;
            if (!eq || *a == ';' || *a == '[' || *a == '@')
                continue;
            span_copy(kk, sizeof kk, s, eq);
            if (!strcmp(kk, key))
                span_copy(word, sizeof word, eq + 1, eq + 1 + strlen(eq + 1));
        }
        free_lines(lines, n);
        free(text);
    }
    return word;
}

void ez2_plate_lang(const char *theme, char *out, size_t n)
{
    char parent[2048], p[2200], *slash;
    size_t len = 0;
    char *text, **lines;
    int nl, i;
    out[0] = 0;
    /* the settings beside the themes folder the theme sits in */
    snprintf(parent, sizeof parent, "%s", theme);
    while (strlen(parent) > 1 && (parent[strlen(parent) - 1] == '/' || parent[strlen(parent) - 1] == '\\'))
        parent[strlen(parent) - 1] = 0;
    if (!(slash = strrchr(parent, '/')))
        return;
    *slash = 0;                                     /* .../themes */
    if (!(slash = strrchr(parent, '/')))
        return;
    *slash = 0;                                     /* .../ez2port */
    snprintf(p, sizeof p, "%s/settings.ini", parent);
    if (!(text = read_text(p, &len)))
        return;
    lines = split_lines(text, len, &nl);
    for (i = 0; i < nl; i++) {
        const char *eq = strchr(lines[i], '=');
        char k[64];
        if (!eq)
            continue;
        span_copy(k, sizeof k, lines[i], eq);
        if (!strcmp(k, "Language")) {
            const char *v = eq + 1, *e = strchr(v, ';');
            span_copy(out, n, v, e ? e : v + strlen(v));
            break;
        }
    }
    free_lines(lines, nl);
    free(text);
}

/* ---- checking and writing ---------------------------------------------------------- */

static int hex6(const char *c)
{
    int i;
    if (strlen(c) != 6)
        return 0;
    for (i = 0; i < 6; i++)
        if (!strchr("0123456789abcdef", tolower((unsigned char)c[i])))
            return 0;
    return 1;
}

int ez2_plate_check(const ez2_plate *def, const ez2_plate_line *lines, int n, char *err, size_t errn)
{
    int i, j, ok;
    size_t k;
    for (i = 0; i < n; i++) {
        const ez2_plate_line *l = &lines[i];
        for (j = 0; j < def->nlines && !same_word(l, &def->lines[j]); j++)
            ;
        if (j == def->nlines) {
            snprintf(err, errn, "%s is not one of this plate's words", l->is_lit ? l->lit : l->key);
            return 0;
        }
        for (ok = 0, k = 0; k < 4; k++)
            ok |= !strcmp(l->face, FACES[k]);
        if (!ok) {
            snprintf(err, errn, "face '%s': the loader knows bold, light, cjk, cjkbold", l->face);
            return 0;
        }
        for (ok = 0, k = 0; k < 3; k++)
            ok |= !strcmp(l->align, ALIGNS[k]);
        if (!ok) {
            snprintf(err, errn, "align '%s'", l->align);
            return 0;
        }
        if ((l->colour[0] && !hex6(l->colour)) || (l->halo[0] && !hex6(l->halo))) {
            snprintf(err, errn, "colour '%s' is not rrggbb", l->colour[0] && !hex6(l->colour) ? l->colour : l->halo);
            return 0;
        }
    }
    return 1;
}

int ez2_plate_write_section(const char *file, const char *section, const ez2_plate_line *ls, int n)
{
    size_t len = 0;
    char *text = read_text(file, &len), want[512], tmp[2200];
    char **lines;
    int nl = 0, i, skip = 0, no = 0, any = 0, ok;
    char **out;
    FILE *f;

    if (text) {
        lines = split_lines(text, len, &nl);
    } else {
        static const char *const header[] = {
            "; a theme's text styles (TEXT.md section 3): font, style and placement",
            "; of the port's plates, by key - never words (MODDING.md decision 8)" };
        nl = 2;
        lines = (char **)malloc(2 * sizeof *lines);
        for (i = 0; i < 2; i++) {
            lines[i] = (char *)malloc(strlen(header[i]) + 1);
            strcpy(lines[i], header[i]);
        }
    }
    norm_of(section, want, sizeof want);
    out = (char **)malloc((size_t)(nl + (n > 0 ? n : 0) + 3) * sizeof *out);
    for (i = 0; i < nl; i++) {
        const char *a = lines[i], *b = lines[i] + comment_at(lines[i]);
        trim_span(&a, &b);
        if (a < b && *a == '[' && memchr(a, ']', (size_t)(b - a))) {
            char name[512], nn[512];
            span_copy(name, sizeof name, a + 1, (const char *)memchr(a, ']', (size_t)(b - a)));
            norm_of(name, nn, sizeof nn);
            skip = !strcmp(nn, want);
            if (skip)
                continue;
        }
        if (!skip)
            out[no++] = lines[i];
    }
    while (no > 0) {
        const char *a = out[no - 1], *b = a + strlen(a);
        trim_span(&a, &b);
        if (a != b)
            break;
        no--;
    }
    {
        char (*extra)[600] = (char (*)[600])malloc((size_t)(n > 0 ? n + 2 : 2) * 600);
        int ne = 0;
        if (n > 0) {
            extra[ne++][0] = 0;
            snprintf(extra[ne++], 600, "[%s]", section);
            for (i = 0; i < n; i++) {
                char fl[500];
                ez2_plate_format_line(&ls[i], fl, sizeof fl);
                snprintf(extra[ne++], 600, "line = %s", fl);
            }
        }
        for (i = 0; i < ne; i++)
            out[no++] = extra[i];
        for (i = 0; i < no; i++) {
            const char *a = out[i], *b = a + comment_at(a);
            trim_span(&a, &b);
            any |= a < b && *a == '[';
        }
        if (!any) {
            remove(file);
            ok = 1;
        } else {
            ez2_vfs_makedirs(file);
            snprintf(tmp, sizeof tmp, "%s.tmp", file);
            f = fopen(tmp, "wb");
            ok = f != 0;
            for (i = 0; f && i < no; i++) {
                fputs(out[i], f);
                fputc('\n', f);
            }
            if (f)
                ok = fclose(f) == 0 && ok;
            if (ok) {
                remove(file);
                ok = rename(tmp, file) == 0;
            }
        }
        free(extra);
    }
    free(out);
    free_lines(lines, nl);
    free(text);
    return ok;
}

int ez2_plate_save(const char *text_dir, const char *theme, const char *rel,
                   const ez2_plate_line *lines, int n, char *err, size_t errn)
{
    ez2_plate def, eff;
    int has, i, j, nk = 0, ok;
    ez2_plate_line *keep;
    char tf[2048];

    if (!theme || !theme[0]) {
        snprintf(err, errn, "no theme to write into");
        return 0;
    }
    if (!ez2_plate_get(text_dir, theme, rel, &def, &eff, &has)) {
        snprintf(err, errn, "%s has no plate", rel);
        return 0;
    }
    theme_file(theme, tf, sizeof tf);
    if (n < 0) {
        ok = ez2_plate_write_section(tf, def.section, 0, -1);
        ez2_plate_free(&def);
        ez2_plate_free(&eff);
        return ok;
    }
    if (!ez2_plate_check(&def, lines, n, err, errn)) {
        ez2_plate_free(&def);
        ez2_plate_free(&eff);
        return 0;
    }
    /* only what differs from the port's own */
    keep = (ez2_plate_line *)malloc((size_t)(n ? n : 1) * sizeof *keep);
    for (i = 0; i < n; i++) {
        char a[500], b[500];
        for (j = 0; j < def.nlines && !same_word(&def.lines[j], &lines[i]); j++)
            ;
        ez2_plate_format_line(&lines[i], a, sizeof a);
        if (j < def.nlines)
            ez2_plate_format_line(&def.lines[j], b, sizeof b);
        if (j == def.nlines || strcmp(a, b))
            keep[nk++] = lines[i];
    }
    ok = ez2_plate_write_section(tf, def.section, keep, nk);
    if (!ok)
        snprintf(err, errn, "cannot write %s", tf);
    free(keep);
    ez2_plate_free(&def);
    ez2_plate_free(&eff);
    return ok;
}

/* ---- rendering -------------------------------------------------------------------- */

unsigned char *ez2_plate_render(const char *text_dir, const char *lang, const char *overlay,
                                const char *rel, const char *base_file, int scale,
                                int *w, int *h, char *err, size_t errn)
{
    unsigned char *px = 0;
    int lw = 0, lh = 0;

    if (scale < 1 || scale > 8)
        scale = 1;
    if (!ez2_textspec_load(text_dir, lang && lang[0] ? lang : 0)) {
        snprintf(err, errn, "no manifest in %s", text_dir);
        return 0;
    }
    if (overlay && overlay[0]) {
        struct stat st;
        if (stat(overlay, &st) == 0)
            ez2_textspec_overlay(overlay, 0);
    }
    if (!ez2_textspec_has(rel)) {
        snprintf(err, errn, "%s has no plate", rel);
        return 0;
    }
    if (ez2_textspec_over_base(rel) && base_file && base_file[0]) {
        size_t bn = 0;
        unsigned char *d = ez2_file_read(base_file, &bn);
        ez2_image b;
        if (!d || ez2_abm_decode(d, bn, &b) != EZ2_ABM_OK) {
            free(d);
            snprintf(err, errn, "cannot read the base %s", base_file);
            return 0;
        }
        free(d);
        lw = b.width;
        lh = b.height;
        ez2_textspec_clean(rel, b.rgba, b.width, b.height, lw, lh);
        {
            unsigned char *up = scale > 1 ? ez2_textspec_upscale(b.rgba, b.width, b.height, scale) : 0;
            *w = lw * scale;
            *h = lh * scale;
            px = ez2_textspec_render_over(rel, up ? up : b.rgba, *w, *h, lw, lh);
            free(up);
        }
        ez2_image_free(&b);
    } else {
        px = ez2_textspec_render(rel, scale, w, h, &lw, &lh);
    }
    if (!px)
        snprintf(err, errn, "%s did not render (no face?)", rel);
    return px;
}
