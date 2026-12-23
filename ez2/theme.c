/* The theme list. See theme.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "theme.h"
#include "vfs.h"
#include "thread.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static char g_root[1024];
static char g_dirs[EZ2_THEME_MAX][1024];
static int  g_count;

static size_t trimmed(const char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '/' || s[n - 1] == '\\'))
        n--;
    return n;
}

void ez2_theme_set_root(const char *game_root)
{
    ez2_before_change();
    if (game_root && game_root[0])
        snprintf(g_root, sizeof g_root, "%.*s", (int)trimmed(game_root), game_root);
    else
        g_root[0] = 0;
}

int ez2_theme_add(const char *dir)
{
    if (dir == 0 || dir[0] == 0 || g_count >= EZ2_THEME_MAX)
        return 0;
    ez2_before_change();
    snprintf(g_dirs[g_count], sizeof g_dirs[0], "%.*s", (int)trimmed(dir), dir);
    g_count++;
    return 1;
}

void ez2_theme_clear(void)
{
    ez2_before_change();
    g_count = 0;
}

int ez2_theme_count(void)
{
    return g_count;
}

const char *ez2_theme_dir(int i)
{
    return (i >= 0 && i < g_count) ? g_dirs[i] : 0;
}

int ez2_theme_allows(const char *path)
{
    static const char *const kinds[] = {
        ".str", ".scr", ".abm", ".bmp", ".dds", ".png",
        ".wav", ".ssf", ".spv", ".mp4", ".pvi"
    };
    const char *dot;
    size_t i;

    if (path == 0)
        return 0;
    dot = strrchr(path, '.');
    if (dot == 0 || strchr(dot, '/') || strchr(dot, '\\'))
        return 0;
    for (i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        const char *a = dot, *b = kinds[i];
        for (; *a && *b; a++, b++) {
            int ca = (*a >= 'A' && *a <= 'Z') ? *a + 32 : *a;
            if (ca != *b)
                break;
        }
        if (*a == 0 && *b == 0)
            return 1;
    }
    return 0;
}

/* Case-insensitive prefix, with '/' and '\\' equal - a resolved path keeps
 * whatever spelling and separators the root was given in. */
static int same_prefix(const char *path, const char *root, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int a = path[i], b = root[i];
        if (a == 0)
            return 0;
        if (a == '\\') a = '/';
        if (b == '\\') b = '/';
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b)
            return 0;
    }
    return 1;
}

int ez2_theme_rel(const char *resolved, char *out, size_t n)
{
    size_t rootlen;
    const char *rel;

    if (resolved == 0 || out == 0 || n == 0 || g_root[0] == 0)
        return 0;
    rootlen = strlen(g_root);
    if (!same_prefix(resolved, g_root, rootlen))
        return 0;
    rel = resolved + rootlen;
    if (*rel == '/' || *rel == '\\')
        rel++;
    else if (*rel != 0)
        return 0;                       /* a longer name that merely starts alike */
    return (size_t)snprintf(out, n, "%s", rel) < n;
}

const char *ez2_theme_root(void)
{
    return g_root;
}

/* `path` relative to `dir`, ignoring case and separators; 0 if not under it. */
static int rel_under(const char *path, const char *dir, char *out, size_t n)
{
    size_t len = dir ? trimmed(dir) : 0;

    if (len == 0 || !same_prefix(path, dir, len))
        return 0;
    if (path[len] != '/' && path[len] != '\\')
        return 0;
    return (size_t)snprintf(out, n, "%s", path + len + 1) < n;
}

int ez2_theme_rel_any(const char *path, char *out, size_t n)
{
    int i;

    if (!path || !out || n == 0)
        return 0;
    if (ez2_theme_rel(path, out, n))
        return 1;
    for (i = 0; i < g_count; i++)
        if (rel_under(path, g_dirs[i], out, n))
            return 1;
    return 0;
}

int ez2_theme_find_in(int i, const char *rel, char *out, size_t n)
{
    if (i < 0 || i >= g_count || rel == 0 || out == 0)
        return 0;
    return ez2_vfs_resolve(g_dirs[i], rel, out, n);
}

static int ci_prefix(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int ca = tolower((unsigned char)a[i]), cb = tolower((unsigned char)b[i]);
        if (ca != cb || ca == 0)
            return ca - cb;
    }
    return 0;
}

int ez2_theme_read_info(const char *dir, ez2_theme_info *info)
{
    char path[2048], line[512];
    const char *leaf;
    FILE *f = 0;
    int in_theme = 1;                   /* keys before any [section] count */

    memset(info, 0, sizeof *info);
    if (dir == 0 || dir[0] == 0)
        return 0;
    leaf = dir + trimmed(dir);
    while (leaf > dir && leaf[-1] != '/' && leaf[-1] != '\\')
        leaf--;
    snprintf(info->name, sizeof info->name, "%.*s", (int)(trimmed(dir) - (size_t)(leaf - dir)), leaf);
    if (ez2_vfs_resolve(dir, "theme.ini", path, sizeof path) ||
        ez2_vfs_resolve(dir, "mod.ini", path, sizeof path))
        f = fopen(path, "rb");
    if (f == 0)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char *c = strchr(line, ';'), *eq, *k, *v;
        if (c) *c = 0;
        k = line;
        while (*k == ' ' || *k == '\t') k++;
        if (*k == '[') {
            /* any case: ez2edit and gen.py write [Theme], and an
             * author's hand-written card may too */
            in_theme = ci_prefix(k, "[theme]", 7) == 0 ||
                       ci_prefix(k, "[mod]", 5) == 0;
            continue;
        }
        if (!in_theme || (eq = strchr(k, '=')) == 0)
            continue;
        *eq = 0;
        v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        {   /* trim both */
            size_t n;
            for (n = strlen(k); n && (k[n-1] == ' ' || k[n-1] == '\t'); n--) k[n-1] = 0;
            for (n = strlen(v); n && (v[n-1] == ' ' || v[n-1] == '\t' || v[n-1] == '\r' || v[n-1] == '\n'); n--) v[n-1] = 0;
        }
        if (strcmp(k, "Name") == 0 && v[0])          snprintf(info->name, sizeof info->name, "%s", v);
        else if (strcmp(k, "Version") == 0)          snprintf(info->version, sizeof info->version, "%s", v);
        else if (strcmp(k, "Author") == 0)           snprintf(info->author, sizeof info->author, "%s", v);
        else if (strcmp(k, "Description") == 0)      snprintf(info->description, sizeof info->description, "%s", v);
        else if (strcmp(k, "GameVersion") == 0)      info->game_version = atoi(v);
    }
    fclose(f);
    return 1;
}

int ez2_theme_find(const char *rel, char *out, size_t n)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (ez2_theme_find_in(i, rel, out, n))
            return 1;
    return 0;
}
