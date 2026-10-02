/* The game's structure as one tree, for the editor's Tree panel
 * (EZ2EDIT-ROADMAP.md step 5).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * tools/gametree.py's rules, in C - checked against it node for node until
 * the browser editor was retired (step 9); tests/test_tree.py now holds it
 * to what a tree of the game must be: the screens in play order, under each the roles
 * its manifest (screens/<name>.ini) names - clip, texture, sound, movie -
 * resolved against the game tree, a clip's layer textures under it; play
 * as a node per mode (the .pvi skins' textures, the mode folder's clips);
 * what a recorded run (EZ2_TRACE_SCENES JSONL) opened on top; the song
 * backgrounds; the system clips nothing reaches. A numbered run of files
 * (title0000 .. title0149) is one node. Badges: `theme` when the theme
 * holds its own copy, `missing` when a manifest names what the tree lacks.
 *
 * Paths are norm()ed as the Python does: lower case, forward slashes,
 * .bmp as .abm and .wav as .ssf (the names the game asks for against the
 * files the disk holds). A song background's path keeps its spelling.
 */
#ifndef EZ2EDIT_TREE_H
#define EZ2EDIT_TREE_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_tree_node {
    char *name;
    const char *kind;        /* screen role clip texture sound movie mode group file */
    const char *from;        /* manifest trace skin folder clip */
    char *path;              /* norm()ed game path, or 0 */
    int   theme;             /* the theme holds its own copy (any of a run's) */
    int   missing;
    char *role, *pattern, *clip, *screen;   /* 0 when not set */
    char **run;              /* a collapsed numbered run: every path */
    int   nrun;
    int   has_children;      /* a list, even when empty */
    struct ez2_tree_node *kids;
    int   nkids, cap;
    struct ez2_tree_priv *priv;   /* the root's: the game's and theme's files */
} ez2_tree_node;

/* Build the tree. `screens` is the manifests' folder (screens/ beside the
 * executable, or the source tree's); `theme` and `trace` may be 0. The
 * root node's children are the screens, then songs and unreferenced. */
ez2_tree_node *ez2_tree_build(const char *root, const char *theme, const char *screens,
                              const char *trace);
void ez2_tree_free(ez2_tree_node *t);
/* Badges again against a theme's files - after a save, an import, a reset. */
void ez2_tree_rebadge(ez2_tree_node *t, const char *theme);
/* The game's files under system/ (the index the tree was built from), in
 * walk order: norm()ed, and as the disk spells them relative to the root. */
int  ez2_tree_file_count(const ez2_tree_node *t);
const char *ez2_tree_file_norm(const ez2_tree_node *t, int i);
const char *ez2_tree_file_real(const ez2_tree_node *t, int i);
/* The file a game path is read from under the root (its real spelling), or 0. */
const char *ez2_tree_game_file(const ez2_tree_node *t, const char *path, char *out, size_t n);
/* The theme's files that stand in for a game path - x.str.json, x.dds for
 * x.abm, x.mp4 for x.spv, any spelling (the `theme` badge's rule reversed);
 * full paths, at most `max`. */
int  ez2_tree_theme_copies(const ez2_tree_node *t, const char *path, char (*out)[1024], int max);
/* RESET (EDITOR-ROADMAP.md Q7/Q8): the theme no longer carries `path` - its
 * copies and their .bak1..3 deleted, nothing else. Returns the files
 * deleted; call ez2_tree_rebadge after a batch. */
int  ez2_tree_reset(ez2_tree_node *t, const char *path, char *msg, size_t n);
/* The tree as JSON (gametree.py's node shape), for tests/test_tree.py. */
void ez2_tree_write_json(const ez2_tree_node *t, FILE *f);
/* A numbered run's name, gametree.py's RUN_RE ^(.*?)(\d{2,5})(\.[a-z0-9]+)$:
 * the prefix, the digits and the extension; 0 when it is not one. */
int  ez2_tree_run_match(const char *name, char *prefix, size_t pn, char *digits, size_t dn,
                        char *ext, size_t en);
/* A norm()ed printf pattern (%s %d %u %c %x) against a norm()ed path,
 * the retired theme census's pattern_re */
int  ez2_tree_pattern_match(const char *pattern, const char *path);
/* norm(): the game path as the tree keys it */
void ez2_tree_norm(const char *rel, char *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif
