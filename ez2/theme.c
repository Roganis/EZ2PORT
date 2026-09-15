/* The theme list. See theme.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "theme.h"
#include "vfs.h"

#include <stdio.h>
#include <string.h>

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
    if (game_root && game_root[0])
        snprintf(g_root, sizeof g_root, "%.*s", (int)trimmed(game_root), game_root);
    else
        g_root[0] = 0;
}

int ez2_theme_add(const char *dir)
{
    if (dir == 0 || dir[0] == 0 || g_count >= EZ2_THEME_MAX)
        return 0;
    snprintf(g_dirs[g_count], sizeof g_dirs[0], "%.*s", (int)trimmed(dir), dir);
    g_count++;
    return 1;
}

void ez2_theme_clear(void)
{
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

int ez2_theme_find_in(int i, const char *rel, char *out, size_t n)
{
    if (i < 0 || i >= g_count || rel == 0 || out == 0)
        return 0;
    return ez2_vfs_resolve(g_dirs[i], rel, out, n);
}

int ez2_theme_find(const char *rel, char *out, size_t n)
{
    int i;
    for (i = 0; i < g_count; i++)
        if (ez2_theme_find_in(i, rel, out, n))
            return 1;
    return 0;
}
