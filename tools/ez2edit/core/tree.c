/* The game's structure as one tree. See tree.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A port of tools/gametree.py (and the parts of the retired theme census it
 * used), rule for rule - including its orders, since the comparison is
 * node for node: the tree walk is os.walk's (a folder's files in readdir
 * order, then its folders depth first), an ini's first value wins, a
 * pattern's hits come in walk order and a role's list sorted. */
#include "tree.h"

#include "../../../ez2/json.h"
#include "../../../ez2/str.h"
#include "../../../ez2/file.h"

#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* ---- small things ---------------------------------------------------------- */

static char *sdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static int ends(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && strcmp(s + a - b, t) == 0;
}

static const char *base(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

static void dir_of(const char *p, char *out, size_t n)
{
    const char *b = strrchr(p, '/');
    if (b)
        snprintf(out, n, "%.*s", (int)(b - p), p);
    else
        out[0] = 0;
}

void ez2_tree_norm(const char *rel, char *out, size_t n)
{
    size_t i, j = 0, len;
    const char *r = rel;

    while (*r == '/' || *r == '\\') r++;
    for (i = 0; r[i] && j + 1 < n; i++)
        out[j++] = r[i] == '\\' ? '/' : (char)tolower((unsigned char)r[i]);
    out[j] = 0;
    while (j > 0 && out[j - 1] == '/')
        out[--j] = 0;
    len = strlen(out);
    if (len >= 4 && !strcmp(out + len - 4, ".bmp"))
        memcpy(out + len - 4, ".abm", 4);
    else if (len >= 4 && !strcmp(out + len - 4, ".wav"))
        memcpy(out + len - 4, ".ssf", 4);
}

/* a string set / map, open addressing */
typedef struct { char **k; char **v; int *order; int n, cap; } smap;

static unsigned long hash(const char *s)
{
    unsigned long h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static int smap_find(const smap *m, const char *k)
{
    unsigned long i;
    if (!m->cap) return -1;
    for (i = hash(k) & (unsigned long)(m->cap - 1); m->k[i]; i = (i + 1) & (unsigned long)(m->cap - 1))
        if (!strcmp(m->k[i], k))
            return (int)i;
    return -1;
}

static void smap_put(smap *m, const char *k, const char *v)
{
    unsigned long i;
    if (smap_find(m, k) >= 0)
        return;
    if ((m->n + 1) * 2 > m->cap) {
        smap old = *m;
        int c = old.cap ? old.cap * 2 : 1024, j;
        m->k = (char **)calloc((size_t)c, sizeof *m->k);
        m->v = (char **)calloc((size_t)c, sizeof *m->v);
        m->order = (int *)malloc((size_t)c * sizeof *m->order);
        m->cap = c;
        m->n = 0;
        for (j = 0; j < old.n; j++) {
            int s = old.order[j];
            for (i = hash(old.k[s]) & (unsigned long)(c - 1); m->k[i]; i = (i + 1) & (unsigned long)(c - 1))
                ;
            m->k[i] = old.k[s];
            m->v[i] = old.v[s];
            m->order[m->n++] = (int)i;
        }
        free(old.k); free(old.v); free(old.order);
    }
    for (i = hash(k) & (unsigned long)(m->cap - 1); m->k[i]; i = (i + 1) & (unsigned long)(m->cap - 1))
        ;
    m->k[i] = sdup(k);
    m->v[i] = v ? sdup(v) : 0;
    m->order[m->n++] = (int)i;
}

static int smap_has(const smap *m, const char *k) { return smap_find(m, k) >= 0; }

static void smap_free(smap *m)
{
    int i;
    for (i = 0; i < m->cap; i++) { free(m->k ? m->k[i] : 0); free(m->v ? m->v[i] : 0); }
    free(m->k); free(m->v); free(m->order);
    memset(m, 0, sizeof *m);
}

/* the i-th key in insertion order */
static const char *smap_at(const smap *m, int i) { return m->k[m->order[i]]; }

/* ---- the builder ------------------------------------------------------------ */

/* what the built tree keeps on its root: the game's files and the theme's */
struct ez2_tree_priv {
    char  root[2048], theme[2048];
    smap  files;              /* norm rel -> real rel under the root */
    smap  theme_files;        /* norm rel -> the theme's files for it */
};

typedef struct {
    const char *root, *screens;
    smap files;               /* norm rel -> real rel (<root>/system only) */
    smap reached;
    smap theme_files;
} B;

static void walk(B *b, const char *real_dir)
{
    char full[4096];
    DIR *d;
    struct dirent *e;
    char **dirs = 0;
    int nd = 0, i;

    snprintf(full, sizeof full, "%s/%s", b->root, real_dir);
    if (!(d = opendir(full)))
        return;
    while ((e = readdir(d)) != 0) {
        char rel[4096], p[4400], n[4096];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(rel, sizeof rel, "%s/%s", real_dir, e->d_name);
        snprintf(p, sizeof p, "%s/%s", b->root, rel);
        if (stat(p, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            dirs = (char **)realloc(dirs, (size_t)(nd + 1) * sizeof *dirs);
            dirs[nd++] = sdup(rel);
        } else {
            int k;
            ez2_tree_norm(rel, n, sizeof n);
            if ((k = smap_find(&b->files, n)) >= 0) {      /* the last spelling wins, at the first's place */
                free(b->files.v[k]);
                b->files.v[k] = sdup(rel);
            } else {
                smap_put(&b->files, n, rel);
            }
        }
    }
    closedir(d);
    for (i = 0; i < nd; i++) {
        walk(b, dirs[i]);
        free(dirs[i]);
    }
    free(dirs);
}

/* theme_file_set: every game path the theme stands in for, norm()ed -> its
 * files there ("\n"-separated: x.abm and x.dds are both x.abm's) */
static void theme_walk(smap *set, const char *theme, const char *rel)
{
    char full[4096];
    DIR *d;
    struct dirent *e;

    snprintf(full, sizeof full, "%s%s%s", theme, rel[0] ? "/" : "", rel);
    if (!(d = opendir(full)))
        return;
    while ((e = readdir(d)) != 0) {
        char r[4096], real[4096], p[4400], n[4096];
        struct stat st;
        size_t l;
        int k;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);
        snprintf(p, sizeof p, "%s/%s", theme, r);
        if (stat(p, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            theme_walk(set, theme, r);
            continue;
        }
        snprintf(real, sizeof real, "%s", r);
        for (l = 0; r[l]; l++)
            r[l] = r[l] == '\\' ? '/' : (char)tolower((unsigned char)r[l]);
        if (ends(r, ".json")) r[strlen(r) - 5] = 0;
        l = strlen(r);
        if (l >= 4 && !strcmp(r + l - 4, ".dds")) memcpy(r + l - 4, ".abm", 4);
        if (l >= 4 && !strcmp(r + l - 4, ".mp4")) memcpy(r + l - 4, ".spv", 4);
        ez2_tree_norm(r, n, sizeof n);
        if ((k = smap_find(set, n)) >= 0) {
            size_t a = strlen(set->v[k]), b = strlen(real);
            char *v = (char *)realloc(set->v[k], a + b + 2);
            if (v) {
                v[a] = '\n';
                memcpy(v + a + 1, real, b + 1);
                set->v[k] = v;
            }
        } else {
            smap_put(set, n, real);
        }
    }
    closedir(d);
}

static const char *resolve(B *b, const char *base_dir, const char *ref, char *out, size_t n)
{
    char r[2048], cand[4096];
    ez2_tree_norm(ref, r, sizeof r);
    if (base_dir && base_dir[0]) {
        char joined[4096];
        snprintf(joined, sizeof joined, "%s/%s", base_dir, r);
        ez2_tree_norm(joined, cand, sizeof cand);
        if (smap_has(&b->files, cand)) { snprintf(out, n, "%s", cand); return out; }
    }
    if (smap_has(&b->files, r)) { snprintf(out, n, "%s", r); return out; }
    return 0;
}

/* ---- nodes ---- */

static ez2_tree_node *add(ez2_tree_node *parent, const ez2_tree_node *n)
{
    if (parent->nkids == parent->cap) {
        parent->cap = parent->cap ? parent->cap * 2 : 8;
        parent->kids = (ez2_tree_node *)realloc(parent->kids, (size_t)parent->cap * sizeof *parent->kids);
    }
    parent->kids[parent->nkids] = *n;
    parent->has_children = 1;
    return &parent->kids[parent->nkids++];
}

static ez2_tree_node make(B *b, const char *name, const char *kind, const char *path, const char *from)
{
    ez2_tree_node n;
    memset(&n, 0, sizeof n);
    n.name = sdup(name);
    n.kind = kind;
    n.from = from;
    if (path) {
        char np[4096];
        n.path = sdup(path);
        ez2_tree_norm(path, np, sizeof np);
        n.theme = smap_has(&b->theme_files, np);
    }
    return n;
}

static void node_free(ez2_tree_node *n)
{
    int i;
    for (i = 0; i < n->nkids; i++)
        node_free(&n->kids[i]);
    free(n->kids);
    free(n->name); free(n->path); free(n->role); free(n->pattern); free(n->clip); free(n->screen);
    for (i = 0; i < n->nrun; i++)
        free(n->run[i]);
    free(n->run);
}

static const char *kind_of(const char *rel)
{
    const char *dot = strrchr(base(rel), '.');
    static const char *const map[][2] = {
        { ".str", "clip" }, { ".scr", "clip" }, { ".abm", "texture" }, { ".bmp", "texture" },
        { ".dds", "texture" }, { ".ssf", "sound" }, { ".wav", "sound" }, { ".spv", "movie" },
        { ".mp4", "movie" },
    };
    size_t i;
    if (!dot) return "file";
    for (i = 0; i < sizeof map / sizeof *map; i++)
        if (!strcmp(dot, map[i][0]))
            return map[i][1];
    return "file";
}

/* RUN_RE ^(.*?)(\d{2,5})(\.[a-z0-9]+)$ on a basename: prefix, digits */
int ez2_tree_run_match(const char *name, char *prefix, size_t pn, char *digits, size_t dn, char *ext, size_t en)
{
    const char *dot = strrchr(name, '.'), *p;
    int nd = 0;
    if (!dot || !dot[1] || dot == name)
        return 0;
    for (p = dot + 1; *p; p++)
        if (!isalnum((unsigned char)*p))
            return 0;
    for (p = dot; p > name && isdigit((unsigned char)p[-1]); p--)
        nd++;
    if (nd < 2)
        return 0;
    if (nd > 5) { p += nd - 5; nd = 5; }
    snprintf(prefix, pn, "%.*s", (int)(p - name), name);
    snprintf(digits, dn, "%.*s", nd, p);
    snprintf(ext, en, "%s", dot);
    return 1;
}

/* collapse_runs: a numbered run of 4 or more files as one node, at the
 * place of its first; `nodes` is consumed */
static void collapse_into(ez2_tree_node *parent, ez2_tree_node *nodes, int n)
{
    char (*keys)[1100] = (char (*)[1100])calloc((size_t)(n ? n : 1), 1100);
    int *used = (int *)calloc((size_t)(n ? n : 1), sizeof *used), i, j;

    for (i = 0; i < n; i++) {
        char pre[512], dig[16], ext[64], dir[1024];
        const char *p = nodes[i].path;
        if (p && ez2_tree_run_match(base(p), pre, sizeof pre, dig, sizeof dig, ext, sizeof ext)) {
            size_t k;
            dir_of(p, dir, sizeof dir);
            for (k = 0; pre[k]; k++) pre[k] = (char)tolower((unsigned char)pre[k]);
            for (k = 0; ext[k]; k++) ext[k] = (char)tolower((unsigned char)ext[k]);
            snprintf(keys[i], 1100, "%s|%s|%s", dir, pre, ext);
        }
    }
    for (i = 0; i < n; i++) {
        int count = 0;
        if (used[i])
            continue;
        if (keys[i][0])
            for (j = i; j < n; j++)
                if (!strcmp(keys[i], keys[j]))
                    count++;
        if (count >= 4) {
            ez2_tree_node first = nodes[i];
            char pre[512], dig[16], ext[64], name[1400];
            int last = i, m = 0;
            for (j = i; j < n; j++)
                if (!strcmp(keys[i], keys[j]))
                    last = j;
            ez2_tree_run_match(base(nodes[i].path), pre, sizeof pre, dig, sizeof dig, ext, sizeof ext);
            /* the key's prefix is lower-cased (gametree.py prints key[1]) */
            {
                size_t k;
                for (k = 0; pre[k]; k++) pre[k] = (char)tolower((unsigned char)pre[k]);
            }
            snprintf(name, sizeof name, "%s%s .. %s  (%d frames)", pre, dig, base(nodes[last].path), count);
            free(first.name);
            first.name = sdup(name);
            first.run = (char **)malloc((size_t)count * sizeof *first.run);
            first.theme = 0;
            for (j = i; j < n; j++)
                if (!strcmp(keys[i], keys[j])) {
                    first.run[m++] = sdup(nodes[j].path);
                    first.theme |= nodes[j].theme;
                    if (j != i) { used[j] = 1; node_free(&nodes[j]); }
                }
            first.nrun = m;
            add(parent, &first);
        } else {
            add(parent, &nodes[i]);
        }
        used[i] = 1;
    }
    if (!parent->has_children)
        parent->has_children = 1;
    free(keys);
    free(used);
    free(nodes);
}

/* the clip's layer textures, as `ez2asset stats` lists them: (layer, name) */
static ez2_tree_node file_node(B *b, const char *rel, const char *src, int with_textures)
{
    const char *kind = kind_of(rel);
    ez2_tree_node n;

    smap_put(&b->reached, rel, 0);
    if (!strcmp(kind, "clip") && with_textures && ends(rel, ".str")) {
        ez2_tree_node *kids = 0;
        int nk = 0, L, t;
        smap seen;
        int f = smap_find(&b->files, rel);
        memset(&seen, 0, sizeof seen);
        n = make(b, base(rel), kind, rel, src);
        if (f >= 0) {
            char full[4096], dir[2048];
            size_t len = 0;
            unsigned char *bytes;
            ez2_str s;
            snprintf(full, sizeof full, "%s/%s", b->root, b->files.v[f]);
            dir_of(rel, dir, sizeof dir);
            bytes = ez2_file_read(full, &len);
            memset(&s, 0, sizeof s);
            if (bytes && ez2_str_parse(bytes, len, &s) == EZ2_STR_OK) {
                for (L = 0; L < s.layer_count; L++)
                    for (t = 0; t < s.layers[L].texture_count; t++) {
                        const char *name = s.layers[L].textures[t];
                        char hit[2048], label[2400];
                        const char *tp;
                        if (!name[0])
                            continue;
                        tp = resolve(b, dir, name, hit, sizeof hit) ? hit : name;
                        if (smap_has(&seen, tp))
                            continue;
                        smap_put(&seen, tp, 0);
                        if (smap_has(&b->files, tp))
                            smap_put(&b->reached, tp, 0);
                        snprintf(label, sizeof label, "L%d  %s", L, base(tp));
                        kids = (ez2_tree_node *)realloc(kids, (size_t)(nk + 1) * sizeof *kids);
                        kids[nk] = make(b, label, "texture", smap_has(&b->files, tp) ? tp : 0, "clip");
                        kids[nk].clip = sdup(rel);
                        nk++;
                    }
                ez2_str_free(&s);
            }
            free(bytes);
        }
        smap_free(&seen);
        collapse_into(&n, kids, nk);
        return n;
    }
    return make(b, base(rel), kind, rel, src);
}

/* ---- screens ---- */

/* the port's INI dialect: [section], key = value, ';' comments, keys lower
 * case, the first value wins; sections in file order */
typedef struct { char *sec; smap kv; } section;

static int read_ini(const char *path, section **out)
{
    FILE *f = fopen(path, "r");
    char line[4096];
    int n = 0, cur = -1;
    *out = 0;
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line, *e, *eq;
        if ((e = strchr(s, ';'))) *e = 0;
        while (isspace((unsigned char)*s)) s++;
        e = s + strlen(s);
        while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
        if (!*s)
            continue;
        if (*s == '[' && e[-1] == ']') {
            char name[1024];
            char *a = s + 1, *z = e - 1;
            int i;
            while (isspace((unsigned char)*a)) a++;
            while (z > a && isspace((unsigned char)z[-1])) z--;
            snprintf(name, sizeof name, "%.*s", (int)(z - a), a);
            for (i = 0; i < n; i++)
                if (!strcmp((*out)[i].sec, name))
                    break;
            if (i == n) {
                *out = (section *)realloc(*out, (size_t)(n + 1) * sizeof **out);
                (*out)[n].sec = sdup(name);
                memset(&(*out)[n].kv, 0, sizeof (*out)[n].kv);
                n++;
            }
            cur = i;
        } else if ((eq = strchr(s, '=')) && cur >= 0) {
            char k[512], *kz = eq, *v = eq + 1;
            size_t i;
            while (kz > s && isspace((unsigned char)kz[-1])) kz--;
            snprintf(k, sizeof k, "%.*s", (int)(kz - s), s);
            for (i = 0; k[i]; i++) k[i] = (char)tolower((unsigned char)k[i]);
            while (isspace((unsigned char)*v)) v++;
            smap_put(&(*out)[cur].kv, k, v);
        }
    }
    fclose(f);
    return n;
}

static const char *ini_get(section *secs, int n, const char *sec, const char *key)
{
    int i, j;
    for (i = 0; i < n; i++)
        if (!strcmp(secs[i].sec, sec)) {
            j = smap_find(&secs[i].kv, key);
            return j >= 0 ? secs[i].kv.v[j] : 0;
        }
    return 0;
}

/* pattern_re: %s [^/]+, %d %u \d+, %c ., %x [0-9a-f]+ over a norm()ed path */
static int pmatch(const char *p, const char *s)
{
    if (!*p)
        return !*s;
    if (*p == '%') {
        const char *q = p + 1;
        char c;
        if (*q == '-' || *q == '0') q++;
        while (isdigit((unsigned char)*q)) q++;
        if (*q == 'l' || *q == 'h') q++;
        c = *q;
        if (c == 's' || c == 'd' || c == 'u' || c == 'c' || c == 'x') {
            const char *t;
            if (c == 'c')
                return *s && pmatch(q + 1, s + 1);
            for (t = s; *t; t++) {
                int ok = c == 's' ? *t != '/' : (c == 'x' ? isxdigit((unsigned char)*t) && !isupper((unsigned char)*t)
                                                          : isdigit((unsigned char)*t));
                if (!ok)
                    break;
                if (pmatch(q + 1, t + 1))
                    return 1;
            }
            return 0;
        }
    }
    return *s == *p && pmatch(p + 1, s + 1);
}

int ez2_tree_pattern_match(const char *pattern, const char *path)
{
    return pmatch(pattern, path);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void screen_roles(B *b, ez2_tree_node *scr, const char *name)
{
    char path[4096];
    section *secs;
    int n, i;

    snprintf(path, sizeof path, "%s/%s.ini", b->screens, name);
    n = read_ini(path, &secs);
    for (i = 0; i < n; i++) {
        char kind[64], role[1024], pat[2048], label[1024], np[2048];
        const char *dotp = strchr(secs[i].sec, '.'), *v;
        char **hits = 0;
        int nh = 0, j;
        if (dotp) {
            snprintf(kind, sizeof kind, "%.*s", (int)(dotp - secs[i].sec), secs[i].sec);
            snprintf(role, sizeof role, "%s", dotp + 1);
        } else {
            snprintf(kind, sizeof kind, "%s", secs[i].sec);
            role[0] = 0;
        }
        if (strcmp(kind, "clip") && strcmp(kind, "texture") && strcmp(kind, "sound") && strcmp(kind, "movie"))
            continue;
        pat[0] = 0;
        if ((v = ini_get(secs, n, secs[i].sec, "path")) && v[0])
            snprintf(pat, sizeof pat, "%s", v);
        if (!pat[0] && strchr(role, '.')) {
            char parent[1024], key[1100];
            const char *leaf = strrchr(role, '.') + 1, *pp;
            snprintf(parent, sizeof parent, "%.*s", (int)(strrchr(role, '.') - role), role);
            snprintf(key, sizeof key, "%s.%s", kind, parent);
            pp = ini_get(secs, n, key, "path");
            if (pp && strstr(pp, "%s")) {
                /* every %s replaced by the leaf */
                const char *q = pp;
                size_t o = 0;
                while (*q && o + 1 < sizeof pat) {
                    if (q[0] == '%' && q[1] == 's') {
                        o += (size_t)snprintf(pat + o, sizeof pat - o, "%s", leaf);
                        q += 2;
                    } else {
                        pat[o++] = *q++;
                    }
                }
                pat[o < sizeof pat ? o : sizeof pat - 1] = 0;
            }
        }
        if (!pat[0] && (strchr(role, '/') || strchr(role, '\\') || strchr(role, '.')))
            snprintf(pat, sizeof pat, "%s", role);
        if (!pat[0])
            continue;
        ez2_tree_norm(pat, np, sizeof np);
        if (strchr(np, '%')) {
            for (j = 0; j < b->files.n; j++)
                if (pmatch(np, smap_at(&b->files, j))) {
                    hits = (char **)realloc(hits, (size_t)(nh + 1) * sizeof *hits);
                    hits[nh++] = sdup(smap_at(&b->files, j));
                }
        } else if (smap_has(&b->files, np)) {
            hits = (char **)malloc(sizeof *hits);
            hits[nh++] = sdup(np);
        }
        if (strchr(role, '/') || strchr(role, '\\')) {
            char r2[1024];
            size_t k;
            snprintf(r2, sizeof r2, "%s", role);
            for (k = 0; r2[k]; k++) if (r2[k] == '\\') r2[k] = '/';
            snprintf(label, sizeof label, "%s", base(r2));
        } else {
            snprintf(label, sizeof label, "%s", role);
        }
        if (nh == 1) {
            char nm[2400];
            ez2_tree_node f = file_node(b, hits[0], "manifest", 1);
            snprintf(nm, sizeof nm, "%s  (%s)", label, base(hits[0]));
            free(f.name);
            f.name = sdup(nm);
            f.role = sdup(role);
            add(scr, &f);
        } else if (nh > 1) {
            char nm[3400], pslash[2048];
            ez2_tree_node g;
            ez2_tree_node *kids;
            int nk = nh < 400 ? nh : 400;
            size_t k;
            qsort(hits, (size_t)nh, sizeof *hits, cmp_str);
            kids = (ez2_tree_node *)malloc((size_t)nk * sizeof *kids);
            for (j = 0; j < nk; j++)
                kids[j] = file_node(b, hits[j], "manifest", 0);
            snprintf(pslash, sizeof pslash, "%s", pat);
            for (k = 0; pslash[k]; k++) if (pslash[k] == '\\') pslash[k] = '/';
            snprintf(nm, sizeof nm, "%s  (%d files: %s)", label, nh, base(pslash));
            g = make(b, nm, "role", 0, "manifest");
            g.role = sdup(role);
            g.pattern = sdup(pat);
            collapse_into(&g, kids, nk);
            add(scr, &g);
        } else {
            char nm[3400], pslash[2048];
            ez2_tree_node g;
            size_t k;
            snprintf(pslash, sizeof pslash, "%s", pat);
            for (k = 0; pslash[k]; k++) if (pslash[k] == '\\') pslash[k] = '/';
            snprintf(nm, sizeof nm, "%s  (%s - not in the tree)", label, pslash);
            g = make(b, nm, "role", 0, "manifest");
            g.role = sdup(role);
            g.missing = 1;
            g.has_children = 1;
            add(scr, &g);
        }
        for (j = 0; j < nh; j++) free(hits[j]);
        free(hits);
    }
    for (i = 0; i < n; i++) { free(secs[i].sec); smap_free(&secs[i].kv); }
    free(secs);
}

/* ---- play: a node per mode ---- */

static int pvi_key(const char *k)
{
    static const char *const tails[] = { "tex", "texture", "bitmap", "font" };
    size_t i, kl = strlen(k);
    for (i = 0; i < 4; i++) {
        size_t tl = strlen(tails[i]);
        if (kl >= tl && !strcasecmp(k + kl - tl, tails[i]))
            return 1;
    }
    return 0;
}

static void play_modes(B *b, ez2_tree_node *scr)
{
    smap modes;            /* mode -> "" ; the pvis per mode kept in order below */
    int i, m;
    memset(&modes, 0, sizeof modes);
    for (i = 0; i < b->files.n; i++) {
        const char *n = smap_at(&b->files, i), *a, *c;
        int slashes = 0;
        for (c = n; *c; c++) slashes += *c == '/';
        if (!ends(n, ".pvi") || slashes < 2)
            continue;
        a = strchr(n, '/') + 1;
        c = strchr(a, '/');
        {
            char mode[512];
            snprintf(mode, sizeof mode, "%.*s", (int)(c - a), a);
            smap_put(&modes, mode, 0);
        }
    }
    {
        char **names = (char **)malloc((size_t)(modes.n ? modes.n : 1) * sizeof *names);
        for (m = 0; m < modes.n; m++)
            names[m] = (char *)smap_at(&modes, m);
        qsort(names, (size_t)modes.n, sizeof *names, cmp_str);
        for (m = 0; m < modes.n; m++) {
            const char *mode = names[m];
            smap skin;
            char **clips = 0, **tex, pre[600], nm[600];
            int nc = 0, npvi = 0, j, nt;
            ez2_tree_node node, g1, g2;
            ez2_tree_node *kids;
            memset(&skin, 0, sizeof skin);
            snprintf(pre, sizeof pre, "system/%s/", mode);
            for (i = 0; i < b->files.n; i++) {
                const char *n = smap_at(&b->files, i), *a, *c;
                int slashes = 0;
                for (c = n; *c; c++) slashes += *c == '/';
                if (!ends(n, ".pvi") || slashes < 2)
                    continue;
                a = strchr(n, '/') + 1;
                c = strchr(a, '/');
                if ((size_t)(c - a) != strlen(mode) || strncmp(a, mode, strlen(mode)))
                    continue;
                npvi++;
                {
                    char full[4096], dir[2048], line[4096];
                    FILE *f;
                    int k = smap_find(&b->files, n);
                    snprintf(full, sizeof full, "%s/%s", b->root, b->files.v[k]);
                    dir_of(n, dir, sizeof dir);
                    f = fopen(full, "rb");
                    while (f && fgets(line, sizeof line, f)) {
                        char *q = strchr(line, '\''), *eq, *key, *val, *e2;
                        if (q) *q = 0;
                        for (q = line; *q; q++) if (*q == '\r' || *q == '\n') *q = 0;
                        if (!(eq = strchr(line, '=')))
                            continue;
                        *eq = 0;
                        key = line;
                        while (*key && (isspace((unsigned char)*key) || *key == '{' || *key == '}')) key++;
                        e2 = key + strlen(key);
                        while (e2 > key && (isspace((unsigned char)e2[-1]) || e2[-1] == '{' || e2[-1] == '}')) *--e2 = 0;
                        val = eq + 1;
                        while (*val && (isspace((unsigned char)*val) || *val == '"')) val++;
                        e2 = val + strlen(val);
                        while (e2 > val && (isspace((unsigned char)e2[-1]) || e2[-1] == '"')) *--e2 = 0;
                        if (!*val || !pvi_key(key))
                            continue;
                        {
                            size_t vl = strlen(val);
                            char hit[2048];
                            if (vl >= 4 && !strcasecmp(val + vl - 4, ".bmp")) {
                                if (resolve(b, dir, val, hit, sizeof hit))
                                    smap_put(&skin, hit, 0);
                            } else {
                                int s;
                                for (s = 0;; s++) {
                                    char ref[2200];
                                    snprintf(ref, sizeof ref, "%s%d.bmp", val, s);
                                    if (!resolve(b, dir, ref, hit, sizeof hit))
                                        break;
                                    smap_put(&skin, hit, 0);
                                }
                            }
                        }
                    }
                    if (f) fclose(f);
                }
            }
            for (i = 0; i < b->files.n; i++) {
                const char *n = smap_at(&b->files, i);
                if (!strncmp(n, pre, strlen(pre)) && ends(n, ".str")) {
                    clips = (char **)realloc(clips, (size_t)(nc + 1) * sizeof *clips);
                    clips[nc++] = (char *)n;
                }
            }
            qsort(clips, (size_t)nc, sizeof *clips, cmp_str);
            tex = (char **)malloc((size_t)(skin.n ? skin.n : 1) * sizeof *tex);
            for (j = 0; j < skin.n; j++)
                tex[j] = (char *)smap_at(&skin, j);
            qsort(tex, (size_t)skin.n, sizeof *tex, cmp_str);
            for (j = 0; j < skin.n; j++) smap_put(&b->reached, tex[j], 0);
            for (j = 0; j < nc; j++) smap_put(&b->reached, clips[j], 0);
            node = make(b, mode, "mode", 0, "folder");
            snprintf(nm, sizeof nm, "skin  (%d textures from %d .pvi)", skin.n, npvi);
            g1 = make(b, nm, "group", 0, "skin");
            nt = skin.n < 600 ? skin.n : 600;
            kids = (ez2_tree_node *)malloc((size_t)(nt ? nt : 1) * sizeof *kids);
            for (j = 0; j < nt; j++)
                kids[j] = make(b, base(tex[j]), "texture", tex[j], "skin");
            collapse_into(&g1, kids, nt);
            add(&node, &g1);
            snprintf(nm, sizeof nm, "clips  (%d)", nc);
            g2 = make(b, nm, "group", 0, "folder");
            g2.has_children = 1;
            for (j = 0; j < nc && j < 400; j++) {
                ez2_tree_node c = file_node(b, clips[j], "folder", 0);
                add(&g2, &c);
            }
            add(&node, &g2);
            add(scr, &node);
            free(tex);
            free(clips);
            smap_free(&skin);
        }
        free(names);
    }
    smap_free(&modes);
}

/* ---- the whole ---- */

static const char *const ORDER[] = { "warning", "warningshort", "title", "modeselect", "modeintro", "select",
                                     "play", "result", "totalresult", "ranking", "gameover", "ending",
                                     "interlude", "tutorial", "testmenu" };
static const char *label_of(const char *s)
{
    static const char *const L[][2] = {
        { "warning", "warning" }, { "warningshort", "warning (short)" }, { "title", "title (attract)" },
        { "modeselect", "mode select" }, { "modeintro", "mode intro" }, { "select", "song select" },
        { "play", "play" }, { "result", "result" }, { "totalresult", "total result" },
        { "ranking", "ranking / name entry" }, { "gameover", "game over" }, { "ending", "ending" },
        { "interlude", "interlude" }, { "tutorial", "tutorial" }, { "testmenu", "test menu" },
    };
    size_t i;
    for (i = 0; i < sizeof L / sizeof *L; i++)
        if (!strcmp(L[i][0], s))
            return L[i][1];
    return s;
}

static int file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

/* screen -> the unique norm()ed paths a recorded run opened on it */
static void read_trace(const char *path, smap *screens_of, smap **per, int *nper)
{
    FILE *f = fopen(path, "rb");
    char line[16384];
    while (f && fgets(line, sizeof line, f)) {
        const char *err = 0, *ev, *p, *scr;
        ez2_json *j = ez2_json_parse(line, strlen(line), &err);
        if (!j)
            continue;
        ev = ez2_json_str(j, "ev", "");
        p = ez2_json_str(j, "path", "");
        scr = ez2_json_str(j, "screen", "?");
        if ((!strcmp(ev, "clip_open") || !strcmp(ev, "sound_play") || !strcmp(ev, "video_open")) && p[0]) {
            char np[4096];
            int k = smap_find(screens_of, scr);
            if (k < 0) {
                smap_put(screens_of, scr, 0);
                *per = (smap *)realloc(*per, (size_t)(*nper + 1) * sizeof **per);
                memset(&(*per)[*nper], 0, sizeof (*per)[*nper]);
                (*nper)++;
            }
            {
                int idx, t;
                for (idx = 0, t = 0; t < screens_of->n; t++)
                    if (!strcmp(smap_at(screens_of, t), scr)) { idx = t; break; }
                ez2_tree_norm(p, np, sizeof np);
                smap_put(&(*per)[idx], np, 0);
            }
        }
        ez2_json_free(j);
    }
    if (f) fclose(f);
}

static int cmp_left(const void *a, const void *b)
{
    const int *x = (const int *)a, *y = (const int *)b;
    if (x[1] != y[1]) return y[1] - x[1];      /* by count, descending */
    return x[2] - y[2];                        /* then first seen (Python's sort is stable) */
}

ez2_tree_node *ez2_tree_build(const char *root, const char *theme, const char *screens, const char *trace)
{
    B b;
    ez2_tree_node *t = (ez2_tree_node *)calloc(1, sizeof *t);
    char **names = 0;
    int nn = 0, i;
    smap trace_screens, *per = 0;
    int nper = 0;

    memset(&b, 0, sizeof b);
    memset(&trace_screens, 0, sizeof trace_screens);
    b.root = root;
    b.screens = screens;
    walk(&b, "system");
    if (theme && theme[0])
        theme_walk(&b.theme_files, theme, "");
    if (trace && trace[0])
        read_trace(trace, &trace_screens, &per, &nper);
    t->name = sdup("root");
    t->kind = "group";
    t->from = "folder";

    for (i = 0; i < (int)(sizeof ORDER / sizeof *ORDER); i++) {
        char p[4096];
        snprintf(p, sizeof p, "%s/%s.ini", screens, ORDER[i]);
        if (!strcmp(ORDER[i], "play") || file_exists(p)) {
            names = (char **)realloc(names, (size_t)(nn + 1) * sizeof *names);
            names[nn++] = sdup(ORDER[i]);
        }
    }
    {
        DIR *d = opendir(screens);
        struct dirent *e;
        char **more = 0;
        int nm = 0, j;
        while (d && (e = readdir(d)) != 0) {
            char s[512];
            int k, have = 0;
            if (!ends(e->d_name, ".ini"))
                continue;
            snprintf(s, sizeof s, "%.*s", (int)(strlen(e->d_name) - 4), e->d_name);
            for (k = 0; k < nn; k++) if (!strcmp(names[k], s)) have = 1;
            if (have || !strcmp(s, "flow"))
                continue;
            more = (char **)realloc(more, (size_t)(nm + 1) * sizeof *more);
            more[nm++] = sdup(s);
        }
        if (d) closedir(d);
        qsort(more, (size_t)nm, sizeof *more, cmp_str);
        for (j = 0; j < nm; j++) {
            names = (char **)realloc(names, (size_t)(nn + 1) * sizeof *names);
            names[nn++] = more[j];
        }
        free(more);
    }
    for (i = 0; i < nn; i++) {
        ez2_tree_node scr = make(&b, label_of(names[i]), "screen", 0,
                                 !strcmp(names[i], "play") ? "skin" : "manifest");
        int k;
        scr.has_children = 1;
        scr.screen = sdup(names[i]);
        if (!strcmp(names[i], "play"))
            play_modes(&b, &scr);
        else
            screen_roles(&b, &scr, names[i]);
        k = smap_find(&trace_screens, names[i]);
        if (k >= 0) {
            int idx, tt, c, j2, ne = 0;
            smap have;
            ez2_tree_node grp, *extra = 0;
            char nm[128];
            memset(&have, 0, sizeof have);
            for (idx = 0, tt = 0; tt < trace_screens.n; tt++)
                if (!strcmp(smap_at(&trace_screens, tt), names[i])) { idx = tt; break; }
            for (c = 0; c < scr.nkids; c++) {
                if (scr.kids[c].path) smap_put(&have, scr.kids[c].path, 0);
                for (j2 = 0; j2 < scr.kids[c].nkids; j2++)
                    if (scr.kids[c].kids[j2].path) smap_put(&have, scr.kids[c].kids[j2].path, 0);
            }
            for (j2 = 0; j2 < per[idx].n; j2++) {
                const char *p = smap_at(&per[idx], j2);
                if (smap_has(&b.files, p) && !smap_has(&have, p)) {
                    extra = (ez2_tree_node *)realloc(extra, (size_t)(ne + 1) * sizeof *extra);
                    extra[ne++] = file_node(&b, p, "trace", 1);
                }
            }
            if (ne) {
                snprintf(nm, sizeof nm, "recorded run  (%d more)", ne);
                grp = make(&b, nm, "group", 0, "trace");
                for (j2 = 0; j2 < ne; j2++) add(&grp, &extra[j2]);
                add(&scr, &grp);
            }
            free(extra);
            smap_free(&have);
        }
        add(t, &scr);
        free(names[i]);
    }
    free(names);

    /* songs: bg/<song>/ with its scene */
    {
        char bg[4096], nm[128];
        DIR *d;
        struct dirent *e;
        char **dirs = 0;
        int nd = 0, j;
        ez2_tree_node songs;
        snprintf(bg, sizeof bg, "%s/bg", root);
        d = opendir(bg);
        while (d && (e = readdir(d)) != 0) {
            char p[4400];
            struct stat st;
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            snprintf(p, sizeof p, "%s/%s", bg, e->d_name);
            if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
                dirs = (char **)realloc(dirs, (size_t)(nd + 1) * sizeof *dirs);
                dirs[nd++] = sdup(e->d_name);
            }
        }
        if (d) closedir(d);
        qsort(dirs, (size_t)nd, sizeof *dirs, cmp_str);
        snprintf(nm, sizeof nm, "songs  (%d backgrounds)", nd);
        songs = make(&b, nm, "group", 0, "folder");
        songs.has_children = 1;
        for (j = 0; j < nd; j++) {
            char p[4400], scr[1024] = "", sp[5600];
            DIR *dd;
            ez2_tree_node s;
            snprintf(p, sizeof p, "%s/%s", bg, dirs[j]);
            if ((dd = opendir(p))) {
                while ((e = readdir(dd)) != 0)
                    if (strlen(e->d_name) > 4 && !strcasecmp(e->d_name + strlen(e->d_name) - 4, ".scr")) {
                        snprintf(scr, sizeof scr, "%s", e->d_name);
                        break;
                    }
                closedir(dd);
            }
            snprintf(sp, sizeof sp, "bg/%s/%s", dirs[j], scr);
            s = make(&b, dirs[j], scr[0] ? "clip" : "group", scr[0] ? sp : 0, "folder");
            add(&songs, &s);
            free(dirs[j]);
        }
        free(dirs);
        add(t, &songs);
    }

    /* unreferenced: the system clips nothing above reached, by folder */
    {
        smap groups;
        int (*rank)[3], ng, j, total = 0;
        char ***members = 0;
        int *counts = 0;
        ez2_tree_node un;
        char nm[128];
        memset(&groups, 0, sizeof groups);
        for (i = 0; i < b.files.n; i++) {
            const char *n = smap_at(&b.files, i), *c;
            char g[512];
            int slashes = 0, gi;
            if (!ends(n, ".str") || smap_has(&b.reached, n))
                continue;
            for (c = n; *c; c++) slashes += *c == '/';
            if (slashes > 1) {
                const char *a = strchr(n, '/') + 1;
                snprintf(g, sizeof g, "%.*s", (int)(strchr(a, '/') - a), a);
            } else {
                snprintf(g, sizeof g, "(root)");
            }
            if (!smap_has(&groups, g)) {
                smap_put(&groups, g, 0);
                members = (char ***)realloc(members, (size_t)groups.n * sizeof *members);
                counts = (int *)realloc(counts, (size_t)groups.n * sizeof *counts);
                members[groups.n - 1] = 0;
                counts[groups.n - 1] = 0;
            }
            for (gi = 0; gi < groups.n; gi++)
                if (!strcmp(smap_at(&groups, gi), g))
                    break;
            members[gi] = (char **)realloc(members[gi], (size_t)(counts[gi] + 1) * sizeof **members);
            members[gi][counts[gi]++] = (char *)n;
            total++;
        }
        ng = groups.n;
        rank = (int (*)[3])malloc((size_t)(ng ? ng : 1) * sizeof *rank);
        for (j = 0; j < ng; j++) { rank[j][0] = j; rank[j][1] = counts[j]; rank[j][2] = j; }
        qsort(rank, (size_t)ng, sizeof *rank, cmp_left);
        snprintf(nm, sizeof nm, "unreferenced clips  (%d)", total);
        un = make(&b, nm, "group", 0, "folder");
        un.has_children = 1;
        for (j = 0; j < ng; j++) {
            int gi = rank[j][0], k;
            char gnm[700];
            ez2_tree_node g;
            qsort(members[gi], (size_t)counts[gi], sizeof *members[gi], cmp_str);
            snprintf(gnm, sizeof gnm, "%s  (%d)", smap_at(&groups, gi), counts[gi]);
            g = make(&b, gnm, "group", 0, "folder");
            g.has_children = 1;
            for (k = 0; k < counts[gi] && k < 400; k++) {
                ez2_tree_node c = file_node(&b, members[gi][k], "folder", 0);
                add(&g, &c);
            }
            add(&un, &g);
        }
        add(t, &un);
        for (j = 0; j < ng; j++) free(members[j]);
        free(members);
        free(counts);
        free(rank);
        smap_free(&groups);
    }

    for (i = 0; i < nper; i++) smap_free(&per[i]);
    free(per);
    smap_free(&trace_screens);
    smap_free(&b.reached);
    t->priv = (struct ez2_tree_priv *)calloc(1, sizeof *t->priv);
    snprintf(t->priv->root, sizeof t->priv->root, "%s", root);
    snprintf(t->priv->theme, sizeof t->priv->theme, "%s", theme ? theme : "");
    t->priv->files = b.files;
    t->priv->theme_files = b.theme_files;
    return t;
}

void ez2_tree_free(ez2_tree_node *t)
{
    if (!t)
        return;
    if (t->priv) {
        smap_free(&t->priv->files);
        smap_free(&t->priv->theme_files);
        free(t->priv);
    }
    node_free(t);
    free(t);
}

static void rebadge(ez2_tree_node *n, const smap *files)
{
    int i;
    if (n->path) {
        char np[4096];
        ez2_tree_norm(n->path, np, sizeof np);
        n->theme = smap_has(files, np);
    }
    if (n->nrun) {
        n->theme = 0;
        for (i = 0; i < n->nrun; i++) {
            char np[4096];
            ez2_tree_norm(n->run[i], np, sizeof np);
            n->theme |= smap_has(files, np);
        }
    }
    for (i = 0; i < n->nkids; i++)
        rebadge(&n->kids[i], files);
}

void ez2_tree_rebadge(ez2_tree_node *t, const char *theme)
{
    smap files;
    memset(&files, 0, sizeof files);
    if (theme && theme[0])
        theme_walk(&files, theme, "");
    rebadge(t, &files);
    if (t->priv) {
        smap_free(&t->priv->theme_files);
        t->priv->theme_files = files;
        snprintf(t->priv->theme, sizeof t->priv->theme, "%s", theme ? theme : "");
    } else {
        smap_free(&files);
    }
}

const char *ez2_tree_game_file(const ez2_tree_node *t, const char *path, char *out, size_t n)
{
    char np[4096];
    int k;
    if (!t || !t->priv || !path)
        return 0;
    ez2_tree_norm(path, np, sizeof np);
    if ((k = smap_find(&t->priv->files, np)) >= 0) {
        snprintf(out, n, "%s/%s", t->priv->root, t->priv->files.v[k]);
        return out;
    }
    /* a song background is not under system/: its own spelling, as built */
    if (!strncmp(np, "bg/", 3)) {
        struct stat st;
        snprintf(out, n, "%s/%s", t->priv->root, path);
        if (stat(out, &st) == 0)
            return out;
    }
    return 0;
}

int ez2_tree_file_count(const ez2_tree_node *t)
{
    return t && t->priv ? t->priv->files.n : 0;
}

const char *ez2_tree_file_norm(const ez2_tree_node *t, int i)
{
    return smap_at(&t->priv->files, i);
}

const char *ez2_tree_file_real(const ez2_tree_node *t, int i)
{
    return t->priv->files.v[t->priv->files.order[i]];
}

int ez2_tree_theme_copies(const ez2_tree_node *t, const char *path, char (*out)[1024], int max)
{
    char np[4096];
    const char *v;
    int k, m = 0;
    if (!t || !t->priv || !path || !t->priv->theme[0])
        return 0;
    ez2_tree_norm(path, np, sizeof np);
    if ((k = smap_find(&t->priv->theme_files, np)) < 0)
        return 0;
    for (v = t->priv->theme_files.v[k]; *v && m < max;) {
        const char *e = strchr(v, '\n');
        int len = e ? (int)(e - v) : (int)strlen(v);
        snprintf(out[m++], sizeof *out, "%s/%.*s", t->priv->theme, len, v);
        v += len + (e ? 1 : 0);
    }
    return m;
}

int ez2_tree_reset(ez2_tree_node *t, const char *path, char *msg, size_t n)
{
    char copies[8][1024];
    int nc = ez2_tree_theme_copies(t, path, copies, 8), i, b, gone = 0;
    for (i = 0; i < nc; i++)
        for (b = 0; b < 4; b++) {
            char p[1100];
            if (b)
                snprintf(p, sizeof p, "%s.bak%d", copies[i], b);
            else
                snprintf(p, sizeof p, "%s", copies[i]);
            if (remove(p) == 0)
                gone++;
            else if (!b && msg)
                snprintf(msg, n, "cannot delete %s", p);
        }
    return gone;
}

/* ---- JSON, gametree.py's shape ---- */

static void jstr(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { fputc('\\', f); fputc(c, f); }
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}

static void write_node(const ez2_tree_node *n, FILE *f)
{
    int i;
    fputs("{\"name\":", f); jstr(f, n->name);
    fputs(",\"kind\":", f); jstr(f, n->kind);
    fputs(",\"from\":", f); jstr(f, n->from);
    if (n->path) {
        fputs(",\"path\":", f); jstr(f, n->path);
        fprintf(f, ",\"theme\":%s", n->theme ? "true" : "false");
    }
    if (n->missing) fputs(",\"missing\":true", f);
    if (n->role) { fputs(",\"role\":", f); jstr(f, n->role); }
    if (n->pattern) { fputs(",\"pattern\":", f); jstr(f, n->pattern); }
    if (n->clip) { fputs(",\"clip\":", f); jstr(f, n->clip); }
    if (n->screen) { fputs(",\"screen\":", f); jstr(f, n->screen); }
    if (n->nrun) {
        fputs(",\"run\":[", f);
        for (i = 0; i < n->nrun; i++) { if (i) fputc(',', f); jstr(f, n->run[i]); }
        fputs("]", f);
    }
    if (n->has_children) {
        fprintf(f, ",\"count\":%d,\"children\":[", n->nkids);
        for (i = 0; i < n->nkids; i++) { if (i) fputc(',', f); write_node(&n->kids[i], f); }
        fputs("]", f);
    }
    fputc('}', f);
}

void ez2_tree_write_json(const ez2_tree_node *t, FILE *f)
{
    int i;
    fputs("{\"children\":[", f);
    for (i = 0; i < t->nkids; i++) { if (i) fputc(',', f); write_node(&t->kids[i], f); }
    fputs("]}\n", f);
}
