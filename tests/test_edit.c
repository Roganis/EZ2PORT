/* The editor's edits, undo and saving (EZ2EDIT-ROADMAP.md step 2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PROOF THE ROADMAP ASKS FOR, over every 40th clip of the library
 * (EZ2_ROOT), core only: for each edit the editor makes - a pose moved in
 * time, re-tweened, added, removed, pasted from another layer, a value
 * changed through the tween bracket, a layer added / duplicated / moved /
 * deleted - apply then undo gives the ORIGINAL BYTES (the v148 encoding,
 * and every field), and redo gives the edited ones. Undoing everything
 * leaves the document clean again. Then Save writes the JSON into a
 * scratch theme and it reads back as the document; Export writes the .str
 * and it reads back too; a theme that already had the binary gets it
 * rewritten (the resolver would play it before the JSON); the backups
 * rotate; a draft round-trips.
 */
#include "../tools/ez2edit/core/cmd.h"
#include "../tools/ez2edit/core/doc_clip.h"
#include "../tools/ez2edit/core/edit.h"
#include "../tools/ez2edit/core/io.h"
#include "../tools/ez2edit/core/tween.h"
#include "../ez2/cfgdir.h"
#include "../ez2/file.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

static int failures, clips, edits, bad_undo, bad_redo;
static char first_bad[1200];

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* the same bytes: every field, and the file the writer makes of it */
static int same_bytes(const ez2_str *a, const ez2_str *b)
{
    unsigned char *x = 0, *y = 0;
    size_t nx = 0, ny = 0;
    int eq;

    if (!ez2_str_equal(a, b))
        return 0;
    if (ez2_str_encode(a, &x, &nx) != EZ2_STR_OK) /* VCMF: no writer - fields only */
        return 1;
    eq = ez2_str_encode(b, &y, &ny) == EZ2_STR_OK && nx == ny && !memcmp(x, y, nx);
    free(x);
    free(y);
    return eq;
}

/* one edit through the command stack, undone and redone */
typedef int (*edit_fn)(ez2_str *s, int L, int arg);

static void trial(const char *path, ez2_str *doc, ez2_cmd_stack *c, const char *label,
                  edit_fn fn, int L, int arg)
{
    ez2_str before, after;

    ez2_str_copy(doc, &before);
    ez2_cmd_begin(c, doc, label);
    fn(doc, L, arg);
    if (!ez2_cmd_end(c, doc)) {         /* it changed nothing: not an edit */
        ez2_str_free(&before);
        return;
    }
    edits++;
    ez2_str_copy(doc, &after);
    ez2_cmd_undo(c, doc);
    if (!same_bytes(doc, &before)) {
        bad_undo++;
        if (!first_bad[0])
            snprintf(first_bad, sizeof first_bad, "%s: undo of %s", path, label);
    }
    ez2_cmd_redo(c, doc);
    if (!same_bytes(doc, &after)) {
        bad_redo++;
        if (!first_bad[0])
            snprintf(first_bad, sizeof first_bad, "%s: redo of %s", path, label);
    }
    ez2_str_free(&before);
    ez2_str_free(&after);
}

/* ---- the edits ---- */

static int first_pose(const ez2_str_layer *la, int nth)
{
    int k, n = 0;
    for (k = 0; k < la->key_count; k++)
        if (ez2_tween_is_pose(la, k) && n++ == nth)
            return k;
    return -1;
}

static int e_move(ez2_str *s, int L, int arg)
{
    int p = first_pose(&s->layers[L], 1);
    (void)arg;
    return p >= 0 && ez2_tween_move_pose(&s->layers[L], p, s->layers[L].keys[p].framenum + 1) >= 0;
}
static int e_linear(ez2_str *s, int L, int arg)
{
    int p = first_pose(&s->layers[L], 0);
    return p >= 0 && (arg ? ez2_tween_set_linear(&s->layers[L], p) : ez2_tween_set_hold(&s->layers[L], p));
}
static int e_add(ez2_str *s, int L, int arg)
{
    return ez2_tween_add_pose(s, L, arg, 0) >= 0;
}
static int e_remove(ez2_str *s, int L, int arg)
{
    int p = first_pose(&s->layers[L], 1);
    (void)arg;
    return p >= 0 && ez2_tween_remove_pose(&s->layers[L], p);
}
static int e_value(ez2_str *s, int L, int arg)
{
    ez2_tween_edit e;
    int p = first_pose(&s->layers[L], 0);
    (void)arg;
    if (p < 0) return 0;
    ez2_tween_edit_begin(&s->layers[L], p, &e);
    s->layers[L].keys[p].pos[0] += 10.0f;
    s->layers[L].keys[p].color[3] = 128.0f;
    ez2_tween_edit_end(&s->layers[L], &e);
    return 1;
}
static int e_paste(ez2_str *s, int L, int arg)
{
    int p = first_pose(&s->layers[L], 0), r;
    char *text;
    if (p < 0) return 0;
    text = ez2_edit_copy_pose(s, L, p, 1);
    r = text && ez2_edit_paste_pose(s, arg, s->layers[L].keys[p].framenum + 3, text) >= 0;
    free(text);
    return r;
}
static int e_layer_add(ez2_str *s, int L, int arg)       { (void)arg; return ez2_edit_layer_add(s, L) >= 0; }
static int e_layer_dup(ez2_str *s, int L, int arg)       { (void)arg; return ez2_edit_layer_duplicate(s, L) >= 0; }
static int e_layer_move(ez2_str *s, int L, int arg)      { return ez2_edit_layer_move(s, L, arg); }
static int e_layer_delete(ez2_str *s, int L, int arg)    { (void)arg; return ez2_edit_layer_delete(s, L); }
static int e_nothing(ez2_str *s, int L, int arg)         { (void)s; (void)L; (void)arg; return 1; }

static void one_clip(const char *path)
{
    size_t n = 0;
    unsigned char *b = ez2_file_read(path, &n);
    ez2_str doc, orig;
    ez2_cmd_stack c;
    int L, busy = -1, other = -1;

    if (!b)
        return;
    memset(&doc, 0, sizeof doc);
    if (ez2_str_parse(b, n, &doc) != EZ2_STR_OK) {
        free(b);
        return;
    }
    free(b);
    clips++;
    ez2_str_copy(&doc, &orig);
    ez2_cmd_init(&c);

    for (L = 1; L < doc.layer_count; L++) {
        if (busy < 0 && ez2_tween_pose_count(&doc.layers[L]) >= 2)
            busy = L;
        else if (other < 0)
            other = L;
    }
    if (busy > 0) {
        const ez2_str_layer *la = &doc.layers[busy];
        int mid = (la->keys[0].framenum + la->keys[la->key_count - 1].framenum) / 2;
        trial(path, &doc, &c, "move", e_move, busy, 0);
        trial(path, &doc, &c, "tween", e_linear, busy, 1);
        trial(path, &doc, &c, "hold", e_linear, busy, 0);
        trial(path, &doc, &c, "add key", e_add, busy, mid + 1);
        trial(path, &doc, &c, "value", e_value, busy, 0);
        trial(path, &doc, &c, "paste", e_paste, busy, other > 0 ? other : busy);
        trial(path, &doc, &c, "remove key", e_remove, busy, 0);
    }
    if (doc.layer_count >= 2) {
        trial(path, &doc, &c, "add layer", e_layer_add, 1, 0);
        trial(path, &doc, &c, "duplicate layer", e_layer_dup, 1, 0);
        trial(path, &doc, &c, "move layer", e_layer_move, 1, doc.layer_count - 1);
        trial(path, &doc, &c, "delete layer", e_layer_delete, 1, 0);
    }
    /* nothing changed: not filed */
    {
        int before = c.nundo;
        ez2_cmd_begin(&c, &doc, "nothing");
        e_nothing(&doc, 0, 0);
        if (ez2_cmd_end(&c, &doc) || c.nundo != before)
            bad_undo++;
    }
    /* everything undone: the original, and clean */
    while (ez2_cmd_undo(&c, &doc))
        ;
    if (!same_bytes(&doc, &orig) || ez2_cmd_dirty(&c)) {
        bad_undo++;
        if (!first_bad[0])
            snprintf(first_bad, sizeof first_bad, "%s: undo all", path);
    }
    ez2_cmd_free(&c);
    ez2_str_free(&doc);
    ez2_str_free(&orig);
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
        else if (l > 4 && strcasecmp(e->d_name + l - 4, ".str") == 0 && (*seen)++ % 40 == 0)
            one_clip(p);
    }
    if (dp)
        closedir(dp);
}

/* ---- saving ---- */

static void test_save(const char *root, const char *scratch)
{
    ez2_doc_clip d;
    char path[2048], json[2300], bin[2300], msg[2400], bak[2400], theme[2100];
    unsigned char *b;
    size_t n = 0;
    ez2_str back, draft;
    FILE *f;

    snprintf(path, sizeof path, "%s/bg/Complex/b3.str", root);
    b = ez2_file_read(path, &n);
    if (!b) {
        printf("note: %s is not in this tree - the save checks are skipped\n", path);
        return;
    }
    memset(&d, 0, sizeof d);
    ez2_str_parse(b, n, &d.str);
    free(b);
    snprintf(d.file, sizeof d.file, "%s", path);
    snprintf(d.game_path, sizeof d.game_path, "bg/Complex/b3.str");
    snprintf(theme, sizeof theme, "%s/theme", scratch);
    ez2_cfgdir_set(scratch);

    ez2_io_targets(&d, theme, json, sizeof json, bin, sizeof bin);
    remove(json);
    remove(bin);
    check(ez2_io_save(&d, theme, msg, sizeof msg), "Save writes the JSON into the theme");
    printf("      %s\n", msg);
    b = ez2_file_read(json, &n);
    memset(&back, 0, sizeof back);
    check(b && ez2_str_parse(b, n, &back) == EZ2_STR_OK && same_bytes(&back, &d.str),
          "and it reads back as the document");
    free(b);
    ez2_str_free(&back);
    check(d.from_theme && strcmp(d.file, json) == 0, "the document is now the theme's file");

    d.str.layers[1].keys[0].pos[0] += 1.0f;
    check(ez2_io_save(&d, theme, msg, sizeof msg), "Save again");
    snprintf(bak, sizeof bak, "%s.bak1", json);
    f = fopen(bak, "r");
    check(f != 0, "the previous save is .bak1");
    if (f) fclose(f);

    check(ez2_io_export(&d, theme, msg, sizeof msg), "Export writes the .str beside it");
    b = ez2_file_read(bin, &n);
    memset(&back, 0, sizeof back);
    check(b && ez2_str_parse(b, n, &back) == EZ2_STR_OK && same_bytes(&back, &d.str),
          "and it reads back as the document");
    free(b);
    ez2_str_free(&back);

    /* the theme has the binary now: a Save must rewrite it, or the port
     * would go on playing the old one */
    d.str.layers[1].keys[0].pos[0] += 1.0f;
    ez2_io_save(&d, theme, msg, sizeof msg);
    printf("      %s\n", msg);
    b = ez2_file_read(bin, &n);
    memset(&back, 0, sizeof back);
    check(b && ez2_str_parse(b, n, &back) == EZ2_STR_OK && same_bytes(&back, &d.str),
          "a theme that has the binary gets it rewritten with the JSON");
    free(b);
    ez2_str_free(&back);

    /* a draft: written from an edited copy, offered back to the saved one */
    {
        ez2_doc_clip e = d;
        ez2_str_copy(&d.str, &e.str);
        e.str.layers[1].keys[0].color[0] = 7.0f;
        check(ez2_io_draft_write(&e), "a draft writes");
        memset(&draft, 0, sizeof draft);
        check(ez2_io_draft_read(&d, &draft) && same_bytes(&draft, &e.str),
              "and is offered back, being different from the document");
        ez2_str_free(&draft);
        ez2_io_draft_drop(&d);
        check(!ez2_io_draft_read(&d, &draft), "dropped, it is gone");
        ez2_str_free(&e.str);
    }
    ez2_str_free(&d.str);
}

int main(int argc, char **argv)
{
    const char *root = getenv("EZ2_ROOT");
    int seen = 0;

    if (!root || !root[0] || argc < 2) {
        printf("SKIP: EZ2_ROOT names the game (and argv[1] a scratch folder)\n");
        return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 1;
    }
    make_dir(argv[1]);
    walk(root, &seen);
    printf("%d clips, %d edits\n", clips, edits);
    if (first_bad[0])
        printf("      first: %s\n", first_bad);
    check(clips > 0 && edits > clips, "the edits ran");
    check(bad_undo == 0, "every undo gives the original bytes, and undoing all is clean");
    check(bad_redo == 0, "every redo gives the edited bytes");
    test_save(root, argv[1]);
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
