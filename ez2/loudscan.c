/* The loudness sweep. See loudscan.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "loudscan.h"
#include "loudness.h"
#include "savefile.h"
#include "chartmix.h"
#include "file.h"
#include "ssf.h"
#include "songindex.h"
#include "soundpack.h"
#include "vfs.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CACHE_MAGIC "# ez2port loudness cache 1"
#define FALLBACK_REF (-6.0)

/* ---- small things --------------------------------------------------------- */

static void lower(char *s)
{
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s + 32);
}

static int stamp(const char *path, long long *size, long long *mtime)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return 0;
    *size = (long long)st.st_size;
    *mtime = (long long)st.st_mtime;
    return 1;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static int cmp_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return x < y ? -1 : x > y;
}

/* Over a temporary file, so a reader never sees half of one. */
static int replace_file(const char *tmp, const char *path)
{
    if (!ez2_savefile_replace(tmp, path)) {
        remove(tmp);
        return 0;
    }
    return 1;
}

/* `only`: a comma-separated list of song keys, or everything. */
static int wanted(const char *only, const char *key)
{
    const char *p = only;
    size_t n = strlen(key);

    if (!only || !only[0])
        return 1;
    while (*p) {
        const char *e = strchr(p, ',');
        size_t len = e ? (size_t)(e - p) : strlen(p);

        while (len && (*p == ' ' || *p == '\t'))
            p++, len--;
        while (len && (p[len - 1] == ' ' || p[len - 1] == '\t'))
            len--;
        if (len == n) {
            size_t i;

            for (i = 0; i < n; i++) {
                char c = p[i];
                if (c >= 'A' && c <= 'Z')
                    c = (char)(c + 32);
                if (c != key[i])
                    break;
            }
            if (i == n)
                return 1;
        }
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

/* ---- the jobs ------------------------------------------------------------- */

void ez2_loud_scan_init(ez2_loud_scan *s)
{
    memset(s, 0, sizeof *s);
}

void ez2_loud_scan_free(ez2_loud_scan *s)
{
    int i;

    if (s->running)
        ez2_loud_scan_wait(s);
    for (i = 0; i < s->n; i++)
        free(s->job[i].path);
    free(s->job);
    free(s->group);
    memset(s, 0, sizeof *s);
}

static int add_job(ez2_loud_scan *s, int preview, int game, const char *key,
                   const char *bank, const char *path)
{
    ez2_loud_job *j;

    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 1024;
        ez2_loud_job *grown = (ez2_loud_job *)realloc(s->job, (size_t)cap * sizeof *grown);

        if (!grown)
            return 0;
        s->job = grown;
        s->cap = cap;
    }
    j = &s->job[s->n];
    memset(j, 0, sizeof *j);
    j->preview = preview;
    j->game = game;
    snprintf(j->key, sizeof j->key, "%s", key);
    lower(j->key);
    snprintf(j->bank, sizeof j->bank, "%s", bank);
    j->path = (char *)malloc(strlen(path) + 1);
    if (!j->path)
        return 0;
    strcpy(j->path, path);
    if (!stamp(path, &j->size, &j->mtime))
        j->size = j->mtime = -1;
    s->n++;
    return 1;
}

/* A folder's files of one extension, sorted; the caller frees. */
#define PATH_STRIDE 1024
static int files_ext(const char *dir, const char *ext, char **out, int max)
{
    char *buf = (char *)malloc((size_t)max * PATH_STRIDE);
    int n;

    *out = buf;
    if (!buf)
        return 0;
    n = ez2_vfs_children_ext(dir, ext, buf, PATH_STRIDE, max);
    qsort(buf, (size_t)n, PATH_STRIDE, cmp_str);
    return n;
}

#define NAME_STRIDE 256
#define MAX_FOLDERS 16384
static int subdirs(const char *dir, char **out)
{
    char *buf = (char *)malloc((size_t)MAX_FOLDERS * NAME_STRIDE);
    int n;

    *out = buf;
    if (!buf)
        return 0;
    n = ez2_vfs_subdirs(dir, buf, NAME_STRIDE, MAX_FOLDERS);
    qsort(buf, (size_t)n, NAME_STRIDE, cmp_str);
    return n;
}

/* The two things the sweep wants from a package's song.ini: [Song]
 * Category (the summary's bank) and [Assets] Preview. */
static void package_ini(const char *path, char *bank, size_t bank_n,
                        char *preview, size_t preview_n)
{
    FILE *f = fopen(path, "rb");
    char line[1024], sec[32] = "";

    bank[0] = preview[0] = 0;
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        char *semi = strchr(line, ';'), *t, *eq;

        if (semi)
            *semi = 0;
        t = ez2_trim(line);
        if (*t == '[') {
            char *close = strchr(t, ']');

            if (close)
                *close = 0;
            snprintf(sec, sizeof sec, "%s", ez2_trim(t + 1));
            continue;
        }
        if (!(eq = strchr(t, '=')))
            continue;
        *eq = 0;
        if (ez2_ci_equal(sec, "song") && ez2_ci_equal(ez2_trim(t), "category"))
            snprintf(bank, bank_n, "%s", ez2_trim(eq + 1));
        else if (ez2_ci_equal(sec, "assets") && ez2_ci_equal(ez2_trim(t), "preview"))
            snprintf(preview, preview_n, "%s", ez2_trim(eq + 1));
    }
    fclose(f);
}

static int cmp_song(const void *a, const void *b)
{
    return strcmp(ez2_songfile_name(*(ez2_songfile *const *)a),
                  ez2_songfile_name(*(ez2_songfile *const *)b));
}

int ez2_loud_scan_collect(ez2_loud_scan *s, const char *game_root,
                          const char *songs_root, const char *exe,
                          const char *only)
{
    char *names = 0, *charts = 0, *users = 0;
    ez2_songtable *t = 0;
    int nusers = 0, i, k, n;
    char dir[2048], path[2048], key[160];

    if (exe && exe[0]) {
        snprintf(s->exe, sizeof s->exe, "%s", exe);
        s->have_exe = 1;
    }

    /* the user packages first: they win over a shipped song of the same key */
    if (songs_root && songs_root[0] && (t = ez2_songtable_scan(songs_root, 0, 0, 0, 0)) != 0 &&
        t->n > 0 && (users = (char *)calloc((size_t)t->n, NAME_STRIDE)) != 0) {
        n = t->n;
        qsort(t->file, (size_t)n, sizeof *t->file, cmp_song);     /* not looked up in */
        for (i = 0; i < n; i++) {
            char *name = users + (size_t)i * NAME_STRIDE;
            char bank[32], prev[512], pack[256];
            int nc;

            snprintf(dir, sizeof dir, "%s/%s", songs_root, t->file[i]->folder);
            if (t->file[i]->ini_size < 0 || !ez2_vfs_child(dir, "song.ini", path, sizeof path))
                continue;                   /* not a package */
            snprintf(name, NAME_STRIDE, "%s", ez2_songfile_name(t->file[i]));
            lower(name);
            if (!wanted(only, name))
                continue;
            package_ini(path, bank, sizeof bank, prev, sizeof prev);
            if (ez2_songfile_pack(t->file[i], pack, sizeof pack))
                snprintf(bank, sizeof bank, "%.31s", pack);
            if (!bank[0])
                snprintf(bank, sizeof bank, "CUSTOM");
            nc = files_ext(dir, ".ez", &charts, 512);
            for (k = 0; k < nc; k++) {
                const char *c = charts + (size_t)k * PATH_STRIDE;
                const char *base = strrchr(c, '/');

                snprintf(key, sizeof key, "%s/%s", name, base ? base + 1 : c);
                add_job(s, 0, 0, key, bank, c);
            }
            free(charts);
            charts = 0;
            if (prev[0] && ez2_vfs_child(dir, prev, path, sizeof path))
                add_job(s, 1, 0, name, bank, path);
        }
        /* the package keys, for the shipped songs they stand in for */
        for (i = 0; i < n; i++)
            if (users[(size_t)i * NAME_STRIDE])
                memmove(users + (size_t)nusers++ * NAME_STRIDE,
                        users + (size_t)i * NAME_STRIDE, NAME_STRIDE);
        qsort(users, (size_t)nusers, NAME_STRIDE, cmp_str);
    }

    /* the game's own - its charts are ciphered, so only with the exe; its
     * previews are plain sound files */
    if (game_root && game_root[0]) {
        if (s->have_exe && ez2_vfs_child(game_root, "sound", dir, sizeof dir) &&
            (n = subdirs(dir, &names)) > 0) {
            for (i = 0; i < n; i++) {
                char *name = names + (size_t)i * NAME_STRIDE, folder[2048];
                int nc;

                snprintf(folder, sizeof folder, "%s/%s", dir, name);
                lower(name);
                if ((nusers && bsearch(name, users, (size_t)nusers, NAME_STRIDE, cmp_str)) ||
                    !wanted(only, name))
                    continue;
                nc = files_ext(folder, ".ez", &charts, 512);
                for (k = 0; k < nc; k++) {
                    const char *c = charts + (size_t)k * PATH_STRIDE;
                    const char *base = strrchr(c, '/');

                    snprintf(key, sizeof key, "%s/%s", name, base ? base + 1 : c);
                    add_job(s, 0, 1, key, "EZ2", c);
                }
                free(charts);
                charts = 0;
            }
        }
        if (ez2_vfs_path(dir, sizeof dir, game_root, "system", "preview", (char *)0)) {
            int np = files_ext(dir, ".ssf", &charts, 8192);

            for (k = 0; k < np; k++) {
                const char *c = charts + (size_t)k * PATH_STRIDE;
                const char *base = strrchr(c, '/');
                char *dot;

                snprintf(key, sizeof key, "%s", base ? base + 1 : c);
                if ((dot = strrchr(key, '.')) != 0)
                    *dot = 0;
                lower(key);
                if ((nusers && bsearch(key, users, (size_t)nusers, NAME_STRIDE, cmp_str)) ||
                    !wanted(only, key))
                    continue;
                add_job(s, 1, 1, key, "EZ2", c);
            }
            free(charts);
        }
    }
    free(names);
    free(users);
    ez2_songtable_free_all(t);
    return s->n;
}

/* ---- the cache ------------------------------------------------------------ */

/* The jobs' indices in path order, for the cache's lookups. */
static const ez2_loud_scan *g_sort_scan;
static int cmp_job_path(const void *a, const void *b)
{
    return strcmp(g_sort_scan->job[*(const int *)a].path,
                  g_sort_scan->job[*(const int *)b].path);
}

static int *path_index(const ez2_loud_scan *s)
{
    int *idx = (int *)malloc((size_t)(s->n ? s->n : 1) * sizeof *idx), i;

    if (!idx)
        return 0;
    for (i = 0; i < s->n; i++)
        idx[i] = i;
    g_sort_scan = s;
    qsort(idx, (size_t)s->n, sizeof *idx, cmp_job_path);
    return idx;
}

static int find_path(const ez2_loud_scan *s, const int *idx, const char *path)
{
    int lo = 0, hi = s->n - 1;

    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = strcmp(path, s->job[idx[mid]].path);

        if (c == 0)
            return idx[mid];
        if (c < 0)
            hi = mid - 1;
        else
            lo = mid + 1;
    }
    return -1;
}

/* One cache line: path TAB size mtime lufs peak seconds notes unmapped
 * missing (the numbers TAB-separated too). The path is cut out in place. */
static int cache_line(char *line, char **path, ez2_loud_job *r)
{
    char *tab = strchr(line, '\t');

    if (line[0] == '#' || !tab)
        return 0;
    *tab = 0;
    *path = line;
    return sscanf(tab + 1, "%lld\t%lld\t%lf\t%lf\t%lf\t%ld\t%ld\t%ld",
                  &r->size, &r->mtime, &r->lufs, &r->peak, &r->seconds,
                  &r->notes, &r->unmapped, &r->missing) == 8;
}

int ez2_loud_scan_cache_load(ez2_loud_scan *s, const char *path)
{
    FILE *f;
    char line[4096];
    int *idx, hits = 0;

    if (!path || !(f = fopen(path, "rb")))
        return 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, CACHE_MAGIC, strlen(CACHE_MAGIC)) != 0 ||
        !(idx = path_index(s))) {
        fclose(f);
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        ez2_loud_job r;
        char *p, *nl = strpbrk(line, "\r\n");
        int at;

        if (nl)
            *nl = 0;
        if (!cache_line(line, &p, &r) || (at = find_path(s, idx, p)) < 0)
            continue;
        if (s->job[at].size != r.size || s->job[at].mtime != r.mtime ||
            s->job[at].state == EZ2_LJ_DONE)
            continue;
        s->job[at].state = EZ2_LJ_DONE;
        s->job[at].lufs = r.lufs;
        s->job[at].peak = r.peak;
        s->job[at].seconds = r.seconds;
        s->job[at].notes = r.notes;
        s->job[at].unmapped = r.unmapped;
        s->job[at].missing = r.missing;
        hits++;
    }
    fclose(f);
    free(idx);
    s->cached = hits;
    return hits;
}

int ez2_loud_scan_cache_save(ez2_loud_scan *s, const char *path)
{
    char tmp[2048], line[4096];
    FILE *in, *out;
    int *idx, i;

    if (!path || (size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp)
        return 0;
    ez2_vfs_makedirs(path);
    if (!(out = fopen(tmp, "wb")))
        return 0;
    fprintf(out, "%s\n", CACHE_MAGIC);
    /* what an earlier run measured that this one did not look at - another
     * --only, another songs folder - stays */
    if ((in = fopen(path, "rb")) != 0) {
        if ((idx = path_index(s)) != 0 && fgets(line, sizeof line, in) &&
            strncmp(line, CACHE_MAGIC, strlen(CACHE_MAGIC)) == 0) {
            while (fgets(line, sizeof line, in)) {
                char keep[4096], *p, *nl = strpbrk(line, "\r\n");
                ez2_loud_job r;

                if (nl)
                    *nl = 0;
                snprintf(keep, sizeof keep, "%s", line);
                if (cache_line(line, &p, &r) && find_path(s, idx, p) < 0)
                    fprintf(out, "%s\n", keep);
            }
        }
        free(idx);
        fclose(in);
    }
    if (s->running)
        ez2_mutex_lock(&s->lock);
    for (i = 0; i < s->n; i++) {
        const ez2_loud_job *j = &s->job[i];

        if (j->state != EZ2_LJ_DONE)
            continue;
        fprintf(out, "%s\t%lld\t%lld\t%.4f\t%.4f\t%.3f\t%ld\t%ld\t%ld\n",
                j->path, j->size, j->mtime, j->lufs, j->peak, j->seconds,
                j->notes, j->unmapped, j->missing);
    }
    if (s->running)
        ez2_mutex_unlock(&s->lock);
    if (fclose(out) != 0) {
        remove(tmp);
        return 0;
    }
    return replace_file(tmp, path);
}

/* ---- measuring ------------------------------------------------------------ */

static void meter_result(ez2_loud *m, ez2_loud_job *r)
{
    r->lufs = ez2_loud_integrated(m);
    r->peak = ez2_loud_peak_db(m);
    r->seconds = (double)m->frames / m->rate;
}

/* One preview through the meter, at its own rate. */
static int measure_sound(const char *path, ez2_loud_job *r)
{
    unsigned char *bytes;
    size_t n = 0, f, frames, k;
    ez2_ssf ssf;
    ez2_loud m;
    float buf[4096 * 2];

    if (!(bytes = ez2_sound_image(ez2_file_read(path, &n), &n)))
        return 0;
    if (ez2_ssf_parse(bytes, n, &ssf) != EZ2_SSF_OK ||
        ez2_loud_init(&m, (double)ssf.sample_rate) != 0) {
        free(bytes);
        return 0;
    }
    frames = ez2_ssf_frames(&ssf);
    for (f = 0; f < frames; f += k) {
        for (k = 0; k < 4096 && f + k < frames; k++) {
            buf[k * 2]     = ez2_ssf_sample(&ssf, f + k, 0);
            buf[k * 2 + 1] = ez2_ssf_sample(&ssf, f + k, 1);
        }
        ez2_loud_add(&m, buf, k);
    }
    meter_result(&m, r);
    ez2_loud_free(&m);
    free(bytes);
    return 1;
}

static void chart_heard(void *user, const float *lr, size_t frames)
{
    ez2_loud_add_scaled((ez2_loud *)user, lr, frames, 1.0 / 32768.0);
}

/* One chart as the voices sum it: no master volume, no knee, no trim. `tag` is
 * its job, and `*same` the job whose mix is this one, heard already, or -1. */
static int measure_chart(const char *path, const char *exe, ez2_chartmix_song *song,
                         int tag, ez2_loud_job *r, int *same)
{
    ez2_chartmix_opts o;
    ez2_chartmix mix;
    ez2_loud m;

    *same = -1;
    memset(&o, 0, sizeof o);
    o.song = song;
    o.tag = tag + 1;
    o.sink = chart_heard;
    o.sink_user = &m;
    if (ez2_loud_init(&m, EZ2_CHARTMIX_RATE) != 0)
        return 0;
    if (ez2_chartmix_render(path, exe, &o, &mix) != EZ2_CHARTMIX_OK) {
        ez2_loud_free(&m);
        return 0;
    }
    r->notes = mix.played;
    r->unmapped = mix.unmapped;
    r->missing = mix.missing;
    if (mix.same_as) {
        *same = mix.same_as - 1;
    } else {
        meter_result(&m, r);
    }
    ez2_loud_free(&m);
    ez2_chartmix_free(&mix);
    return 1;
}

/* THE WORK IS HANDED OUT BY THE FOLDER, a song's charts to one worker, for what
 * they share (chartmix.h) - and the folder with the most first, so that none is
 * left to one core at the end. The previews go one by one. */
typedef struct ez2_loud_group { int first, end, todo; } ez2_loud_group;

static int same_folder(const ez2_loud_job *a, const ez2_loud_job *b)
{
    const char *p = strrchr(a->path, '/'), *q = strrchr(b->path, '/');
    size_t n = p ? (size_t)(p - a->path) : 0;

    return !a->preview && !b->preview && p && q && n == (size_t)(q - b->path) &&
           memcmp(a->path, b->path, n) == 0;
}

static int cmp_group(const void *a, const void *b)
{
    const ez2_loud_group *x = (const ez2_loud_group *)a, *y = (const ez2_loud_group *)b;

    if (x->todo != y->todo)
        return x->todo > y->todo ? -1 : 1;
    return x->first < y->first ? -1 : x->first > y->first;
}

static int make_groups(ez2_loud_scan *s)
{
    int i, n = 0;

    free(s->group);
    s->ngroup = 0;
    s->group = (ez2_loud_group *)malloc((size_t)(s->n ? s->n : 1) * sizeof *s->group);
    if (!s->group)
        return 0;
    for (i = 0; i < s->n; i++) {
        if (!n || !same_folder(&s->job[i - 1], &s->job[i])) {
            s->group[n].first = i;
            s->group[n++].todo = 0;
        }
        s->group[n - 1].end = i + 1;
        s->group[n - 1].todo += s->job[i].state == EZ2_LJ_TODO;
    }
    qsort(s->group, (size_t)n, sizeof *s->group, cmp_group);
    s->ngroup = n;
    return 1;
}

static int worker(void *arg)
{
    ez2_loud_scan *s = (ez2_loud_scan *)arg;
    ez2_chartmix_song *song = ez2_chartmix_song_new();
    int at = 0, end = 0;

    /* the songs as shipped, and the theme table is the main thread's */
    ez2_vfs_game_only(1);
    for (;;) {
        ez2_loud_job r, *j;
        int ok, same = -1;

        ez2_mutex_lock(&s->lock);
        for (;;) {
            while (at < end && s->job[at].state != EZ2_LJ_TODO)
                at++;
            if (at < end || s->next >= s->ngroup)
                break;
            at = s->group[s->next].first;
            end = s->group[s->next++].end;
        }
        if (s->cancel || at >= end) {
            s->active--;
            ez2_mutex_unlock(&s->lock);
            break;
        }
        ez2_mutex_unlock(&s->lock);

        j = &s->job[at];
        memset(&r, 0, sizeof r);
        ok = j->preview ? measure_sound(j->path, &r)
                        : measure_chart(j->path, s->have_exe ? s->exe : 0, song, at, &r, &same);

        ez2_mutex_lock(&s->lock);
        if (ok && same >= 0) {          /* this worker's own, and done */
            r.lufs = s->job[same].lufs;
            r.peak = s->job[same].peak;
            r.seconds = s->job[same].seconds;
        }
        if (ok) {
            j->lufs = r.lufs;
            j->peak = r.peak;
            j->seconds = r.seconds;
            j->notes = r.notes;
            j->unmapped = r.unmapped;
            j->missing = r.missing;
            j->state = EZ2_LJ_DONE;
        } else {
            j->state = EZ2_LJ_FAILED;
            s->failed++;
        }
        s->finished++;
        snprintf(s->last, sizeof s->last, "%s", j->key);
        if (s->on_job)
            s->on_job(j, s->finished, s->todo, s->on_job_user);
        ez2_mutex_unlock(&s->lock);
    }
    ez2_chartmix_song_free(song);
    return 0;
}

int ez2_loud_scan_start(ez2_loud_scan *s, int threads)
{
    int i, max = (int)(sizeof s->worker / sizeof s->worker[0]);

    if (s->running)
        return -1;
    s->todo = s->finished = s->failed = s->next = 0;
    s->cancel = 0;
    s->last[0] = 0;
    for (i = 0; i < s->n; i++)
        if (s->job[i].state != EZ2_LJ_DONE) {
            s->job[i].state = EZ2_LJ_TODO;
            s->todo++;
        }
    /* the key tables are shared state: derived once, here, then only read */
    if (s->have_exe && !ez2_file_prime_keys(s->exe))
        s->have_exe = 0;
    if (threads <= 0)
        threads = ez2_cpu_count();
    if (threads > max)
        threads = max;
    if (threads > s->todo)
        threads = s->todo > 0 ? s->todo : 1;
    if (!make_groups(s) || ez2_mutex_init(&s->lock) != 0)
        return -1;
    s->running = 1;
    s->threads = 0;
    s->active = threads;         /* each one counts itself out */
    for (i = 0; i < threads; i++) {
        if (ez2_thread_start(&s->worker[i], worker, s) != 0)
            break;
        s->threads++;
    }
    ez2_mutex_lock(&s->lock);
    s->active -= threads - s->threads;      /* the ones that never started */
    ez2_mutex_unlock(&s->lock);
    if (s->threads == 0) {
        s->active = 1;
        worker(s);               /* no thread to be had: do it here */
        ez2_vfs_game_only(0);
    }
    return 0;
}

void ez2_loud_scan_wait(ez2_loud_scan *s)
{
    int i;

    if (!s->running)
        return;
    for (i = 0; i < s->threads; i++)
        ez2_thread_join(&s->worker[i]);
    s->threads = 0;
    s->running = 0;
    ez2_mutex_free(&s->lock);
}

int ez2_loud_scan_busy(ez2_loud_scan *s)
{
    int busy;

    if (!s->running)
        return 0;
    ez2_mutex_lock(&s->lock);
    busy = s->active > 0;
    ez2_mutex_unlock(&s->lock);
    return busy;
}

void ez2_loud_scan_progress(ez2_loud_scan *s, int *finished, int *todo,
                            int *failed, char *last, int last_n)
{
    if (s->running)
        ez2_mutex_lock(&s->lock);
    if (finished) *finished = s->finished;
    if (todo)     *todo = s->todo;
    if (failed)   *failed = s->failed;
    if (last && last_n > 0)
        snprintf(last, (size_t)last_n, "%s", s->last);
    if (s->running)
        ez2_mutex_unlock(&s->lock);
}

/* ---- the results ---------------------------------------------------------- */

int ez2_loud_job_silent(const ez2_loud_job *j)
{
    return j->state == EZ2_LJ_DONE && j->lufs <= EZ2_LOUD_SILENT;
}

int ez2_loud_job_incomplete(const ez2_loud_job *j)
{
    return j->state == EZ2_LJ_DONE && !j->preview && j->lufs > EZ2_LOUD_SILENT &&
           (j->missing || j->unmapped > 0.05 * (double)(j->notes + j->unmapped));
}

static int measured(const ez2_loud_job *j)
{
    return j->state == EZ2_LJ_DONE && j->lufs > EZ2_LOUD_SILENT;
}

/* statistics.median: the middle one, or the mean of the middle two. */
static double median(double *v, int n)
{
    qsort(v, (size_t)n, sizeof *v, cmp_double);
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

int ez2_loud_scan_reference(const ez2_loud_scan *s, double *play, double *preview)
{
    double *v = (double *)malloc((size_t)(s->n ? s->n : 1) * sizeof *v);
    int kind, i, n, from_game = 1;

    for (kind = 0; kind < 2; kind++) {
        double ref = FALLBACK_REF;

        for (n = 0, i = 0; v && i < s->n; i++)
            if (s->job[i].game && s->job[i].preview == kind && measured(&s->job[i]))
                v[n++] = s->job[i].lufs;
        if (n)
            ref = median(v, n);
        else if (kind == 0)
            from_game = 0;
        if (kind == 0) { if (play) *play = ref; }
        else           { if (preview) *preview = ref; }
    }
    free(v);
    return from_game;
}

static const ez2_loud_scan *g_write_scan;
static int cmp_job_key(const void *a, const void *b)
{
    return strcmp(g_write_scan->job[*(const int *)a].key,
                  g_write_scan->job[*(const int *)b].key);
}

int ez2_loud_scan_write(const ez2_loud_scan *s, const char *path)
{
    char tmp[2048];
    FILE *f;
    int *idx, i, n = 0, kind, count = 0;
    double ref_play, ref_prev;

    if (!path || (size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp)
        return -1;
    idx = (int *)malloc((size_t)(s->n ? s->n : 1) * sizeof *idx);
    if (!idx)
        return -1;
    for (i = 0; i < s->n; i++)
        if (measured(&s->job[i]))
            idx[n++] = i;
    g_write_scan = s;
    qsort(idx, (size_t)n, sizeof *idx, cmp_job_key);
    ez2_loud_scan_reference(s, &ref_play, &ref_prev);

    ez2_vfs_makedirs(path);
    if (!(f = fopen(tmp, "wb"))) {
        free(idx);
        return -1;
    }
    fputs("; Written by the port's loudness sweep (ez2/loudscan.h) - MEASURED, not\n"
          "; chosen: integrated loudness (BS.1770, LUFS) and sample peak (dBFS) of\n"
          "; each chart as the game mixes it and of each preview. The port levels a\n"
          "; song toward [Reference] (the game's own medians) by a gain it works\n"
          "; out at playback; nothing on disk is changed. Delete this file to hear\n"
          "; every song as shipped; measure again (test menu, PORT SETTINGS >\n"
          "; SOUND, or ez2render --library) after importing songs.\n\n", f);
    fprintf(f, "[Reference]\nPlay = %.2f\nPreview = %.2f\n", ref_play, ref_prev);
    for (kind = 1; kind >= 0; kind--) {
        fprintf(f, "\n[%s]\n", kind ? "Preview" : "Play");
        for (i = 0; i < n; i++) {
            const ez2_loud_job *j = &s->job[idx[i]];

            if (j->preview != kind)
                continue;
            fprintf(f, "%s = %.2f %.2f\n", j->key, j->lufs, j->peak);
            count++;
        }
    }
    free(idx);
    if (fclose(f) != 0 || !replace_file(tmp, path)) {
        remove(tmp);
        return -1;
    }
    return count;
}

static double pct(const double *sorted, int n, double p)
{
    int at = (int)(p / 100.0 * n);

    return sorted[at < n - 1 ? at : n - 1];
}

int ez2_loud_scan_banks(const ez2_loud_scan *s, ez2_loud_bank *out, int max)
{
    char banks[64][16];
    int nb = 0, b, i, rows = 0, kind;
    double *v = (double *)malloc((size_t)(s->n ? s->n : 1) * sizeof *v);

    if (!v)
        return 0;
    /* the banks, the game's first and the rest by name */
    for (i = 0; i < s->n; i++) {
        if (!measured(&s->job[i]))
            continue;
        for (b = 0; b < nb && strcmp(banks[b], s->job[i].bank) != 0; b++)
            ;
        if (b == nb && nb < 64)
            snprintf(banks[nb++], sizeof banks[0], "%s", s->job[i].bank);
    }
    qsort(banks, (size_t)nb, sizeof banks[0], cmp_str);
    for (b = 0; b < nb; b++)
        if (strcmp(banks[b], "EZ2") == 0 && b > 0) {
            char t[16];

            memcpy(t, banks[b], sizeof t);
            memmove(banks[1], banks[0], (size_t)b * sizeof banks[0]);
            memcpy(banks[0], t, sizeof t);
        }
    for (b = 0; b < nb && rows < max; b++)
        for (kind = 0; kind < 2 && rows < max; kind++) {
            int n = 0;

            for (i = 0; i < s->n; i++)
                if (s->job[i].preview == kind && measured(&s->job[i]) &&
                    strcmp(s->job[i].bank, banks[b]) == 0)
                    v[n++] = s->job[i].lufs;
            if (!n)
                continue;
            snprintf(out[rows].bank, sizeof out[rows].bank, "%s", banks[b]);
            out[rows].preview = kind;
            out[rows].n = n;
            out[rows].median = median(v, n);       /* sorts v */
            out[rows].p10 = pct(v, n, 10);
            out[rows].p90 = pct(v, n, 90);
            out[rows].spread = v[n - 1] - v[0];
            rows++;
        }
    free(v);
    return rows;
}
