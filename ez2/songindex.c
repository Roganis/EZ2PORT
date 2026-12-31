/* See songindex.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "songindex.h"
#include "file.h"
#include "savefile.h"
#include "vfs.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char *copy_n(const char *s, size_t n)
{
    char *c = (char *)malloc(n + 1);

    if (c) {
        memcpy(c, s, n);
        c[n] = 0;
    }
    return c;
}

static void file_free(ez2_songfile *f)
{
    if (f) {
        free(f->folder);
        free(f->text);
        free(f);
    }
}

static int is_pack(const ez2_songfile *f)
{
    const char *slash = strchr(f->folder, '/');

    return slash && !slash[1];
}

const char *ez2_songfile_name(const ez2_songfile *f)
{
    const char *slash = strchr(f->folder, '/');

    return slash && slash[1] ? slash + 1 : f->folder;
}

int ez2_songfile_pack(const ez2_songfile *f, char *out, size_t n)
{
    const char *slash = strchr(f->folder, '/');

    if (!slash || !slash[1] || (size_t)(slash - f->folder) >= n)
        return 0;
    memcpy(out, f->folder, (size_t)(slash - f->folder));
    out[slash - f->folder] = 0;
    return 1;
}

typedef struct Scan {
    const char          *root;
    const char          *pack;          /* "Pack/" while in one, else "" */
    const ez2_songtable *old;
    int                  verify, fresh, cap, failed;
    ez2_songparse        parse;
    ez2_songtable       *t;
} Scan;

static int add(ez2_songtable *t, int *cap, ez2_songfile *f)
{
    if (t->n == *cap) {
        int nc = *cap ? *cap * 2 : 256;
        ez2_songfile **g = (ez2_songfile **)realloc(t->file, (size_t)nc * sizeof *g);

        if (!g)
            return 0;
        t->file = g;
        *cap = nc;
    }
    if (ez2_keymap_put(&t->by_folder, f->folder, t->n) < 0)
        return 0;
    t->file[t->n++] = f;
    return 1;
}

static const ez2_songfile *at_path(const ez2_songtable *t, const char *folder)
{
    int i = t ? ez2_keymap_get(&t->by_folder, folder) : -1;

    return i < 0 ? 0 : t->file[i];
}

/* All are in: their names. "My Song" to convert and the "mysong" made of it
 * may be one name to a look-up, which wants the one with a song.ini. */
static int index_names(ez2_songtable *t)
{
    int i, bare;

    if (!ez2_keymap_init(&t->by_name, t->n))
        return 0;
    for (bare = 0; bare < 2; bare++)
        for (i = 0; i < t->n; i++)
            if ((t->file[i]->ini_size < 0) == bare && !is_pack(t->file[i]) &&
                ez2_keymap_put(&t->by_name, ez2_songfile_name(t->file[i]), i) < 0)
                return 0;
    return 1;
}

static int ini_stat(const char *dir, char *ini, size_t n, struct stat *st)
{
    return ez2_vfs_child(dir, "song.ini", ini, n) && stat(ini, st) == 0;
}

static ez2_songfile *read_folder(Scan *s, const char *folder, long long dir_time,
                                 const char *dir)
{
    ez2_songfile *f = (ez2_songfile *)calloc(1, sizeof *f);
    char path[2048];
    struct stat st;

    /* room for the '/' of a pack */
    if (!f || !(f->folder = copy_n(folder, strlen(folder) + 1))) {
        file_free(f);
        return 0;
    }
    f->dir_time = dir_time;
    f->ini_size = -1;
    if (ini_stat(dir, path, sizeof path, &st)) {
        size_t n = 0;
        unsigned char *text = ez2_file_read(path, &n);

        f->ini_time = (long long)st.st_mtime;
        f->ini_size = (long long)st.st_size;
        if (text) {
            f->text = copy_n((const char *)text, n);
            f->text_n = f->text ? n : 0;
            free(text);
        } else {
            f->ini_time = -1;           /* unreadable just now: asked again */
        }
        if (f->text && s->parse)
            f->parsed = s->parse(f->text, f->text_n);
    } else {
        f->bmson = ez2_vfs_child_ext(dir, ".bmson", path, sizeof path);
        if (!f->bmson && !s->pack[0])
            strcat(f->folder, "/");
    }
    return f;
}

static int one_folder(const char *name, long long dir_time, void *user)
{
    Scan *s = (Scan *)user;
    char folder[1024], dir[2048], ini[2048];
    ez2_songfile *f;
    size_t len;
    int same;

    if ((size_t)snprintf(folder, sizeof folder, "%s%s", s->pack, name) >= sizeof folder - 1 ||
        (size_t)snprintf(dir, sizeof dir, "%s/%s", s->root, folder) >= sizeof dir)
        return 1;
    len = strlen(folder);
    f = (ez2_songfile *)at_path(s->old, folder);
    if (!f && !s->pack[0]) {
        strcpy(folder + len, "/");          /* a pack, last time */
        f = (ez2_songfile *)at_path(s->old, folder);
    }
    same = f && f->dir_time == dir_time && strcmp(f->folder, folder) == 0;
    folder[len] = 0;
    if (same && s->verify && f->ini_size >= 0) {
        struct stat st;

        same = ini_stat(dir, ini, sizeof ini, &st) &&
               f->ini_time == (long long)st.st_mtime &&
               f->ini_size == (long long)st.st_size;
    }
    if (!same) {
        f = read_folder(s, folder, dir_time, dir);
        s->fresh++;
    }
    if (!f || !add(s->t, &s->cap, f)) {
        s->failed = 1;
        return 0;
    }
    return 1;
}

static int by_name(const void *a, const void *b)
{
    return strcmp((*(ez2_songfile *const *)a)->folder, (*(ez2_songfile *const *)b)->folder);
}

/* The songs in every pack. */
static void scan_packs(Scan *s)
{
    ez2_songfile **pack;
    int i, n = 0;

    pack = (ez2_songfile **)malloc((size_t)(s->t->n ? s->t->n : 1) * sizeof *pack);
    if (!pack) {
        s->failed = 1;
        return;
    }
    for (i = 0; i < s->t->n; i++)
        if (is_pack(s->t->file[i]))
            pack[n++] = s->t->file[i];
    qsort(pack, (size_t)n, sizeof *pack, by_name);
    for (i = 0; i < n && !s->failed; i++) {
        char dir[2048];

        s->pack = pack[i]->folder;
        if ((size_t)snprintf(dir, sizeof dir, "%s/%s", s->root, s->pack) < sizeof dir) {
            dir[strlen(dir) - 1] = 0;       /* Windows wants no '/' at the end */
            ez2_vfs_each_dir(dir, one_folder, s);
        }
    }
    free(pack);
}

ez2_songtable *ez2_songtable_scan(const char *root, const ez2_songtable *old,
                                  int verify, ez2_songparse parse, int *fresh)
{
    Scan s;

    memset(&s, 0, sizeof s);
    s.root = root;
    s.pack = "";
    s.old = old;
    s.verify = verify;
    s.parse = parse;
    s.t = (ez2_songtable *)calloc(1, sizeof *s.t);
    if (!s.t || !ez2_keymap_init(&s.t->by_folder, old ? old->n : 0)) {
        free(s.t);
        return 0;
    }
    ez2_vfs_each_dir(root, one_folder, &s);
    if (!s.failed)
        scan_packs(&s);
    if (s.failed || !index_names(s.t)) {
        ez2_songtable_free(s.t);
        return 0;
    }
    if (fresh)
        *fresh = s.fresh + (old && old->n > s.t->n ? old->n - s.t->n : 0);
    return s.t;
}

void ez2_songtable_free(ez2_songtable *t)
{
    if (t) {
        ez2_keymap_free(&t->by_folder);
        ez2_keymap_free(&t->by_name);
        free(t->file);
        free(t);
    }
}

void ez2_songtable_free_all(ez2_songtable *t)
{
    int i;

    for (i = 0; t && i < t->n; i++)
        file_free(t->file[i]);
    ez2_songtable_free(t);
}

int ez2_songtable_has_pack(const ez2_songtable *t, const char *name)
{
    char folder[1024];

    return (size_t)snprintf(folder, sizeof folder, "%s/", name) < sizeof folder && at_path(t, folder) != 0;
}

const ez2_songfile *ez2_songtable_find(const ez2_songtable *t, const char *name)
{
    int i = t ? ez2_keymap_get(&t->by_name, name) : -1;

    return i < 0 ? 0 : t->file[i];
}

/* ---- the file ------------------------------------------------------------- */

/* "EZ2SONG2", then numbers of eight bytes, low byte first, and texts, each its
 * length and its bytes: the root; how many folders; for each its name, folder
 * time, song.ini time and size, bmson and text; last the sum of all before. */
static const char kMagic[8] = { 'E', 'Z', '2', 'S', 'O', 'N', 'G', '2' };

typedef struct Out { FILE *f; uint64_t sum; int bad; } Out;

static uint64_t sum_of(uint64_t h, const unsigned char *p, size_t n)
{
    while (n--)
        h = (h ^ *p++) * UINT64_C(1099511628211);
    return h;
}

static void put(Out *o, const void *p, size_t n)
{
    if (n && fwrite(p, 1, n, o->f) != n)
        o->bad = 1;
    o->sum = sum_of(o->sum, (const unsigned char *)p, n);
}

static void put_num(Out *o, long long v)
{
    unsigned char b[8];
    int i;

    for (i = 0; i < 8; i++)
        b[i] = (unsigned char)((uint64_t)v >> (8 * i));
    put(o, b, 8);
}

static void put_text(Out *o, const char *s, size_t n)
{
    put_num(o, (long long)n);
    put(o, s, n);
}

#define SUM_START UINT64_C(14695981039346656037)

int ez2_songtable_save(const ez2_songtable *t, const char *root, const char *path)
{
    ez2_savefile sf;
    Out o;
    int i;

    o.f = ez2_savefile_open(&sf, path);
    if (!o.f)
        return 0;
    o.sum = SUM_START;
    o.bad = 0;
    put(&o, kMagic, sizeof kMagic);
    put_text(&o, root, strlen(root));
    put_num(&o, t->n);
    for (i = 0; i < t->n; i++) {
        const ez2_songfile *f = t->file[i];

        put_text(&o, f->folder, strlen(f->folder));
        put_num(&o, f->dir_time);
        put_num(&o, f->ini_time);
        put_num(&o, f->ini_size);
        put_num(&o, f->bmson);
        put_text(&o, f->text ? f->text : "", f->text_n);
    }
    put_num(&o, (long long)o.sum);
    if (o.bad) {
        ez2_savefile_abandon(&sf);
        return 0;
    }
    return ez2_savefile_commit(&sf);
}

typedef struct In { const unsigned char *p; size_t left; int bad; } In;

static long long get_num(In *in)
{
    uint64_t v = 0;
    int i;

    if (in->left < 8) {
        in->bad = 1;
        return 0;
    }
    for (i = 0; i < 8; i++)
        v |= (uint64_t)in->p[i] << (8 * i);
    in->p += 8;
    in->left -= 8;
    return (long long)v;
}

static const char *get_text(In *in, size_t *n)
{
    long long len = get_num(in);
    const char *s = (const char *)in->p;

    if (in->bad || len < 0 || (unsigned long long)len > in->left) {
        in->bad = 1;
        *n = 0;
        return "";
    }
    in->p += (size_t)len;
    in->left -= (size_t)len;
    *n = (size_t)len;
    return s;
}

ez2_songtable *ez2_songtable_load(const char *path, const char *root, ez2_songparse parse)
{
    ez2_songtable *t = 0;
    unsigned char *data;
    const char *s;
    size_t n = 0, len;
    long long count, i;
    int cap = 0;
    In in, tail;

    data = ez2_file_read(path, &n);
    if (!data)
        return 0;
    if (n < sizeof kMagic + 8 || memcmp(data, kMagic, sizeof kMagic) != 0)
        goto no;
    tail.p = data + n - 8;
    tail.left = 8;
    tail.bad = 0;
    if ((uint64_t)get_num(&tail) != sum_of(SUM_START, data, n - 8))
        goto no;
    in.p = data + sizeof kMagic;
    in.left = n - 8 - sizeof kMagic;
    in.bad = 0;
    s = get_text(&in, &len);
    if (in.bad || len != strlen(root) || memcmp(s, root, len) != 0)
        goto no;
    count = get_num(&in);
    if (in.bad || count < 0 || (unsigned long long)count > in.left / 48)
        goto no;
    t = (ez2_songtable *)calloc(1, sizeof *t);
    if (!t || !ez2_keymap_init(&t->by_folder, (int)count))
        goto no;
    for (i = 0; i < count; i++) {
        ez2_songfile *f = (ez2_songfile *)calloc(1, sizeof *f);

        if (!f)
            goto no;
        s = get_text(&in, &len);
        f->folder = copy_n(s, len);
        f->dir_time = get_num(&in);
        f->ini_time = get_num(&in);
        f->ini_size = get_num(&in);
        f->bmson = get_num(&in) != 0;
        s = get_text(&in, &len);
        f->text = copy_n(s, len);
        f->text_n = len;
        if (in.bad || !f->folder || !f->text || !add(t, &cap, f)) {
            file_free(f);
            goto no;
        }
        if (f->ini_size >= 0 && parse)
            f->parsed = parse(f->text, f->text_n);
    }
    if (!index_names(t))
        goto no;
    free(data);
    return t;
no:
    ez2_songtable_free(t);
    free(data);
    return 0;
}
