/* A clip open in the editor. See doc_clip.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "doc_clip.h"

#include "../../../ez2/file.h"
#include "../../../ez2/theme.h"
#include "../../../ez2/vfs.h"
#include "../../../scene/bga.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
