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

void ez2_usersongs_set_root(const char *dir)
{
    if (dir == 0 || dir[0] == 0)
        g_root[0] = 0;
    else
        snprintf(g_root, sizeof g_root, "%s", dir);
    /* the banks live beside the packages, so they arrive with the root */
    ez2_usercats_load(ez2_usersongs_root());
}

const char *ez2_usersongs_root(void)
{
    return g_root[0] ? g_root : 0;
}

int ez2_usersongs_dir(const char *key, char *out, size_t n)
{
    if (!g_root[0] || key == 0 || key[0] == 0 || out == 0)
        return 0;
    return ez2_vfs_child(g_root, key, out, n);
}

/* ---- song.ini ------------------------------------------------------------ */

typedef struct {
    char key[EZ2_SONGDB_KEY + 1];
    char title[EZ2_SONGDB_NAME + 1];
    char words[256];                     /* the title whole */
    int  converted;                      /* a converter wrote it: its plate is `words` */
    char artist[256];
    int  bms;                            /* made from a BMS song: its artist is on the plate too */
    int  category;                       /* 1..47 */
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
    char scenes[2048];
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

static int read_song_ini_file(const char *dir, SongIni *si);

/* THE PARSED FILES, KEPT (PERF-REVIEW.md M2). Every credit merged every
 * package again and every song-select row, cursor move, eyecatch and result
 * looked a user song's asset up - each one a song.ini read and parsed (472
 * packages on the owner's machine). A file is parsed again only when its
 * time or size moved, or the default bank did. */
typedef struct {
    char    dir[1024];
    long    mtime, size;
    int     bank;
    int     ok;
    SongIni si;
} IniCache;

static IniCache *g_ini;
static int       g_nini, g_ini_cap;

/* Whatever the case of `s`; `with` is lower case. */
static int begins(const char *s, const char *with)
{
    for (; *with; s++, with++)
        if (tolower((unsigned char)*s) != *with)
            return 0;
    return 1;
}

static int read_song_ini(const char *dir, SongIni *si)
{
    char path[2048];
    struct stat st;
    int i, bank = ez2_usercats_default(), ok;

    if (!ez2_vfs_child(dir, "song.ini", path, sizeof path) || stat(path, &st) != 0)
        return read_song_ini_file(dir, si);
    for (i = 0; i < g_nini; i++)
        if (strcmp(g_ini[i].dir, dir) == 0)
            break;
    if (i < g_nini && g_ini[i].mtime == (long)st.st_mtime &&
        g_ini[i].size == (long)st.st_size && g_ini[i].bank == bank) {
        *si = g_ini[i].si;
        return g_ini[i].ok;
    }
    ok = read_song_ini_file(dir, si);
    if (i == g_nini) {
        if (g_nini == g_ini_cap) {
            int cap = g_ini_cap ? g_ini_cap * 2 : 64;
            IniCache *grown = (IniCache *)realloc(g_ini, (size_t)cap * sizeof *grown);

            if (!grown)
                return ok;
            g_ini = grown;
            g_ini_cap = cap;
        }
        if (strlen(dir) >= sizeof g_ini[0].dir)
            return ok;
        g_nini++;
    }
    snprintf(g_ini[i].dir, sizeof g_ini[i].dir, "%s", dir);
    g_ini[i].mtime = (long)st.st_mtime;
    g_ini[i].size = (long)st.st_size;
    g_ini[i].bank = bank;
    g_ini[i].ok = ok;
    g_ini[i].si = *si;
    return ok;
}

static int read_song_ini_file(const char *dir, SongIni *si)
{
    char path[2048], section[32] = "";
    unsigned char *text;
    size_t n, pos = 0;

    memset(si, 0, sizeof *si);
    /* the first bank in categories.ini, which the shipped file makes CUSTOM.
     * With no file at all (no root) that is group 47, where CUSTOM has always
     * been - a default that is one of the GAME'S banks would be wrong. */
    {
        int b = ez2_usercats_default();

        si->category = EZ2_SONGDB_CATEGORIES + (b < 0 ? 0 : b) + 1;
    }
    if (!ez2_vfs_child(dir, "song.ini", path, sizeof path))
        return 0;
    text = ez2_file_read(path, &n);
    if (text == 0)
        return 0;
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
                else if (ez2_ci_equal(key, "Category")) {
                    /* A BANK NAME, looked up in categories.ini (usercats.h) -
                     * and a name that file does not have yet is APPENDED to
                     * it, so a library dropped in with a Category of its own
                     * gets a tab without anything being edited first. A bare
                     * 1..47 still picks one of the game's own banks. */
                    int digits = val[0] != 0, b;

                    for (b = 0; val[b]; b++)
                        if (val[b] < '0' || val[b] > '9')
                            digits = 0;
                    /* A NUMBER IS A NUMBER, and is tested first: handing
                     * "3" to the name lookup would REGISTER a bank called
                     * "3", because that lookup appends what it does not
                     * know. */
                    if (digits) {
                        int c = atoi(val);
                        if (c >= 1 && c <= EZ2_SONGDB_GROUPS)
                            si->category = c;
                    } else if ((b = ez2_usercats_find(val)) >= 0)
                        si->category = EZ2_SONGDB_CATEGORIES + b + 1;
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
                    snprintf(si->scenes, sizeof si->scenes, "%s", val);
            }
        }
    }
    free(text);
    return si->key[0] != 0;
}

/* ---- the merge ------------------------------------------------------------ */

static int add_to_group(ez2_songdb *db, int cat, const char *key)
{
    ez2_song_group *g = &db->groups[cat];
    char (*keys)[EZ2_SONGDB_KEY + 1];
    int i;

    for (i = 0; i < g->count; i++)
        if (ez2_ci_equal(g->keys[i], key))
            return 1;
    keys = (char (*)[EZ2_SONGDB_KEY + 1])
        realloc(g->keys, (size_t)(g->count + 1) * sizeof *keys);
    if (keys == 0)
        return 0;
    g->keys = keys;
    snprintf(g->keys[g->count], sizeof g->keys[g->count], "%s", key);
    g->count++;
    return 1;
}

static int already_imported(const char *folder_name);

/* The subfolders of the root the importer has yet to convert: a folder with
 * .bmson files, no song.ini, and (`skip_done`) no package named by its key.
 * Compacted into `names` in place; returns how many. */
static int pending_folders(char *names, size_t stride, int max, int skip_done)
{
    int count = ez2_vfs_subdirs(g_root, names, stride, max), k, n = 0;

    for (k = 0; k < count; k++) {
        const char *folder = names + (size_t)k * stride;
        char dir[2048], ini[2048], one[2048];

        if (!ez2_vfs_child(g_root, folder, dir, sizeof dir) ||
            ez2_vfs_child(dir, "song.ini", ini, sizeof ini) ||
            !ez2_vfs_child_ext(dir, ".bmson", one, sizeof one) ||
            (skip_done && already_imported(folder)))
            continue;
        if (n != k)
            memmove(names + (size_t)n * stride, folder, stride);
        n++;
    }
    return n;
}

int ez2_usersongs_import_pending(void)
{
    enum { MAX_PKG = 8192, STRIDE = 128 };   /* was 512: the owner has 472 */
    char *names;
    int count, k, done = 0;

    if (!g_root[0] || !g_importer)
        return 0;
    names = (char *)malloc((size_t)MAX_PKG * STRIDE);
    if (names == 0)
        return 0;
    count = pending_folders(names, STRIDE, MAX_PKG, 0);
    for (k = 0; k < count; k++) {
        const char *folder = names + (size_t)k * STRIDE;
        char dir[2048], key[16], pkg[2048];

        if (!ez2_vfs_child(g_root, folder, dir, sizeof dir))
            continue;
        if (g_progress)
            g_progress(folder, k, count, g_progress_user);
        /* converted on an earlier start? the package is named by the key */
        key[0] = 0;
        if (g_importer(dir, g_root, key, sizeof key) <= 0)
            continue;
        if (key[0] && ez2_vfs_child(g_root, key, pkg, sizeof pkg))
            done++;
    }
    free(names);
    return done;
}

/* Has `folder` (a bmson source) already been converted into `<root>/<key>/`?
 * The importer derives the key the same way, so the check is a name test. */
static int already_imported(const char *folder_name)
{
    char key[16], pkg[2048], ini[2048];
    size_t i, w = 0;

    for (i = 0; folder_name[i] && w < 15; i++) {
        unsigned char c = (unsigned char)folder_name[i];
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            key[w++] = (char)c;
        else if (c >= 'A' && c <= 'Z')
            key[w++] = (char)(c + 32);
    }
    key[w] = 0;
    return key[0] && ez2_vfs_child(g_root, key, pkg, sizeof pkg) &&
           ez2_vfs_child(pkg, "song.ini", ini, sizeof ini);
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
    int i;

    for (i = 0; i < g_nini; i++)
        if (g_ini[i].ok)
            title_text(&g_ini[i].si);
}

int ez2_usersongs_merge(ez2_songdb *db, const char *mode_name)
{
    enum { MAX_PKG = 8192, STRIDE = 128 };   /* was 512: the owner has 472 */
    char *names;
    int count, k, added = 0, presized = 0;

    if (!g_root[0] || db == 0 || mode_name == 0)
        return 0;
    /* bmson folders first, so their packages are in the list below */
    if (g_importer) {
        names = (char *)malloc((size_t)MAX_PKG * STRIDE);
        if (names) {
            count = pending_folders(names, STRIDE, MAX_PKG, 1);
            for (k = 0; k < count; k++) {
                const char *folder = names + (size_t)k * STRIDE;
                char dir[2048], key[16];

                if (!ez2_vfs_child(g_root, folder, dir, sizeof dir))
                    continue;
                if (g_progress)
                    g_progress(folder, k, count, g_progress_user);
                g_importer(dir, g_root, key, sizeof key);
            }
            free(names);
        }
    }
    names = (char *)malloc((size_t)MAX_PKG * STRIDE);
    if (names == 0)
        return 0;
    count = ez2_vfs_subdirs(g_root, names, STRIDE, MAX_PKG);
    /* room for every package at once, not a realloc a song */
    if (count > 0) {
        ez2_song_entry *room = (ez2_song_entry *)realloc(db->entries,
                                   (size_t)(db->count + count) * sizeof *room);
        if (room) {
            db->entries = room;
            presized = 1;
        }
    }
    for (k = 0; k < count; k++) {
        const char *folder = names + (size_t)k * STRIDE;
        char dir[2048];
        SongIni si;
        ez2_song_entry *e;
        int i, any = 0;

        if (!ez2_vfs_child(g_root, folder, dir, sizeof dir))
            continue;
        if (!read_song_ini(dir, &si))
            continue;
        title_text(&si);
        for (i = 0; i < si.nchart; i++)
            if (ez2_ci_equal(si.charts[i].mode, mode_name))
                any = 1;
        if (!any)
            continue;
        if (ez2_songdb_find(db, si.key) != 0)
            continue;                        /* shipped or merged already */
        if (!presized) {
            e = (ez2_song_entry *)realloc(db->entries,
                                          (size_t)(db->count + 1) * sizeof *e);
            if (e == 0)
                break;
            db->entries = e;
        }
        e = &db->entries[db->count];
        memset(e, 0, sizeof *e);
        snprintf(e->key, sizeof e->key, "%s", si.key);
        snprintf(e->name, sizeof e->name, "%s", si.title);
        for (i = 0; i < si.nchart; i++)
            if (ez2_ci_equal(si.charts[i].mode, mode_name) &&
                si.charts[i].tier >= 0 && si.charts[i].tier < EZ2_SONGDB_STEPS)
                e->steps[si.charts[i].tier].level = si.charts[i].level;
        db->count++;
        add_to_group(db, si.category - 1, si.key);
        added++;
    }
    free(names);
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
