/* Native text for the game's plain-text bitmaps - see textspec.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "textspec.h"
#include "ttf.h"
#include "file.h"
#include "vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_RUNS  8
#define KEY_N     64
#define PATH_N    256

enum { FACE_BOLD, FACE_LIGHT, FACE_CJK, FACE_CJKBOLD, FACE_N };

typedef struct {
    char     key[KEY_N];
    int      x, baseline;
    float    cap;
    int      face;
    unsigned rgb;
    int      align;                     /* ttf.h: 0 right, 1 centre, 2 left */
    int      max_width;
} Run;

typedef struct {
    char path[PATH_N];                  /* normalised: slashes, lowercase, .abm */
    int  w, h;
    int  nrun;
    Run  run[MAX_RUNS];
    int  mask_of;                       /* a mask twin: the plate's index; else -1 */
} Entry;

typedef struct {
    char  key[KEY_N];
    char *text;
} Str;

static Entry *g_entries;
static int    g_n, g_cap;
static Str   *g_strings;
static int    g_ns, g_scap;
static char   g_face[FACE_N][1024];
static int    g_face_state[FACE_N];    /* 0 untried, 1 found, -1 none */
static char   g_dir[1024];

/* ---- small helpers -------------------------------------------------------- */

static void normalise(const char *in, char *out, size_t n)
{
    size_t i = 0, len;

    if (in[0] == '.' && (in[1] == '/' || in[1] == '\\'))
        in += 2;
    while (*in && i + 1 < n) {
        char c = *in++;
        if (c == '\\') c = '/';
        out[i++] = (char)tolower((unsigned char)c);
    }
    out[i] = 0;
    len = strlen(out);
    if (len > 4 && strcmp(out + len - 4, ".bmp") == 0)
        memcpy(out + len - 4, ".abm", 4);
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
    return s;
}

/* A `;` starts a comment unless it is inside the value of a strings line,
 * where a translator may want one; the manifest never needs a literal `;`. */
static void strip_comment(char *s)
{
    char *p = strchr(s, ';');
    if (p) *p = 0;
}

static Entry *find_entry(const char *rel)
{
    char key[PATH_N];
    int i;

    normalise(rel, key, sizeof key);
    for (i = 0; i < g_n; i++)
        if (strcmp(g_entries[i].path, key) == 0)
            return &g_entries[i];
    return 0;
}

static Entry *add_entry(const char *path)
{
    Entry *e;

    if (g_n == g_cap) {
        int nc = g_cap ? g_cap * 2 : 64;
        Entry *ne = (Entry *)realloc(g_entries, (size_t)nc * sizeof *ne);
        if (!ne) return 0;
        g_entries = ne; g_cap = nc;
    }
    e = &g_entries[g_n++];
    memset(e, 0, sizeof *e);
    normalise(path, e->path, sizeof e->path);
    e->mask_of = -1;
    return e;
}

static void set_string(const char *key, const char *text)
{
    int i;
    char *copy = (char *)malloc(strlen(text) + 1);

    if (!copy) return;
    strcpy(copy, text);
    for (i = 0; i < g_ns; i++)
        if (strcmp(g_strings[i].key, key) == 0) {
            free(g_strings[i].text);
            g_strings[i].text = copy;
            return;
        }
    if (g_ns == g_scap) {
        int nc = g_scap ? g_scap * 2 : 128;
        Str *ns = (Str *)realloc(g_strings, (size_t)nc * sizeof *ns);
        if (!ns) { free(copy); return; }
        g_strings = ns; g_scap = nc;
    }
    snprintf(g_strings[g_ns].key, KEY_N, "%s", key);
    g_strings[g_ns].text = copy;
    g_ns++;
}

const char *ez2_textspec_string(const char *key)
{
    int i;
    if (!key) return 0;
    for (i = 0; i < g_ns; i++)
        if (strcmp(g_strings[i].key, key) == 0)
            return g_strings[i].text;
    return 0;
}

/* ---- parsing -------------------------------------------------------------- */

static int face_by_name(const char *s)
{
    if (strcmp(s, "bold") == 0)    return FACE_BOLD;
    if (strcmp(s, "light") == 0)   return FACE_LIGHT;
    if (strcmp(s, "cjk") == 0)     return FACE_CJK;
    if (strcmp(s, "cjkbold") == 0) return FACE_CJKBOLD;
    return -1;
}

/* `key | x,baseline,cap | face | rrggbb | align | max width` */
static int parse_line(Entry *e, char *val)
{
    char *part[6];
    int np = 0, face;
    Run *r;
    char *p = val;

    while (np < 6 && p) {
        char *bar = strchr(p, '|');
        if (bar) *bar++ = 0;
        part[np++] = trim(p);
        p = bar;
    }
    if (np < 5 || e->nrun == MAX_RUNS)
        return 0;
    r = &e->run[e->nrun];
    memset(r, 0, sizeof *r);
    snprintf(r->key, KEY_N, "%s", part[0]);
    if (sscanf(part[1], "%d,%d,%f", &r->x, &r->baseline, &r->cap) != 3)
        return 0;
    face = face_by_name(part[2]);
    if (face < 0)
        return 0;
    r->face = face;
    r->rgb = (unsigned)strtoul(part[3], 0, 16);
    if (strcmp(part[4], "right") == 0)       r->align = 0;
    else if (strcmp(part[4], "center") == 0 ||
             strcmp(part[4], "centre") == 0) r->align = 1;
    else if (strcmp(part[4], "left") == 0)   r->align = 2;
    else return 0;
    r->max_width = np > 5 ? atoi(part[5]) : 0;
    e->nrun++;
    return 1;
}

static void resolve_font_path(const char *val, char *out, size_t n)
{
    if (val[0] == '/' || (isalpha((unsigned char)val[0]) && val[1] == ':'))
        snprintf(out, n, "%s", val);
    else
        snprintf(out, n, "%s/%s", g_dir, val);
}

static int read_manifest(const char *path)
{
    size_t n;
    unsigned char *bytes = ez2_file_read(path, &n);
    char *text, *line, *next;
    Entry *cur = 0;
    int in_fonts = 0, i;
    /* mask twins are named by their plate; bound them after the walk */
    struct { char plate[PATH_N]; char mask[PATH_N]; } *masks = 0;
    int nm = 0, mcap = 0;

    if (!bytes)
        return 0;
    text = (char *)malloc(n + 1);
    if (!text) { free(bytes); return 0; }
    memcpy(text, bytes, n);
    text[n] = 0;
    free(bytes);
    if (n >= 3 && (unsigned char)text[0] == 0xef)
        memmove(text, text + 3, n - 2);                 /* a UTF-8 BOM */

    for (line = text; line; line = next) {
        char *s, *eq;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        strip_comment(line);
        s = trim(line);
        if (!*s)
            continue;
        if (*s == '[') {
            char *close = strchr(s, ']');
            if (!close) continue;
            *close = 0;
            s = trim(s + 1);
            if (strcmp(s, "fonts") == 0) { in_fonts = 1; cur = 0; continue; }
            in_fonts = 0;
            cur = add_entry(s);
            continue;
        }
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        {
            char *key = trim(s), *val = trim(eq + 1);
            if (in_fonts) {
                int f = face_by_name(key);
                if (f >= 0) {
                    resolve_font_path(val, g_face[f], sizeof g_face[f]);
                    g_face_state[f] = 1;
                }
                continue;
            }
            if (!cur) continue;
            if (strcmp(key, "size") == 0) {
                sscanf(val, "%d,%d", &cur->w, &cur->h);
            } else if (strcmp(key, "line") == 0) {
                parse_line(cur, val);
            } else if (strcmp(key, "mask") == 0) {
                if (nm == mcap) {
                    int nc = mcap ? mcap * 2 : 16;
                    void *p = realloc(masks, (size_t)nc * sizeof *masks);
                    if (!p) continue;
                    masks = p; mcap = nc;
                }
                snprintf(masks[nm].plate, PATH_N, "%s", cur->path);
                normalise(val, masks[nm].mask, PATH_N);
                nm++;
            }
        }
    }
    free(text);

    for (i = 0; i < nm; i++) {
        Entry *plate = find_entry(masks[i].plate), *m;
        int pi;
        if (!plate) continue;
        pi = (int)(plate - g_entries);
        m = find_entry(masks[i].mask);
        if (!m) {
            m = add_entry(masks[i].mask);
            if (!m) continue;
            plate = &g_entries[pi];                     /* realloc may have moved it */
        }
        m->w = plate->w; m->h = plate->h;
        m->mask_of = pi;
    }
    free(masks);

    /* an entry without size or lines cannot render; drop it quietly */
    for (i = 0; i < g_n; ) {
        Entry *e = &g_entries[i];
        int usable = e->w > 0 && e->h > 0 && (e->nrun > 0 || e->mask_of >= 0);
        if (usable) { i++; continue; }
        memmove(e, e + 1, (size_t)(g_n - i - 1) * sizeof *e);
        g_n--;
        /* mask indices above i shift down */
        {
            int k;
            for (k = 0; k < g_n; k++)
                if (g_entries[k].mask_of > i) g_entries[k].mask_of--;
                else if (g_entries[k].mask_of == i) g_entries[k].mask_of = -1;
        }
    }
    return g_n;
}

static int read_strings(const char *path)
{
    size_t n;
    unsigned char *bytes = ez2_file_read(path, &n);
    char *text, *line, *next;
    int count = 0;

    if (!bytes)
        return 0;
    text = (char *)malloc(n + 1);
    if (!text) { free(bytes); return 0; }
    memcpy(text, bytes, n);
    text[n] = 0;
    free(bytes);
    if (n >= 3 && (unsigned char)text[0] == 0xef)
        memmove(text, text + 3, n - 2);
    for (line = text; line; line = next) {
        char *s, *eq;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        s = trim(line);
        if (!*s || *s == ';' || *s == '#' || *s == '[')
            continue;
        eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        set_string(trim(s), trim(eq + 1));
        count++;
    }
    free(text);
    return count;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int ez2_textspec_languages(const char *dir, char *out, size_t stride, int max)
{
    char *paths;
    int n, i, count = 0;

    if (!dir || !out || max <= 0 || stride < 2)
        return 0;
    paths = (char *)malloc((size_t)max * 4 * 1024);
    if (!paths)
        return 0;
    n = ez2_vfs_children_ext(dir, ".ini", paths, 1024, max * 4);
    for (i = 0; i < n && count < max; i++) {
        const char *name = strrchr(paths + (size_t)i * 1024, '/');
        const char *bs = strrchr(paths + (size_t)i * 1024, '\\');
        size_t len;
        char *code;

        if (bs && (!name || bs > name)) name = bs;
        name = name ? name + 1 : paths + (size_t)i * 1024;
        if (strncmp(name, "strings.", 8) != 0)
            continue;
        name += 8;
        len = strlen(name);
        if (len <= 4 || strcmp(name + len - 4, ".ini") != 0)
            continue;
        len -= 4;                                   /* "strings.ini" itself has none */
        if (len == 0 || len >= stride)
            continue;
        code = out + (size_t)count * stride;
        memcpy(code, name, len);
        code[len] = 0;
        count++;
    }
    free(paths);
    qsort(out, (size_t)count, stride, cmp_str);
    return count;
}

void ez2_textspec_unload(void)
{
    int i;
    free(g_entries); g_entries = 0; g_n = g_cap = 0;
    for (i = 0; i < g_ns; i++) free(g_strings[i].text);
    free(g_strings); g_strings = 0; g_ns = g_scap = 0;
    memset(g_face_state, 0, sizeof g_face_state);
    g_dir[0] = 0;
}

int ez2_textspec_load(const char *dir, const char *lang)
{
    char path[1400];

    ez2_textspec_unload();
    if (!dir || !dir[0])
        return 0;
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    snprintf(path, sizeof path, "%s/manifest.ini", dir);
    if (!read_manifest(path))
        return 0;
    snprintf(path, sizeof path, "%s/strings.ini", dir);
    read_strings(path);
    if (lang && lang[0]) {
        snprintf(path, sizeof path, "%s/strings.%s.ini", dir, lang);
        read_strings(path);
    }
    return g_n;
}

int ez2_textspec_count(void)
{
    return g_n;
}

int ez2_textspec_has(const char *rel)
{
    return rel && g_n && find_entry(rel) != 0;
}

/* ---- rendering ------------------------------------------------------------ */

static const char *face_path(int face)
{
    if (face < 0 || face >= FACE_N)
        return 0;
    if (g_face_state[face] == 0) {
        int ok;
        switch (face) {
        case FACE_BOLD:    ok = ez2_ttf_find(g_face[face], sizeof g_face[face]); break;
        case FACE_LIGHT:   ok = ez2_ttf_find_light(g_face[face], sizeof g_face[face]); break;
        case FACE_CJK:     ok = ez2_ttf_find_cjk(g_face[face], sizeof g_face[face], 0); break;
        default:           ok = ez2_ttf_find_cjk(g_face[face], sizeof g_face[face], 1); break;
        }
        g_face_state[face] = ok ? 1 : -1;
    }
    return g_face_state[face] > 0 ? g_face[face] : 0;
}

unsigned char *ez2_textspec_render(const char *rel, int scale,
                                   int *w, int *h, int *lw, int *lh)
{
    Entry *e, *plate;
    unsigned char *gray, *rgba;
    int W, H, i, mask;
    size_t px;

    if (!rel || !g_n)
        return 0;
    e = find_entry(rel);
    if (!e)
        return 0;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    mask = e->mask_of >= 0;
    plate = mask ? &g_entries[e->mask_of] : e;
    W = e->w * scale; H = e->h * scale;
    px = (size_t)W * (size_t)H;
    gray = (unsigned char *)calloc(px * 3, 1);
    rgba = (unsigned char *)malloc(px * 4);
    if (!gray || !rgba) { free(gray); free(rgba); return 0; }

    /* every run into its own coverage, then composed by colour: a mask
     * ignores colour, a plate multiplies it in */
    {
        size_t k;
        for (k = 0; k < px; k++) {
            rgba[k * 4 + 0] = rgba[k * 4 + 1] = rgba[k * 4 + 2] = mask ? 255 : 0;
            rgba[k * 4 + 3] = mask ? 255 : 0;
        }
    }
    for (i = 0; i < plate->nrun; i++) {
        const Run *r = &plate->run[i];
        const char *text = ez2_textspec_string(r->key);
        const char *font = face_path(r->face);
        size_t k;

        if (!text || !font)
            continue;
        memset(gray, 0, px * 3);
        if (!ez2_ttf_render_box(font, text, gray, W, H, r->x * scale, r->baseline * scale,
                                r->cap * (float)scale, r->align, r->max_width * scale))
            continue;
        for (k = 0; k < px; k++) {
            unsigned v = gray[k * 3];
            unsigned char *o = rgba + k * 4;
            if (!v) continue;
            if (mask) {
                unsigned keep = 255 - v;
                if (keep < o[0]) o[0] = o[1] = o[2] = (unsigned char)keep;
            } else {
                unsigned cr = ((r->rgb >> 16) & 0xff) * v / 255;
                unsigned cg = ((r->rgb >> 8) & 0xff) * v / 255;
                unsigned cb = (r->rgb & 0xff) * v / 255;
                if (cr > o[0]) o[0] = (unsigned char)cr;
                if (cg > o[1]) o[1] = (unsigned char)cg;
                if (cb > o[2]) o[2] = (unsigned char)cb;
                o[3] = 255;
            }
        }
    }
    free(gray);
    if (w) *w = W;
    if (h) *h = H;
    if (lw) *lw = e->w;
    if (lh) *lh = e->h;
    return rgba;
}
