/* Saving what the editor edits. See io.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "io.h"
#include "cmd.h"

#include "../../../ez2/cfgdir.h"
#include "../../../ez2/clipjson.h"
#include "../../../ez2/file.h"
#include "../../../ez2/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int ends_ci(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcasecmp(s + a - b, tail) == 0;
}

static int exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

void ez2_io_rotate_backups(const char *path)
{
    char older[2200], newer[2200];
    int i;

    if (!exists(path))
        return;
    for (i = 3; i > 1; i--) {
        snprintf(older, sizeof older, "%s.bak%d", path, i);
        snprintf(newer, sizeof newer, "%s.bak%d", path, i - 1);
        if (exists(newer)) {
            remove(older);
            rename(newer, older);
        }
    }
    snprintf(older, sizeof older, "%s.bak1", path);
    remove(older);
    rename(path, older);                /* the new one is written in its place */
}

/* `in` without a trailing ".json" */
static void strip_json(const char *in, char *out, size_t n)
{
    snprintf(out, n, "%s", in);
    if (ends_ci(out, ".json"))
        out[strlen(out) - 5] = 0;
}

void ez2_io_targets(const ez2_doc_clip *d, const char *theme,
                    char *json, size_t jn, char *bin, size_t bn)
{
    char base[2200];

    if (d->from_theme || !d->game_path[0] || !theme || !theme[0]) {
        /* the theme's own file (keeping its spelling), or a file outside
         * the tree: next to where it was read */
        strip_json(d->file, base, sizeof base);
    } else {
        char gp[1100];
        strip_json(d->game_path, gp, sizeof gp);
        snprintf(base, sizeof base, "%s/%s", theme, gp);
    }
    snprintf(bin, bn, "%s", base);
    snprintf(json, jn, "%s.json", base);
}

static int write_file(const char *path, const char *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    int ok;

    if (!f)
        return 0;
    ok = fwrite(data, 1, n, f) == n;
    return fclose(f) == 0 && ok;
}

static int write_json(const ez2_str *s, const char *path, char *msg, size_t mn)
{
    char *text = 0;
    size_t n = 0;
    unsigned char *back;
    size_t bn = 0;
    ez2_str check;
    int ok;

    if (ez2_str_to_json(s, &text, &n) != 0 || !text) {
        snprintf(msg, mn, "the clip could not be written as JSON");
        return 0;
    }
    ez2_vfs_makedirs(path);
    ez2_io_rotate_backups(path);
    ok = write_file(path, text, n);
    free(text);
    if (!ok) {
        snprintf(msg, mn, "cannot write %s", path);
        return 0;
    }
    /* read back the way the port will read it: it must be the document */
    back = ez2_file_read(path, &bn);
    memset(&check, 0, sizeof check);
    ok = back && ez2_str_parse(back, bn, &check) == EZ2_STR_OK && ez2_str_equal(&check, s);
    free(back);
    ez2_str_free(&check);
    if (!ok) {
        snprintf(msg, mn, "%s was written but does not read back as the clip", path);
        return 0;
    }
    return 1;
}

static int write_bin(const ez2_str *s, const char *path, char *msg, size_t mn)
{
    int rc;

    ez2_vfs_makedirs(path);
    ez2_io_rotate_backups(path);
    rc = ez2_str_write(path, s);
    if (rc != EZ2_STR_OK) {
        snprintf(msg, mn, "cannot write %s: %s", path, ez2_str_strerror(rc));
        return 0;
    }
    return 1;
}

int ez2_io_save(ez2_doc_clip *d, const char *theme, char *msg, size_t n)
{
    char json[2300], bin[2300];
    int in_theme = d->from_theme || (d->game_path[0] && theme && theme[0]);
    int bin_too;

    ez2_io_targets(d, theme, json, sizeof json, bin, sizeof bin);
    /* the theme's binary would shadow the JSON: keep them the same. A file
     * outside the tree keeps its binary - that one is the user's original. */
    bin_too = in_theme && exists(bin);
    if (!write_json(&d->str, json, msg, n))
        return 0;
    if (bin_too && !write_bin(&d->str, bin, msg, n))
        return 0;
    snprintf(d->file, sizeof d->file, "%s", json);
    d->from_theme = in_theme;
    ez2_io_draft_drop(d);
    snprintf(msg, n, "saved %s%s", json,
             bin_too ? " (and the theme's .str beside it, which would otherwise be played)" : "");
    return 1;
}

int ez2_io_export(ez2_doc_clip *d, const char *theme, char *msg, size_t n)
{
    char json[2300], bin[2300];

    ez2_io_targets(d, theme, json, sizeof json, bin, sizeof bin);
    if (!d->from_theme && !(d->game_path[0] && theme && theme[0]) &&
        strcasecmp(bin, d->file) == 0) {
        snprintf(msg, n, "not exporting over the file it was read from (%s)", bin);
        return 0;
    }
    if (!write_bin(&d->str, bin, msg, n))
        return 0;
    snprintf(msg, n, "exported %s", bin);
    return 1;
}

/* ---- drafts ------------------------------------------------------------ */

int ez2_io_draft_path(const ez2_doc_clip *d, char *out, size_t n)
{
    char key[1100], leaf[1200];
    size_t i;

    snprintf(key, sizeof key, "%s", d->game_path[0] ? d->game_path : d->file);
    for (i = 0; key[i]; i++)
        if (key[i] == '/' || key[i] == '\\' || key[i] == ':')
            key[i] = '_';
    strip_json(key, leaf, sizeof leaf);
    snprintf(key, sizeof key, "ez2edit/drafts/%s.json", leaf);
    return ez2_cfgfile(key, out, n);
}

int ez2_io_draft_write(const ez2_doc_clip *d)
{
    char path[2300], *text = 0;
    size_t n = 0;
    int ok;

    if (!ez2_io_draft_path(d, path, sizeof path) || ez2_str_to_json(&d->str, &text, &n) != 0)
        return 0;
    ez2_vfs_makedirs(path);
    ok = write_file(path, text, n);
    free(text);
    return ok;
}

int ez2_io_draft_read(const ez2_doc_clip *d, ez2_str *out)
{
    char path[2300];
    struct stat ds, fs;
    unsigned char *b;
    size_t n = 0;
    int ok;

    memset(out, 0, sizeof *out);
    if (!ez2_io_draft_path(d, path, sizeof path) || stat(path, &ds) != 0)
        return 0;
    if (stat(d->file, &fs) == 0 && fs.st_mtime > ds.st_mtime)
        return 0;                       /* saved since: the draft is old */
    b = ez2_file_read(path, &n);
    ok = b && ez2_str_parse(b, n, out) == EZ2_STR_OK;
    free(b);
    if (ok && ez2_str_equal(out, &d->str))
        ok = 0;
    if (!ok)
        ez2_str_free(out);
    return ok;
}

void ez2_io_draft_drop(const ez2_doc_clip *d)
{
    char path[2300];
    if (ez2_io_draft_path(d, path, sizeof path))
        remove(path);
}
