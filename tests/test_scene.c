/* The editor's scene document (EZ2EDIT-ROADMAP.md step 4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * tools/ez2edit/core/doc_scene.c over every 10th .scr of the library
 * (EZ2_ROOT): a clip record added, an event moved to another section and
 * tick, its name and decoration bytes changed, an event removed - each
 * undone to the ORIGINAL BYTES (the writer's encoding, and every field),
 * redone to the edited ones, and every edit leaving each section's events
 * in tick order (the order the sequencer walks). Then a scene saved into a
 * scratch theme reads back as the document, and Export writes the .scr.
 */
#include "../tools/ez2edit/core/doc_scene.h"
#include "../platform/platform.h"
#include "../ez2/theme.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int failures, scenes, edits, bad_undo, bad_redo, bad_order;
static char first_bad[1200];

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int same_bytes(const ez2_scr *a, const ez2_scr *b)
{
    unsigned char *x = 0, *y = 0;
    size_t nx = 0, ny = 0;
    int eq;
    if (!ez2_scr_equal(a, b))
        return 0;
    if (ez2_scr_encode(a, &x, &nx) != EZ2_SCR_OK)
        return 1;                       /* the writer has no form for it: fields only */
    eq = ez2_scr_encode(b, &y, &ny) == EZ2_SCR_OK && nx == ny && !memcmp(x, y, nx);
    free(x);
    free(y);
    return eq;
}

static int ordered(const ez2_scr *s)
{
    int i;
    for (i = 1; i < s->count; i++)
        if (s->events[i].section < s->events[i - 1].section ||
            (s->events[i].section == s->events[i - 1].section && s->events[i].tick < s->events[i - 1].tick))
            return 0;
    return 1;
}

typedef void (*edit_fn)(ez2_scr *s);
static void e_add(ez2_scr *s)    { ez2_scene_add(s, 3, 90, EZ2_SCR_CLIP, "added"); }
static void e_move(ez2_scr *s)   { if (s->count) ez2_scene_move(s, 0, 9, 7); }
static void e_name(ez2_scr *s)   { if (s->count) snprintf(s->events[s->count - 1].name, EZ2_SCR_NAME, "renamed"); }
static void e_deco(ez2_scr *s)   { if (s->count) s->events[0].deco[4] ^= 0x55; }
static void e_remove(ez2_scr *s) { if (s->count) ez2_scene_remove(s, s->count / 2); }

static void trial(ez2_doc_scene *d, const char *path, const char *label, edit_fn fn)
{
    ez2_scr before, after;
    ez2_scr_copy(&d->scr, &before);
    ez2_doc_scene_begin(d, label);
    fn(&d->scr);
    if (!ez2_doc_scene_end(d)) {
        ez2_scr_free(&before);
        return;
    }
    edits++;
    if (!ordered(&d->scr)) bad_order++;
    ez2_scr_copy(&d->scr, &after);
    ez2_doc_scene_undo(d);
    if (!same_bytes(&d->scr, &before)) {
        bad_undo++;
        if (!first_bad[0]) snprintf(first_bad, sizeof first_bad, "%s: undo of %s", path, label);
    }
    ez2_doc_scene_redo(d);
    if (!same_bytes(&d->scr, &after)) {
        bad_redo++;
        if (!first_bad[0]) snprintf(first_bad, sizeof first_bad, "%s: redo of %s", path, label);
    }
    ez2_scr_free(&before);
    ez2_scr_free(&after);
}

static void one(const char *path)
{
    ez2_doc_scene d;
    char err[600];
    ez2_scr orig;

    if (!ez2_doc_scene_open(&d, "", path, err, sizeof err))
        return;
    if (!d.scr.has_magic || d.scr.is_1st) {       /* the 1st format converts, it does not write back */
        ez2_doc_scene_close(&d);
        return;
    }
    scenes++;
    ez2_scr_copy(&d.scr, &orig);
    trial(&d, path, "add", e_add);
    trial(&d, path, "move", e_move);
    trial(&d, path, "name", e_name);
    trial(&d, path, "deco", e_deco);
    trial(&d, path, "remove", e_remove);
    while (ez2_doc_scene_undo(&d))
        ;
    if (!same_bytes(&d.scr, &orig) || d.dirty) {
        bad_undo++;
        if (!first_bad[0]) snprintf(first_bad, sizeof first_bad, "%s: undo all", path);
    }
    ez2_scr_free(&orig);
    ez2_doc_scene_close(&d);
}

static void walk(const char *dir, int *seen)
{
    DIR *dp = opendir(dir);
    struct dirent *e;
    while (dp && (e = readdir(dp)) != 0) {
        char p[2048];
        struct stat st;
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.')
            continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            walk(p, seen);
        else if (l > 4 && !strcasecmp(e->d_name + l - 4, ".scr") && (*seen)++ % 10 == 0)
            one(p);
    }
    if (dp)
        closedir(dp);
}

int main(int argc, char **argv)
{
    const char *root = getenv("EZ2_ROOT");
    char theme[1100], msg[2600], json[2400];
    ez2_doc_scene d;
    int seen = 0;

    if (!root || !root[0] || argc < 2) {
        printf("SKIP: EZ2_ROOT names the game (and argv[1] a scratch folder)\n");
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }
    ezSetAssetRoot(root);
    ez2_theme_set_root(root);
    walk(root, &seen);
    printf("%d scenes, %d edits\n", scenes, edits);
    if (first_bad[0])
        printf("      first: %s\n", first_bad);
    check(scenes > 0 && edits > scenes, "the edits ran");
    check(bad_undo == 0, "every undo gives the original bytes, and undoing all is clean");
    check(bad_redo == 0, "every redo gives the edited bytes");
    check(bad_order == 0, "every edit leaves each section in tick order");

    snprintf(theme, sizeof theme, "%s/theme", argv[1]);
    ez2_theme_add(theme);
    if (ez2_doc_scene_open(&d, root, "bg/Complex/Complex.scr", msg, sizeof msg)) {
        ez2_doc_scene_begin(&d, "add");
        ez2_scene_add(&d.scr, 2, 30, EZ2_SCR_LOOP, "b3");
        ez2_doc_scene_end(&d);
        check(ez2_doc_scene_save(&d, theme, msg, sizeof msg), "Save writes the scene into the theme");
        printf("      %s\n", msg);
        snprintf(json, sizeof json, "%s/bg/Complex/Complex.scr.json", theme);
        check(!strcmp(d.file, json) && !d.dirty, "and it is the document's file now, clean");
        check(ez2_doc_scene_export(&d, theme, msg, sizeof msg), "Export writes the .scr beside it");
        ez2_doc_scene_close(&d);
        /* opened again by its game path: the theme's copy, as the port plays it */
        check(ez2_doc_scene_open(&d, root, "bg/Complex/Complex.scr", msg, sizeof msg) && d.from_theme,
              "the game path now opens the theme's copy");
        ez2_doc_scene_close(&d);
    } else {
        printf("note: %s - the save checks are skipped\n", msg);
    }
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
