/* A clip open in the editor. See doc_clip.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "doc_clip.h"

#include "../../../ez2/file.h"
#include "../../../ez2/scr.h"
#include "../../../ez2/theme.h"
#include "../../../ez2/vfs.h"
#include "../../../scene/bga.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int is_absolute(const char *p)
{
    return p[0] == '/' || p[0] == '\\' ||
           (p[0] && p[1] == ':' && (p[2] == '/' || p[2] == '\\'));
}

int ez2_doc_clip_open(ez2_doc_clip *d, const char *root, const char *path,
                      char *err, size_t errn)
{
    unsigned char *bytes;
    size_t n = 0, i;
    int rc;

    memset(d, 0, sizeof *d);
    if (!path || !path[0]) {
        snprintf(err, errn, "no clip named");
        return 0;
    }
    if (is_absolute(path)) {
        snprintf(d->file, sizeof d->file, "%s", path);
        if (!ez2_theme_rel_any(path, d->game_path, sizeof d->game_path))
            d->game_path[0] = 0;
    } else {
        if (!root || !root[0]) {
            snprintf(err, errn, "%s is a game path and there is no game root", path);
            return 0;
        }
        if (!ez2_vfs_resolve(root, path, d->file, sizeof d->file)) {
            snprintf(err, errn, "%s is not in the game tree or the theme", path);
            return 0;
        }
        snprintf(d->game_path, sizeof d->game_path, "%s", path);
    }
    for (i = 0; d->game_path[i]; i++)
        if (d->game_path[i] == '\\')
            d->game_path[i] = '/';
    /* read from a theme = under a theme folder, not under the game root */
    {
        char rel[2048];
        d->from_theme = ez2_theme_count() > 0 &&
                        !ez2_theme_rel(d->file, rel, sizeof rel) &&
                        ez2_theme_rel_any(d->file, rel, sizeof rel);
    }

    bytes = ez2_file_read(d->file, &n);
    if (!bytes) {
        snprintf(err, errn, "cannot read %s", d->file);
        return 0;
    }
    rc = ez2_str_parse(bytes, n, &d->str);
    free(bytes);
    if (rc != EZ2_STR_OK) {
        snprintf(err, errn, "%s is not a clip (%s)", d->file, ez2_str_strerror(rc));
        return 0;
    }
    d->clip = ez2_bga_clip_open_str(&d->str, d->file);
    if (!d->clip) {
        ez2_str_free(&d->str);
        snprintf(err, errn, "%s parsed but its player could not be made", d->file);
        return 0;
    }
    d->frames = ez2_bga_clip_frames(d->clip);
    d->period = ez2_bga_clip_period(d->clip);
    d->fps = d->str.fps > 0 ? d->str.fps : 60;
    ez2_cmd_init(&d->cmd);
    return 1;
}

int ez2_doc_clip_refresh(ez2_doc_clip *d)
{
    if (!d || !d->clip || !ez2_bga_clip_reload_str(d->clip, &d->str))
        return 0;
    d->frames = ez2_bga_clip_frames(d->clip);
    d->period = ez2_bga_clip_period(d->clip);
    d->fps = d->str.fps > 0 ? d->str.fps : 60;
    return 1;
}

void ez2_doc_clip_close(ez2_doc_clip *d)
{
    if (!d)
        return;
    if (d->clip)
        ez2_bga_clip_free(d->clip);
    ez2_cmd_free(&d->cmd);
    ez2_str_free(&d->str);
    memset(d, 0, sizeof *d);
}

const char *ez2_doc_clip_name(const ez2_doc_clip *d)
{
    static char out[300];
    const char *s = d->file, *c;

    for (c = d->file; *c; c++)
        if (*c == '/' || *c == '\\')
            s = c + 1;
    snprintf(out, sizeof out, "%s%s", s, d->dirty ? " *" : "");
    return out;
}

void ez2_doc_clip_begin(ez2_doc_clip *d, const char *label)
{
    ez2_cmd_begin(&d->cmd, &d->str, label);
    d->dirty = ez2_cmd_dirty(&d->cmd);
}

void ez2_doc_clip_changed(ez2_doc_clip *d)
{
    ez2_doc_clip_refresh(d);
    d->dirty = 1;
}

int ez2_doc_clip_end(ez2_doc_clip *d)
{
    int filed = ez2_cmd_end(&d->cmd, &d->str);
    ez2_doc_clip_refresh(d);
    d->dirty = ez2_cmd_dirty(&d->cmd);
    return filed;
}

void ez2_doc_clip_cancel(ez2_doc_clip *d)
{
    ez2_cmd_cancel(&d->cmd, &d->str);
    ez2_doc_clip_refresh(d);
    d->dirty = ez2_cmd_dirty(&d->cmd);
}

int ez2_doc_clip_undo(ez2_doc_clip *d)
{
    int ok = ez2_cmd_undo(&d->cmd, &d->str);
    if (ok)
        ez2_doc_clip_refresh(d);
    d->dirty = ez2_cmd_dirty(&d->cmd);
    return ok;
}

int ez2_doc_clip_redo(ez2_doc_clip *d)
{
    int ok = ez2_cmd_redo(&d->cmd, &d->str);
    if (ok)
        ez2_doc_clip_refresh(d);
    d->dirty = ez2_cmd_dirty(&d->cmd);
    return ok;
}

void ez2_doc_clip_saved(ez2_doc_clip *d)
{
    ez2_cmd_mark_saved(&d->cmd);
    d->dirty = 0;
}

/* ---- textures ---- */

static void dir_of(const char *path, char *out, size_t n)
{
    size_t i, cut = 0;
    for (i = 0; path[i]; i++)
        if (path[i] == '/' || path[i] == '\\')
            cut = i;
    if (cut > 0)
        snprintf(out, n, "%.*s", (int)cut, path);
    else
        snprintf(out, n, ".");
}

int ez2_doc_clip_texture_file(const ez2_doc_clip *d, const char *name, char *out, size_t n)
{
    char dir[2100], alt[EZ2_STR_NAME + 8], rel[1100], ref[1300];

    dir_of(d->file, dir, sizeof dir);
    if (ez2_vfs_child(dir, name, out, n))
        return 1;
    if (ez2_scr_asset_name(name, ".abm", alt, sizeof alt) && ez2_vfs_child(dir, alt, out, n))
        return 1;
    if (ez2_theme_root()[0] && ez2_theme_rel_any(dir, rel, sizeof rel)) {
        snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", name);
        if (ez2_vfs_resolve(ez2_theme_root(), ref, out, n))
            return 1;
        if (ez2_scr_asset_name(name, ".abm", alt, sizeof alt)) {
            snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", alt);
            if (ez2_vfs_resolve(ez2_theme_root(), ref, out, n))
                return 1;
        }
    }
    return 0;
}

void ez2_doc_clip_texture_dir(const ez2_doc_clip *d, const char *theme, char *out, size_t n)
{
    if (d->game_path[0] && theme && theme[0]) {
        char gdir[1100];
        dir_of(d->game_path, gdir, sizeof gdir);
        if (strcmp(gdir, ".") == 0)
            snprintf(out, n, "%s", theme);
        else
            snprintf(out, n, "%s/%s", theme, gdir);
    } else {
        dir_of(d->file, out, n);
    }
}

static int is_picture(const char *name)
{
    static const char *const ext[] = { ".abm", ".bmp", ".dds", ".png", ".jpg" };
    size_t l = strlen(name), i;
    for (i = 0; i < sizeof ext / sizeof *ext; i++)
        if (l > 4 && strcasecmp(name + l - 4, ext[i]) == 0)
            return 1;
    return 0;
}

static int list_dir(const char *dir, char (*names)[128], int *flags, int n, int max, int theme)
{
    DIR *dp = opendir(dir);
    struct dirent *e;
    int i;

    while (dp && (e = readdir(dp)) != 0 && n < max) {
        if (e->d_name[0] == '.' || !is_picture(e->d_name))
            continue;
        for (i = 0; i < n; i++)
            if (strcasecmp(names[i], e->d_name) == 0)
                break;
        if (i < n) {
            flags[i] |= theme;
            continue;
        }
        snprintf(names[n], 128, "%s", e->d_name);
        flags[n++] = theme;
    }
    if (dp)
        closedir(dp);
    return n;
}

int ez2_doc_clip_folder(const ez2_doc_clip *d, const char *root, const char *theme,
                        char (*names)[128], int *theme_flags, int max)
{
    char tdir[2200], gdir[2200], gpd[1100];
    int n = 0, i, j;

    ez2_doc_clip_texture_dir(d, theme, tdir, sizeof tdir);
    n = list_dir(tdir, names, theme_flags, n, max, theme && theme[0] && d->game_path[0] ? 1 : 0);
    if (d->game_path[0] && root && root[0]) {
        dir_of(d->game_path, gpd, sizeof gpd);
        if (ez2_vfs_resolve(root, gpd, gdir, sizeof gdir) && strcmp(gdir, tdir) != 0) {
            /* the game's own folder, with the theme overlay off for the lookup */
            n = list_dir(gdir, names, theme_flags, n, max, 0);
        }
    }
    /* by name, keeping the flags with their names */
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && strcasecmp(names[j - 1], names[j]) > 0; j--) {
            char t[128];
            int f = theme_flags[j];
            memcpy(t, names[j], 128);
            memcpy(names[j], names[j - 1], 128);
            memcpy(names[j - 1], t, 128);
            theme_flags[j] = theme_flags[j - 1];
            theme_flags[j - 1] = f;
        }
    return n;
}

int ez2_doc_clip_reopen(ez2_doc_clip *d)
{
    struct ez2_bga_clip *c = ez2_bga_clip_open_str(&d->str, d->file);
    if (!c)
        return 0;
    if (d->clip)
        ez2_bga_clip_free(d->clip);
    d->clip = c;
    d->frames = ez2_bga_clip_frames(c);
    d->period = ez2_bga_clip_period(c);
    return 1;
}
