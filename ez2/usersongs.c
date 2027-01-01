/* User songs - see usersongs.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "usersongs.h"
#include "textspec.h"
#include "usercats.h"
#include "util.h"
#include "songdb.h"
#include "vfs.h"
#include "file.h"
#include "keymap.h"
#include "songindex.h"
#include "thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <sys/stat.h>

static char g_root[2048];
static ez2_usersongs_importer g_importer;

void ez2_usersongs_set_importer(ez2_usersongs_importer fn)
{
    g_importer = fn;
}

static ez2_usersongs_progress g_progress;
static void *g_progress_user;

void ez2_usersongs_set_progress(ez2_usersongs_progress fn, void *user)
{
    g_progress = fn;
    g_progress_user = user;
}

/* ---- song.ini ------------------------------------------------------------ */

typedef struct {
    char key[EZ2_SONGDB_KEY + 1];
    char title[EZ2_SONGDB_NAME + 1];
    char words[256];                     /* the title whole */
    int  converted;                      /* a converter wrote it: its plate is `words` */
    char artist[256];
    int  bms;                            /* made from a BMS song: its artist is on the plate too */
    int  version;                        /* the game it is from, 1 + the table's `kind`; 0 unsaid */
    char category[64];                   /* [Song] Category as written, "" unsaid:
                                          * a number, or a bank's name */
    /* [Charts] rows, as written: "<Mode>.<Tier> = <level>" */
    struct { char mode[24]; int tier; int level; } charts[32];
    int  nchart;
    char asset[4][256];                  /* Disc, Songname, Eyecatch, Preview */
    char bga[256];
    int  bga_start_ms;
    char pictures[256];                  /* [Bga] Pictures - picbga.h */
    char scene[256];                     /* [Bga] Scene - a .vcq/.scr scene */
    /* [Bga] Scenes - a beatmania III song does not have ONE background. Its
     * table entry carries a SCHEDULE of measures at which the engine throws
     * the current scene away and starts another (../BM3-BGA.md 8.3), four to
     * thirty-one times a song. Written here as `<measure>:<path>` pairs,
     * resolved at import so the runtime only has to switch on a bar number. */
    const char *scenes;                  /* "" without; kept as long as the file is */
} SongIni;

static const char *const kAssetKeys[4] = { "Disc", "Songname", "Eyecatch", "Preview" };

static int tier_index(const char *t)
{
    if (ez2_ci_equal(t, "NM"))  return 0;
    if (ez2_ci_equal(t, "HD"))  return 1;
    if (ez2_ci_equal(t, "SHD")) return 2;
    if (ez2_ci_equal(t, "EX"))  return 3;
    return -1;
}


/* Whatever the case of `s`; `with` is lower case. */
static int begins(const char *s, const char *with)
{
    for (; *with; s++, with++)
        if (tolower((unsigned char)*s) != *with)
            return 0;
    return 1;
}

/* Every song.ini as a SongIni of its own, for the table (songindex.h). 0 when
 * it names no key - it is no package - or there is no memory. */
static void *parse_song_ini(const char *text, size_t n)
{
    SongIni *si = (SongIni *)calloc(1, sizeof *si);
    char section[32] = "";
    size_t pos = 0;

    if (!si)
        return 0;
    si->scenes = "";
    while (pos < n) {
        char line[512], *p, *eq, *semi;
        size_t len = 0;

        while (pos < n && text[pos] != '\n') {
            if (len < sizeof line - 1)
                line[len++] = (char)text[pos];
            pos++;
        }
        pos++;
        line[len] = 0;
        p = ez2_trim(line);
        if (*p == 0 || *p == ';' || *p == '#')
            continue;
        if (*p == '[') {
            char *end = strchr(p, ']');
            if (end) {
                *end = 0;
                snprintf(section, sizeof section, "%s", p + 1);
            }
            continue;
        }
        eq = strchr(p, '=');
        if (eq == 0)
            continue;
        *eq = 0;
        {
            char *key = ez2_trim(p), *val = ez2_trim(eq + 1);

            if (ez2_ci_equal(section, "Song") && ez2_ci_equal(key, "Title"))
                snprintf(si->words, sizeof si->words, "%s", val);
            if (ez2_ci_equal(section, "Song") && ez2_ci_equal(key, "Artist"))
                snprintf(si->artist, sizeof si->artist, "%s", val);
            /* a trailing "; comment" on a value */
            semi = strchr(val, ';');
            if (semi) {
                *semi = 0;
                val = ez2_trim(val);
            }
            if (ez2_ci_equal(section, "Song")) {
                if (ez2_ci_equal(key, "Key"))
                    snprintf(si->key, sizeof si->key, "%s", val);
                else if (ez2_ci_equal(key, "Title"))
                    snprintf(si->title, sizeof si->title, "%s", val);
                else if (ez2_ci_equal(key, "Converter")) {
                    si->converted = val[0] != 0;
                    si->bms = begins(val, "bmson2ez") || begins(val, "ez2 bmson");
                }
                else if (ez2_ci_equal(key, "Version")) {
                    int v = val[0] >= '0' && val[0] <= '9' ? atoi(val) : -1;

                    si->version = v >= 0 && v < EZ2_SONGDB_VERSIONS ? v + 1 : 0;
                }
                else if (ez2_ci_equal(key, "Category")) {
                    snprintf(si->category, sizeof si->category, "%s", val);
                }
            } else if (ez2_ci_equal(section, "Charts")) {
                char *dot = strchr(key, '.');
                if (dot && si->nchart < (int)(sizeof si->charts / sizeof si->charts[0])) {
                    int t;
                    *dot = 0;
                    t = tier_index(dot + 1);
                    if (t >= 0) {
                        snprintf(si->charts[si->nchart].mode,
                                 sizeof si->charts[si->nchart].mode, "%s", key);
                        si->charts[si->nchart].tier = t;
                        si->charts[si->nchart].level = atoi(val);
                        si->nchart++;
                    }
                }
            } else if (ez2_ci_equal(section, "Assets")) {
                int a;
                for (a = 0; a < 4; a++)
                    if (ez2_ci_equal(key, kAssetKeys[a]))
                        snprintf(si->asset[a], sizeof si->asset[a], "%s", val);
            } else if (ez2_ci_equal(section, "Bga")) {
                if (ez2_ci_equal(key, "File"))
                    snprintf(si->bga, sizeof si->bga, "%s", val);
                else if (ez2_ci_equal(key, "StartMs"))
                    si->bga_start_ms = atoi(val);
                else if (ez2_ci_equal(key, "Pictures"))
                    snprintf(si->pictures, sizeof si->pictures, "%s", val);
                else if (ez2_ci_equal(key, "Scene"))
                    snprintf(si->scene, sizeof si->scene, "%s", val);
                else if (ez2_ci_equal(key, "Scenes"))
                {
                    char *c = (char *)malloc(strlen(val) + 1);

                    if (c)
                        si->scenes = strcpy(c, val);
                }
            }
        }
    }
    if (si->key[0] != 0)
        return si;
    free(si);
    return 0;
}

/* The group a song joins, 1..EZ2_SONGDB_GROUPS: the first bank in
 * categories.ini when it says none (the shipped file makes that CUSTOM; with
 * no file at all, group 47, where CUSTOM has always been - a default that is
 * one of the GAME'S banks would be wrong). */
static int group_of(const SongIni *si, const ez2_songfile *f)
{
    const char *val = si->category;
    char pack[256];
    int b = ez2_usercats_default(), k;
    int home = EZ2_SONGDB_CATEGORIES + (b < 0 ? 0 : b) + 1;

    /* in a pack, the folder says it: the songs show where they were put */
    if (ez2_songfile_pack(f, pack, sizeof pack)) {
        b = ez2_usercats_pack(pack);
        return b >= 0 ? EZ2_SONGDB_CATEGORIES + b + 1 : home;
    }
    if (!val[0])
        return home;
    for (k = 0; val[k] >= '0' && val[k] <= '9'; k++)
        ;
    /* A NUMBER IS A NUMBER, and is tested first: handing "3" to the name
     * look-up would REGISTER a bank called "3", because that look-up appends
     * what it does not know - so a library dropped in with a Category of its
     * own gets a tab without anything being edited first. A bare 1..47 still
     * picks one of the game's own banks. */
    if (!val[k]) {
        int c = atoi(val);

        return c >= 1 && c <= EZ2_SONGDB_GROUPS ? c : home;
    }
    b = ez2_usercats_find(val);
    return b >= 0 ? EZ2_SONGDB_CATEGORIES + b + 1 : home;
}

/* ---- what the folder holds ------------------------------------------------ */

/* THE TABLE OF PACKAGES, read off the main thread while the title and the mode
 * select show (ez2_usersongs_scan), taken by the merge. `mu` guards the
 * pointers; what they point at never changes (songindex.h), and a file that
 * was replaced is kept, so a look-up may copy from it at leisure. */
static struct {
    ez2_mutex      mu;
    int            up;           /* the lock is made */
    ez2_songtable *now;          /* what every look-up reads */
    ez2_songtable *next;         /* a scan's, until a merge takes it */
    ez2_thread     th;
    int            running;      /* a thread to join */
    int            done;         /* ...which has ended */
    int            asked;        /* scanned since the last merge */
    double         first_ms;     /* how long the last scan took to have a table, */
    double         all_ms;       /* ...and to have asked every song */
    int            fresh;        /* songs it read from the disk */
    char           index[2048];  /* the file, "" for none */
    int            others;       /* ...which is another program's, and not written */
} g_scan;

/* Times for the log, by whichever thread looked. */
static void scan_took(double first, double all, int fresh)
{
    ez2_mutex_lock(&g_scan.mu);
    g_scan.first_ms = first;
    g_scan.all_ms = all;
    g_scan.fresh = fresh;
    ez2_mutex_unlock(&g_scan.mu);
}

int ez2_usersongs_scan_times(double *first_ms, double *all_ms, int *fresh)
{
    int n;

    if (!g_scan.up)
        return 0;
    ez2_mutex_lock(&g_scan.mu);
    *first_ms = g_scan.first_ms;
    *all_ms = g_scan.all_ms;
    *fresh = g_scan.fresh;
    n = g_scan.now ? g_scan.now->n : 0;
    ez2_mutex_unlock(&g_scan.mu);
    return n;
}

static void scan_publish(ez2_songtable *t)
{
    ez2_songtable *was;

    ez2_mutex_lock(&g_scan.mu);
    was = g_scan.next;
    g_scan.next = t;
    ez2_mutex_unlock(&g_scan.mu);
    ez2_songtable_free(was);             /* nobody had taken it */
}

/* The last known table, for a scan to start from. `*mine`: from the file. */
static ez2_songtable *scan_base(int *mine)
{
    *mine = !g_scan.now && g_scan.index[0];
    return *mine ? ez2_songtable_load(g_scan.index, g_root, parse_song_ini) : g_scan.now;
}

/* What the folders' own times tell first, so a merge need not wait for the
 * rest; then every song.ini asked, and the file written if anything moved. */
static int scan_thread(void *arg)
{
    const double t0 = ez2_now_ms();
    double first;
    int mine, a = 0, b = 0;
    ez2_songtable *base = scan_base(&mine), *t;

    (void)arg;
    t = ez2_songtable_scan(g_root, base, 0, parse_song_ini, &a);
    if (mine)
        ez2_songtable_free(base);
    if (t) {
        ez2_songtable *full;

        /* A merge may take it from here on. It is freed only once a later
         * table takes its place, and that is the one made below. */
        first = ez2_now_ms() - t0;
        scan_took(first, 0.0, a);
        scan_publish(t);
        full = ez2_songtable_scan(g_root, t, 1, parse_song_ini, &b);
        scan_took(first, ez2_now_ms() - t0, a + b);
        if (full) {
            scan_publish(full);
            if (g_scan.index[0] && !g_scan.others && (a || b || (mine && !base)))
                ez2_songtable_save(full, g_root, g_scan.index);
        }
    }
    ez2_mutex_lock(&g_scan.mu);
    g_scan.done = 1;
    ez2_mutex_unlock(&g_scan.mu);
    return 0;
}

/* What a scan has left becomes what every look-up reads. */
static void scan_take(void)
{
    ez2_songtable *was = 0;

    ez2_mutex_lock(&g_scan.mu);
    if (g_scan.next) {
        was = g_scan.now;
        g_scan.now = g_scan.next;
        g_scan.next = 0;
    }
    ez2_mutex_unlock(&g_scan.mu);
    ez2_songtable_free(was);
}

static void scan_join(void)
{
    if (g_scan.running) {
        ez2_thread_join(&g_scan.th);
        g_scan.running = 0;
    }
}

void ez2_usersongs_scan(void)
{
    int done;

    if (!g_root[0] || !g_scan.up)
        return;
    if (g_scan.running) {
        ez2_mutex_lock(&g_scan.mu);
        done = g_scan.done;
        ez2_mutex_unlock(&g_scan.mu);
        if (!done)
            return;                      /* one is on its way */
        scan_join();
    }
    scan_take();
    g_scan.done = 0;
    g_scan.asked = 1;
    g_scan.running = ez2_thread_start(&g_scan.th, scan_thread, 0) == 0;
    if (!g_scan.running)
        g_scan.asked = 0;
}

/* Look now, on this thread: every folder and every song.ini. */
static void scan_here(void)
{
    double t0;
    int mine, fresh = 0;
    ez2_songtable *base, *t;

    scan_join();
    scan_take();
    t0 = ez2_now_ms();
    base = scan_base(&mine);
    t = ez2_songtable_scan(g_root, base, 1, parse_song_ini, &fresh);
    scan_took(ez2_now_ms() - t0, ez2_now_ms() - t0, fresh);
    if (mine)
        ez2_songtable_free(base);
    if (!t)
        return;
    if (g_scan.index[0] && !g_scan.others && fresh)
        ez2_songtable_save(t, g_root, g_scan.index);
    scan_publish(t);
    scan_take();
}

void ez2_usersongs_set_index(const char *path)
{
    scan_join();
    snprintf(g_scan.index, sizeof g_scan.index, "%s", path ? path : "");
}

void ez2_usersongs_read_index(const char *path)
{
    ez2_usersongs_set_index(path);
    g_scan.others = 1;
}

void ez2_usersongs_set_root(const char *dir)
{
    if (!g_scan.up)
        g_scan.up = ez2_mutex_init(&g_scan.mu) == 0;
    scan_join();
    scan_publish(0);
    ez2_mutex_lock(&g_scan.mu);
    ez2_songtable_free(g_scan.now);
    g_scan.now = 0;
    g_scan.asked = 0;
    if (dir == 0 || dir[0] == 0)
        g_root[0] = 0;
    else
        snprintf(g_root, sizeof g_root, "%s", dir);
    ez2_mutex_unlock(&g_scan.mu);
    /* the banks live beside the packages, so they arrive with the root */
    ez2_usercats_load(ez2_usersongs_root());
}

const char *ez2_usersongs_root(void)
{
    return g_root[0] ? g_root : 0;
}

int ez2_usersongs_dir(const char *key, char *out, size_t n)
{
    const ez2_songfile *f;
    struct stat st;
    int known, is_pack, k = 0;

    if (!g_root[0] || key == 0 || key[0] == 0 || out == 0)
        return 0;
    ez2_mutex_lock(&g_scan.mu);
    known = g_scan.now != 0;
    f = ez2_songtable_find(g_scan.now, key);
    if (f)
        k = snprintf(out, n, "%s/%s", g_root, f->folder);
    is_pack = !f && ez2_songtable_has_pack(g_scan.now, key);
    ez2_mutex_unlock(&g_scan.mu);
    if (f)
        return k > 0 && (size_t)k < n;
    if (!known)
        return ez2_vfs_child(g_root, key, out, n);
    /* A SHIPPED SONG, nearly always: every row and disc of the select asks
     * here first, and off Windows a miss walked the whole folder, thousands
     * of names, for each. The table says no; a folder made since the scan
     * still answers to its exact name. */
    k = snprintf(out, n, "%s/%s%s", g_root, key, is_pack ? "/song.ini" : "");
    if (k > 0 && (size_t)k < n && stat(out, &st) == 0) {
        if (is_pack)                     /* was one: a pack may be called as a song is */
            out[k - 9] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

/* The package in the root's folder `dir`, 1 when it is one. */
static int read_song_ini(const char *dir, SongIni *si)
{
    const char *base = strrchr(dir, '/');
    const ez2_songfile *f;
    int known, ok = 0;

    ez2_mutex_lock(&g_scan.mu);
    known = g_scan.now != 0;
    f = ez2_songtable_find(g_scan.now, base ? base + 1 : dir);
    if (f && f->parsed) {
        *si = *(const SongIni *)f->parsed;
        ok = 1;
    }
    ez2_mutex_unlock(&g_scan.mu);
    if (!known) {                        /* asked before any merge: this one alone */
        char path[2048];
        unsigned char *text;
        SongIni *one;
        size_t n;

        if (!ez2_vfs_child(dir, "song.ini", path, sizeof path) ||
            (text = ez2_file_read(path, &n)) == 0)
            return 0;
        one = (SongIni *)parse_song_ini((const char *)text, n);
        free(text);
        if (one) {
            *si = *one;
            free(one);
            ok = 1;
        }
    }
    return ok;
}

/* ---- the merge ------------------------------------------------------------ */

/* Has `folder` (a bmson source) already been converted into `<root>/<key>/`?
 * The importer derives the key the same way, so the check is a name test. */
static int already_imported(const ez2_songtable *t, const ez2_songfile *f)
{
    const char *folder = ez2_songfile_name(f);
    char key[16];
    size_t i, w = 0;

    for (i = 0; folder[i] && w < 15; i++) {
        unsigned char c = (unsigned char)folder[i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            key[w++] = (char)c;
        else if (c >= 'A' && c <= 'Z')
            key[w++] = (char)(c + 32);
    }
    key[w] = 0;
    f = key[0] ? ez2_songtable_find(t, key) : 0;
    return f && f->ini_size >= 0;
}

/* The folders the importer has yet to convert - .bmson files, no song.ini, and
 * (`skip_done`) no package named by their key - converted, on this thread.
 * Returns how many were written; the table is looked at again after. */
static int convert_pending(int skip_done)
{
    const ez2_songtable *t = g_scan.now;
    int i, count = 0, k = 0, done = 0;

    if (!g_importer || !t)
        return 0;
    for (i = 0; i < t->n; i++)
        count += t->file[i]->bmson &&
                 !(skip_done && already_imported(t, t->file[i]));
    if (count == 0)
        return 0;
    for (i = 0; i < t->n; i++) {
        const char *folder = t->file[i]->folder;
        char dir[2048], key[16], pkg[2048], to[2048], pack[256];

        if (!t->file[i]->bmson || (skip_done && already_imported(t, t->file[i])) ||
            (size_t)snprintf(dir, sizeof dir, "%s/%s", g_root, folder) >= sizeof dir)
            continue;
        /* one in a pack stays in it */
        if (!ez2_songfile_pack(t->file[i], pack, sizeof pack))
            pack[0] = 0;
        if ((size_t)snprintf(to, sizeof to, "%s%s%s", g_root, pack[0] ? "/" : "", pack) >= sizeof to)
            continue;
        folder = ez2_songfile_name(t->file[i]);
        if (g_progress)
            g_progress(folder, k, count, g_progress_user);
        k++;
        key[0] = 0;
        if (g_importer(dir, to, key, sizeof key) <= 0)
            continue;
        if (key[0] && ez2_vfs_child(to, key, pkg, sizeof pkg))
            done++;
    }
    scan_here();
    return done;
}

int ez2_usersongs_import_pending(void)
{
    if (!g_root[0] || !g_importer)
        return 0;
    scan_here();
    return convert_pending(0);
}

/* THE ARTIST ALONE. A BMS song's line for it goes on to who made the video, the
 * picture and the notes ("A / movie: B", "C Illust:D obj:E"): from the first of
 * those on it is left out - unless nothing would be left. */
static void artist_only(char *s)
{
    static const char *const kCredit[] = { "obj", "mov", "movie", "bga", "illust", "bms", "chart", "note", "notes" };
    char *p;
    size_t k, n;

    for (p = s; *p; p++) {
        if (p == s || (p[-1] != ' ' && p[-1] != '/' && p[-1] != '('))
            continue;
        for (k = 0; k < sizeof kCredit / sizeof kCredit[0]; k++) {
            n = strlen(kCredit[k]);
            if (begins(p, kCredit[k]) && (p[n] == ':' || (p[n] == ' ' && p[n + 1] == ':'))) {
                while (p > s && (p[-1] == ' ' || p[-1] == '/' || p[-1] == '('))
                    p--;
                if (p > s)
                    *p = 0;
                return;
            }
        }
    }
}

static void title_text(const SongIni *si)
{
    char artist[sizeof si->artist];

    if (!si->converted)
        return;
    snprintf(artist, sizeof artist, "%s", si->bms ? si->artist : "");
    artist_only(artist);
    ez2_textspec_song(si->key, si->words, artist);
}

void ez2_usersongs_titles(void)
{
    const ez2_songtable *t = g_scan.now;     /* only this thread changes it */
    int i;

    for (i = 0; t && i < t->n; i++)
        if (t->file[i]->parsed)
            title_text((const SongIni *)t->file[i]->parsed);
}

int ez2_usersongs_merge(ez2_songdb *db, const char *mode_name)
{
    const ez2_songtable *t;
    ez2_song_entry *room;
    ez2_keymap have;
    int cap[EZ2_SONGDB_GROUPS];
    int k, i, ready, added = 0;

    if (!g_root[0] || db == 0 || mode_name == 0)
        return 0;
    /* The folder was looked at while the title or the mode select showed: its
     * table is there, or as good as. Nobody looked: now. */
    if (g_scan.asked) {
        ez2_mutex_lock(&g_scan.mu);
        ready = g_scan.next != 0;
        ez2_mutex_unlock(&g_scan.mu);
        if (!ready)
            scan_join();
        scan_take();
        g_scan.asked = 0;
    } else
        scan_here();
    /* bmson folders first, so their packages are in the list below */
    convert_pending(1);
    t = g_scan.now;
    if (!t || t->n == 0)
        return 0;
    /* room for every package at once: `have` points at the keys in there */
    room = (ez2_song_entry *)realloc(db->entries, (size_t)(db->count + t->n) * sizeof *room);
    if (room == 0)
        return 0;
    db->entries = room;
    if (!ez2_keymap_init(&have, db->count + t->n))
        return 0;
    for (i = 0; i < db->count; i++)
        ez2_keymap_put(&have, db->entries[i].key, i);
    for (i = 0; i < EZ2_SONGDB_GROUPS; i++)
        cap[i] = db->groups[i].count;
    for (k = 0; k < t->n; k++) {
        const SongIni *si = (const SongIni *)t->file[k]->parsed;
        ez2_song_group *g;
        ez2_song_entry *e;
        int any = 0, cat;

        if (!si)
            continue;
        title_text(si);
        cat = group_of(si, t->file[k]) - 1;              /* a new bank's name registers here */
        for (i = 0; i < si->nchart; i++)
            if (ez2_ci_equal(si->charts[i].mode, mode_name))
                any = 1;
        if (!any || ez2_keymap_get(&have, si->key) >= 0)
            continue;                        /* shipped or merged already */
        e = &db->entries[db->count];
        memset(e, 0, sizeof *e);
        snprintf(e->key, sizeof e->key, "%s", si->key);
        snprintf(e->name, sizeof e->name, "%s", si->title);
        if (si->version)
            e->kind = si->version - 1;
        e->bms = !si->version;
        for (i = 0; i < si->nchart; i++)
            if (ez2_ci_equal(si->charts[i].mode, mode_name) &&
                si->charts[i].tier >= 0 && si->charts[i].tier < EZ2_SONGDB_STEPS)
                e->steps[si->charts[i].tier].level = si->charts[i].level;
        ez2_keymap_put(&have, e->key, db->count);
        db->count++;
        added++;
        /* the key is new to the table, so to its group too - but for one the
         * game's file lists and has no song for, which is then that row */
        g = &db->groups[cat];
        for (i = 0; cat < EZ2_SONGDB_CATEGORIES && i < g->count; i++)
            if (ez2_ci_equal(g->keys[i], si->key))
                break;
        if (cat < EZ2_SONGDB_CATEGORIES && i < g->count)
            continue;
        if (g->count >= cap[cat]) {
            int nc = cap[cat] * 2 > 64 ? cap[cat] * 2 : 64;
            char (*keys)[EZ2_SONGDB_KEY + 1] = (char (*)[EZ2_SONGDB_KEY + 1])
                realloc(g->keys, (size_t)nc * sizeof *keys);

            if (keys == 0)
                continue;
            g->keys = keys;
            cap[cat] = nc;
        }
        snprintf(g->keys[g->count++], sizeof g->keys[0], "%s", si->key);
    }
    ez2_keymap_free(&have);
    return added;
}

int ez2_usersongs_asset(const char *key, const char *kind, char *out, size_t n)
{
    char dir[2048];
    SongIni si;
    int a;

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || kind == 0 || out == 0)
        return 0;
    if (!read_song_ini(dir, &si))
        return 0;
    for (a = 0; a < 4; a++)
        if (ez2_ci_equal(kind, kAssetKeys[a]) && si.asset[a][0])
            return ez2_vfs_child(dir, si.asset[a], out, n);
    return 0;
}

int ez2_usersongs_bga(const char *key, char *out, size_t n, int *start_ms)
{
    char dir[2048];
    SongIni si;

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || out == 0)
        return 0;
    if (!read_song_ini(dir, &si) || si.bga[0] == 0)
        return 0;
    if (start_ms)
        *start_ms = si.bga_start_ms;
    return ez2_vfs_child(dir, si.bga, out, n);
}

int ez2_usersongs_is_bms(const char *key)
{
    char dir[2048];
    SongIni si;

    return ez2_usersongs_dir(key, dir, sizeof dir) && read_song_ini(dir, &si) &&
           si.bms;
}

int ez2_usersongs_artist(const char *key, char *out, size_t n)
{
    char dir[2048];
    SongIni si;

    if (!out || !n)
        return 0;
    out[0] = 0;
    if (!ez2_usersongs_dir(key, dir, sizeof dir) || !read_song_ini(dir, &si) || !si.artist[0])
        return 0;
    artist_only(si.artist);
    snprintf(out, n, "%s", si.artist);
    return out[0] != 0;
}

int ez2_usersongs_version(const char *key)
{
    char dir[2048];
    SongIni si;

    return ez2_usersongs_dir(key, dir, sizeof dir) && read_song_ini(dir, &si) ?
           si.version - 1 : -1;
}

int ez2_usersongs_bga_pictures(const char *key, char *out, size_t n)
{
    char dir[2048];
    SongIni si;

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || out == 0)
        return 0;
    if (!read_song_ini(dir, &si) || si.pictures[0] == 0)
        return 0;
    return ez2_vfs_child(dir, si.pictures, out, n);
}

int ez2_usersongs_bga_schedule(const char *key, ez2_usersong_scene *out,
                               int max)
{
    char dir[2048];
    SongIni si;
    const char *p;
    int n = 0;

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || out == 0 || max <= 0)
        return 0;
    if (!read_song_ini(dir, &si) || si.scenes[0] == 0)
        return 0;

    /* `<when>:<path>` separated by spaces, `<when>` a measure or a time with a
     * trailing `s`. A path with a space in it would need quoting; none is
     * written, and the importer makes the names. */
    for (p = si.scenes; *p && n < max; ) {
        const char *colon, *end;
        char rel[1024];
        size_t len;

        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == 0)
            break;
        end = p;
        while (*end && *end != ' ' && *end != '\t')
            end++;
        colon = p;
        while (colon < end && *colon != ':')
            colon++;
        if (colon < end) {
            /* The `s` is the whole distinction, so read it off the character
             * in front of the colon rather than from what atoi/atof stopped
             * at - `2:` and `2s:` differ by nothing else. */
            if (colon > p && (colon[-1] == 's' || colon[-1] == 'S')) {
                out[n].measure = 0;
                out[n].seconds = atof(p);
            } else {
                out[n].measure = atoi(p);
                out[n].seconds = -1.0;
            }
            len = (size_t)(end - colon - 1);
            if (len >= sizeof rel)
                len = sizeof rel - 1;
            memcpy(rel, colon + 1, len);
            rel[len] = 0;
            if (ez2_vfs_resolve(dir, rel, out[n].path, sizeof out[n].path))
                n++;
        }
        p = end;
    }
    return n;
}

int ez2_usersongs_bga_scene(const char *key, char *out, size_t n)
{
    char dir[2048];
    SongIni si;

    if (!ez2_usersongs_dir(key, dir, sizeof dir) || out == 0)
        return 0;
    if (!read_song_ini(dir, &si) || si.scene[0] == 0)
        return 0;
    /* RESOLVED, NOT LOOKED UP AS A CHILD: a package may point at a scene it
     * SHARES rather than one it owns. The 136 DJMAX songs with no BGA of
     * their own all name `../_common/Concert/BG_Base.vce`, one folder for
     * the lot, the way the original plays one `Song\Common\<mode>\
     * BG_Base.vce` for every such song (@0x401ae7). ez2_vfs_resolve walks
     * the components case-insensitively and pops `..` (vfs.h), so a plain
     * file name in the package folder still resolves exactly as before. */
    return ez2_vfs_resolve(dir, si.scene, out, n);
}
