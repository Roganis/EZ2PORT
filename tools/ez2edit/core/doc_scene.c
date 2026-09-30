/* A scene open in the editor. See doc_scene.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "doc_scene.h"
#include "io.h"

#include "../../../ez2/clipjson.h"
#include "../../../ez2/file.h"
#include "../../../ez2/theme.h"
#include "../../../ez2/vfs.h"
#include "../../../scene/bga.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define DEPTH 200

static int is_absolute(const char *p)
{
    return p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':' && (p[2] == '/' || p[2] == '\\'));
}

static int ends_ci(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcasecmp(s + a - b, tail) == 0;
}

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

static void last_tick(ez2_doc_scene *d)
{
    int i;
    d->last_tick = 0;
    for (i = 0; i < d->scr.count; i++)
        if ((int)d->scr.events[i].tick > d->last_tick)
            d->last_tick = (int)d->scr.events[i].tick;
}

int ez2_scr_equal(const ez2_scr *a, const ez2_scr *b)
{
    return a->count == b->count && a->has_magic == b->has_magic && a->is_1st == b->is_1st &&
           a->is_vcqf == b->is_vcqf &&
           !memcmp(a->section_count, b->section_count, sizeof a->section_count) &&
           !memcmp(a->head, b->head, sizeof a->head) &&
           (a->count == 0 || !memcmp(a->events, b->events, (size_t)a->count * sizeof *a->events));
}

int ez2_doc_scene_open(ez2_doc_scene *d, const char *root, const char *path, char *err, size_t errn)
{
    unsigned char *bytes;
    size_t n = 0, i;
    int rc;
    char rel[2048];

    memset(d, 0, sizeof *d);
    if (is_absolute(path)) {
        snprintf(d->file, sizeof d->file, "%s", path);
        if (!ez2_theme_rel_any(path, d->game_path, sizeof d->game_path))
            d->game_path[0] = 0;
    } else {
        if (!root || !root[0] || !ez2_vfs_resolve(root, path, d->file, sizeof d->file)) {
            snprintf(err, errn, "%s is not in the game tree or the theme", path);
            return 0;
        }
        snprintf(d->game_path, sizeof d->game_path, "%s", path);
    }
    for (i = 0; d->game_path[i]; i++)
        if (d->game_path[i] == '\\')
            d->game_path[i] = '/';
    d->from_theme = ez2_theme_count() > 0 && !ez2_theme_rel(d->file, rel, sizeof rel) &&
                    ez2_theme_rel_any(d->file, rel, sizeof rel);
    bytes = ez2_file_read(d->file, &n);
    if (!bytes) {
        snprintf(err, errn, "cannot read %s", d->file);
        return 0;
    }
    rc = ez2_scr_parse(bytes, n, &d->scr);
    free(bytes);
    if (rc != EZ2_SCR_OK) {
        snprintf(err, errn, "%s is not a scene (%s)", d->file, ez2_scr_strerror(rc));
        return 0;
    }
    if (ez2_bga_open_scr(&d->scr, d->file, &d->bga) != EZ2_BGA_OK) {
        ez2_scr_free(&d->scr);
        snprintf(err, errn, "%s parsed but its player could not be made", d->file);
        return 0;
    }
    last_tick(d);
    d->next_rev = 1;
    return 1;
}

int ez2_doc_scene_refresh(ez2_doc_scene *d)
{
    ez2_bga *b = 0;
    if (ez2_bga_open_scr(&d->scr, d->file, &b) != EZ2_BGA_OK)
        return 0;
    if (d->bga)
        ez2_bga_close(d->bga);
    d->bga = b;
    last_tick(d);
    return 1;
}

static void drop_redo(ez2_doc_scene *d)
{
    int i;
    for (i = 0; i < d->nredo; i++)
        ez2_scr_free(&d->redo[i].scr);
    d->nredo = 0;
}

void ez2_doc_scene_close(ez2_doc_scene *d)
{
    int i;
    if (d->bga)
        ez2_bga_close(d->bga);
    for (i = 0; i < d->nundo; i++)
        ez2_scr_free(&d->undo[i].scr);
    drop_redo(d);
    if (d->open)
        ez2_scr_free(&d->before);
    free(d->undo);
    free(d->redo);
    ez2_scr_free(&d->scr);
    memset(d, 0, sizeof *d);
}

const char *ez2_doc_scene_name(const ez2_doc_scene *d)
{
    static char out[300];
    const char *s = d->file, *c;
    for (c = d->file; *c; c++)
        if (*c == '/' || *c == '\\')
            s = c + 1;
    snprintf(out, sizeof out, "%s%s", s, d->dirty ? " *" : "");
    return out;
}

/* ---- undo: the clip's model (core/cmd.h) on a scene ---- */

static int grow(ez2_doc_scene *d)
{
    if (!d->undo) {
        d->undo = (ez2_scene_state *)calloc(DEPTH, sizeof *d->undo);
        d->redo = (ez2_scene_state *)calloc(DEPTH, sizeof *d->redo);
    }
    return d->undo && d->redo;
}

void ez2_doc_scene_begin(ez2_doc_scene *d, const char *label)
{
    if (d->open++)
        return;
    ez2_scr_copy(&d->scr, &d->before);
    snprintf(d->label, sizeof d->label, "%s", label ? label : "edit");
}

int ez2_doc_scene_end(ez2_doc_scene *d)
{
    ez2_scene_state *s;

    if (d->open == 0 || --d->open > 0)
        return 0;
    if (ez2_scr_equal(&d->before, &d->scr) || !grow(d)) {
        ez2_scr_free(&d->before);
        ez2_doc_scene_refresh(d);
        return 0;
    }
    if (d->nundo == DEPTH) {
        ez2_scr_free(&d->undo[0].scr);
        memmove(&d->undo[0], &d->undo[1], (DEPTH - 1) * sizeof *d->undo);
        d->nundo--;
    }
    s = &d->undo[d->nundo++];
    s->scr = d->before;
    memset(&d->before, 0, sizeof d->before);
    snprintf(s->label, sizeof s->label, "%s", d->label);
    s->rev = d->rev;
    d->rev = d->next_rev++;
    drop_redo(d);
    d->dirty = d->rev != d->saved_rev;
    ez2_doc_scene_refresh(d);
    return 1;
}

static int swap(ez2_doc_scene *d, ez2_scene_state *from, int *nfrom, ez2_scene_state *to, int *nto)
{
    ez2_scene_state *a, *b;
    ez2_scr tmp;
    int rev;

    if (*nfrom == 0 || d->open || !grow(d))
        return 0;
    a = &from[--*nfrom];
    b = &to[(*nto)++];
    tmp = d->scr;
    d->scr = a->scr;
    b->scr = tmp;
    snprintf(b->label, sizeof b->label, "%s", a->label);
    rev = d->rev;
    d->rev = a->rev;
    b->rev = rev;
    d->dirty = d->rev != d->saved_rev;
    ez2_doc_scene_refresh(d);
    return 1;
}

int ez2_doc_scene_undo(ez2_doc_scene *d) { return swap(d, d->undo, &d->nundo, d->redo, &d->nredo); }
int ez2_doc_scene_redo(ez2_doc_scene *d) { return swap(d, d->redo, &d->nredo, d->undo, &d->nundo); }
const char *ez2_doc_scene_undo_label(const ez2_doc_scene *d) { return d->nundo ? d->undo[d->nundo - 1].label : 0; }
const char *ez2_doc_scene_redo_label(const ez2_doc_scene *d) { return d->nredo ? d->redo[d->nredo - 1].label : 0; }

/* ---- edits ---- */

int ez2_scene_sort(ez2_scr *s, int follow)
{
    int i, j;

    /* insertion sort: stable, and a scene holds at most a few thousand */
    for (i = 1; i < s->count; i++)
        for (j = i; j > 0; j--) {
            ez2_scr_event *a = &s->events[j - 1], *b = &s->events[j];
            if (a->section < b->section || (a->section == b->section && a->tick <= b->tick))
                break;
            ez2_scr_event t = *a;
            *a = *b;
            *b = t;
            if (follow == j) follow = j - 1;
            else if (follow == j - 1) follow = j;
        }
    memset(s->section_count, 0, sizeof s->section_count);
    for (i = 0; i < s->count; i++)
        if (s->events[i].section >= 0 && s->events[i].section < EZ2_SCR_SECTIONS)
            s->section_count[s->events[i].section]++;
    return follow;
}

int ez2_scene_add(ez2_scr *s, int section, unsigned tick, unsigned type, const char *name)
{
    ez2_scr_event *e = (ez2_scr_event *)realloc(s->events, (size_t)(s->count + 1) * sizeof *e);
    if (!e)
        return -1;
    s->events = e;
    e = &s->events[s->count];
    memset(e, 0, sizeof *e);
    e->tick = tick;
    e->type = type;
    e->section = section;
    if (name && type != EZ2_SCR_CONTROL)
        snprintf(e->name, sizeof e->name, "%s", name);
    s->count++;
    /* a new record comes after the ones already at its tick */
    return ez2_scene_sort(s, s->count - 1);
}

int ez2_scene_remove(ez2_scr *s, int i)
{
    if (i < 0 || i >= s->count)
        return 0;
    memmove(&s->events[i], &s->events[i + 1], (size_t)(s->count - i - 1) * sizeof *s->events);
    s->count--;
    ez2_scene_sort(s, -1);
    return 1;
}

int ez2_scene_move(ez2_scr *s, int i, int section, unsigned tick)
{
    if (i < 0 || i >= s->count || section < 0 || section >= EZ2_SCR_SECTIONS)
        return -1;
    s->events[i].section = section;
    s->events[i].tick = tick;
    return ez2_scene_sort(s, i);
}

/* ---- saving ---- */

static int in_theme(const ez2_doc_scene *d, const char *theme)
{
    return d->from_theme || (d->game_path[0] && theme && theme[0]);
}

static void targets(const ez2_doc_scene *d, const char *theme, char *json, size_t jn, char *bin, size_t bn)
{
    char base[2200];
    if (d->from_theme || !d->game_path[0] || !theme || !theme[0])
        snprintf(base, sizeof base, "%s", d->file);
    else
        snprintf(base, sizeof base, "%s/%s", theme, d->game_path);
    if (ends_ci(base, ".json"))
        base[strlen(base) - 5] = 0;
    snprintf(bin, bn, "%s", base);
    snprintf(json, jn, "%s.json", base);
}

static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

int ez2_doc_scene_save(ez2_doc_scene *d, const char *theme, char *msg, size_t n)
{
    char json[2300], bin[2300], *text = 0;
    size_t tn = 0, bn = 0;
    unsigned char *back;
    ez2_scr check;
    FILE *f;
    int ok, bin_too;

    targets(d, theme, json, sizeof json, bin, sizeof bin);
    bin_too = in_theme(d, theme) && exists(bin);
    if (ez2_scr_to_json(&d->scr, &text, &tn) != 0 || !text) {
        snprintf(msg, n, "the scene could not be written as JSON");
        return 0;
    }
    ez2_vfs_makedirs(json);
    ez2_io_rotate_backups(json);
    f = fopen(json, "wb");
    ok = f && fwrite(text, 1, tn, f) == tn;
    if (f && fclose(f) != 0)
        ok = 0;
    free(text);
    if (!ok) {
        snprintf(msg, n, "cannot write %s", json);
        return 0;
    }
    back = ez2_file_read(json, &bn);
    memset(&check, 0, sizeof check);
    ok = back && ez2_scr_parse(back, bn, &check) == EZ2_SCR_OK && ez2_scr_equal(&check, &d->scr);
    free(back);
    ez2_scr_free(&check);
    if (!ok) {
        snprintf(msg, n, "%s was written but does not read back as the scene", json);
        return 0;
    }
    if (bin_too) {
        ez2_io_rotate_backups(bin);
        if (ez2_scr_write(bin, &d->scr) != EZ2_SCR_OK) {
            snprintf(msg, n, "cannot write %s", bin);
            return 0;
        }
    }
    snprintf(d->file, sizeof d->file, "%s", json);
    d->from_theme = in_theme(d, theme);
    d->saved_rev = d->rev;
    d->dirty = 0;
    snprintf(msg, n, "saved %s%s", json,
             bin_too ? " (and the theme's .scr beside it, which would otherwise be played)" : "");
    return 1;
}

int ez2_doc_scene_export(ez2_doc_scene *d, const char *theme, char *msg, size_t n)
{
    char json[2300], bin[2300];
    int rc;

    targets(d, theme, json, sizeof json, bin, sizeof bin);
    if (!in_theme(d, theme) && strcasecmp(bin, d->file) == 0) {
        snprintf(msg, n, "not exporting over the file it was read from (%s)", bin);
        return 0;
    }
    ez2_vfs_makedirs(bin);
    ez2_io_rotate_backups(bin);
    rc = ez2_scr_write(bin, &d->scr);
    if (rc != EZ2_SCR_OK) {
        snprintf(msg, n, "cannot write %s: %s", bin, ez2_scr_strerror(rc));
        return 0;
    }
    snprintf(msg, n, "exported %s", bin);
    return 1;
}

/* ---- the scene's clips ---- */

int ez2_doc_scene_clip_file(const ez2_doc_scene *d, const char *record_name, char *out, size_t n)
{
    char dir[2100], leaf[EZ2_SCR_NAME + 8], rel[1100], ref[1300];

    if (!ez2_scr_asset_name(record_name, d->scr.is_vcqf ? ".vce" : ".str", leaf, sizeof leaf))
        return 0;
    dir_of(d->file, dir, sizeof dir);
    if (ez2_vfs_child(dir, leaf, out, n))
        return 1;
    if (ez2_theme_root()[0] && ez2_theme_rel_any(dir, rel, sizeof rel)) {
        snprintf(ref, sizeof ref, "%s%s%s", rel, rel[0] ? "/" : "", leaf);
        if (ez2_vfs_resolve(ez2_theme_root(), ref, out, n))
            return 1;
    }
    return 0;
}

static int list(const char *dir, const char *ext, char (*names)[128], int n, int max)
{
    DIR *dp = opendir(dir);
    struct dirent *e;
    int i;

    while (dp && (e = readdir(dp)) != 0 && n < max) {
        if (e->d_name[0] == '.' || !ends_ci(e->d_name, ext))
            continue;
        for (i = 0; i < n; i++)
            if (!strcasecmp(names[i], e->d_name))
                break;
        if (i == n)
            snprintf(names[n++], 128, "%s", e->d_name);
    }
    if (dp)
        closedir(dp);
    return n;
}

int ez2_doc_scene_folder(const ez2_doc_scene *d, const char *root, const char *theme,
                         char (*names)[128], int max)
{
    const char *ext = d->scr.is_vcqf ? ".vce" : ".str";
    char dir[2200], gd[1100], game[2200];
    int n = 0, i, j;

    dir_of(d->file, dir, sizeof dir);
    n = list(dir, ext, names, n, max);
    if (d->game_path[0] && root && root[0]) {
        dir_of(d->game_path, gd, sizeof gd);
        if (ez2_vfs_resolve(root, gd, game, sizeof game))
            n = list(game, ext, names, n, max);
    }
    if (theme && theme[0] && d->game_path[0]) {
        dir_of(d->game_path, gd, sizeof gd);
        snprintf(game, sizeof game, "%s/%s", theme, gd);
        n = list(game, ext, names, n, max);
    }
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && strcasecmp(names[j - 1], names[j]) > 0; j--) {
            char t[128];
            memcpy(t, names[j], 128);
            memcpy(names[j], names[j - 1], 128);
            memcpy(names[j - 1], t, 128);
        }
    return n;
}
