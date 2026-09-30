/* The screen composer's model (EZ2EDIT-ROADMAP.md step 7a).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * tools/editor/screens.py (retired in step 9) and tools/theme/review.py's
 * SCREENS, in C; what the two agreed on is golden in tests/test_screens.py:
 * the screens in play order;
 * a screen's ROLES - its manifest (screens/<file>) with the theme's copy
 * (<theme>/screens/<file>) merged over it, a pattern role's path filled in
 * from its parent; the theme's copy written the way screens.py writes it
 * (art keys only - path, x, y, anchor - merged into the file line by line,
 * every other line and comment kept; a role reset drops its section and a
 * copy left empty is deleted); the ez2play command lines that shoot a
 * screen and launch one; and the HIT BOXES - where each role was drawn,
 * from the shot's draw list (--shot-draws).
 *
 * WHAT x / y MEAN, per role (the page's words): an OFFSET from where the
 * code draws it for a clip role and for the four C screens' path-keyed
 * roles; the ABSOLUTE position for a named texture role on a manifest
 * screen without phases (screen_texture_xy) - whose default is where the
 * code puts it, which the draw list shows (the box's anchor).
 */
#ifndef EZ2EDIT_SCREENS_H
#define EZ2EDIT_SCREENS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the screens ---- */
typedef struct ez2_screen_recipe {
    const char *name;          /* what ez2play --start knows it by */
    const char *label;
    const char *manifest;      /* screens/<file>, or 0 (play has none) */
    const char *shot_screen;   /* ez2play --screen for the shot, or 0 */
    const char *args[8];       /* ez2play's arguments to reach it, 0-ended */
    int skip;                  /* --shot-skip */
    int estimate;              /* seconds a shot takes, roughly */
} ez2_screen_recipe;

int ez2_screen_recipes(const ez2_screen_recipe **out);
const ez2_screen_recipe *ez2_screen_recipe_find(const char *name);

typedef struct ez2_screen_entry { char name[64], manifest[128], label[128]; } ez2_screen_entry;
/* the table's screens with a manifest, then any other .ini in screens/ */
int ez2_screen_list(const char *screens_dir, ez2_screen_entry *out, int max);
/* the manifest file of a screen name, or 0 */
int ez2_screen_manifest(const char *screens_dir, const char *name, char *out, size_t n);

/* ---- roles ---- */
typedef struct ez2_screen_role {
    char   section[160], kind[16], role[160];
    char   path[512], default_path[512];
    int    inherited, pattern, has_xy, absolute, movable;
    double x, y;
    char   anchor[16];
    char   default_x[32], default_y[32];      /* "" when the manifest has none */
    int    has_default_x, has_default_y;
    char   theme_keys[160];                   /* sorted, comma-separated */
    int    added;                             /* the theme's own role - a scene */
} ez2_screen_role;

typedef struct ez2_screen_info {
    char name[64], manifest[128], theme_file[1200];
    int  phases, theme_has;
    ez2_screen_role *roles;
    int  nroles;
    char unknown[2048];                       /* theme sections that are not roles, sorted */
    int  scene_ok;                            /* the screen draws a theme's [scene.background] */
} ez2_screen_info;

/* A THEME'S SCENE (SCENE-RENDERER.md, EZ2SKIN): the one role kind a theme
 * ADDS rather than re-points - [scene.background], an EZ2SKIN project
 * (.ez2.json / .ez2pack) by a path relative to the theme's folder, drawn
 * behind the screen when scenes are on. Every screen but the test menu
 * takes one. It shows in the roles with kind "scene" and `added` set;
 * ez2_screen_save writes its path (kept with '/', it is the theme's file,
 * not the game's) and ez2_screen_reset removes it. */
#define EZ2_SCENE_SECTION "scene.background"
/* the theme's EZ2SKIN projects (.ez2.json / .ez2pack), relative to it with
 * '/', sorted: what a scene role may name. Returns the count (at most max). */
int  ez2_screen_scene_files(const char *theme, char (*out)[512], int max);

int  ez2_screen_roles(const char *screens_dir, const char *theme, const char *name, ez2_screen_info *out);
void ez2_screen_info_free(ez2_screen_info *info);

/* A theme's change to a role: key path / x / y / anchor, a value or 0 to
 * remove. Checked as screens.py checks it; 1, or 0 with why in `err`. */
typedef struct ez2_screen_change { const char *section, *key, *value; } ez2_screen_change;
int  ez2_screen_save(const char *screens_dir, const char *theme, const char *name,
                     const ez2_screen_change *changes, int n, char *err, size_t errn);
int  ez2_screen_reset(const char *screens_dir, const char *theme, const char *name, const char *section);

/* INI merge, screens.py's ini_merge: `sections[i]` set to key=value
 * (value 0 removes the key), or removed whole when `remove[i]`. */
typedef struct ez2_ini_update { const char *section, *key, *value; int remove_section; } ez2_ini_update;
int  ez2_ini_merge(const char *path, const ez2_ini_update *u, int n, const char *const *header);

/* ---- ez2play ---- */
/* The argv that shoots `name` into `bmp` (+ its draw list) and exits, or
 * launches it in a window (launch: bmp and draws ignored). A shot is of
 * `theme` alone over the game (--only-themes: not settings.ini's play
 * list, or "the original" would still carry it); a launch is the real game. Strings point
 * at the inputs and into `buf`; returns argc (argv 0-ended). */
int  ez2_screen_argv(const char *play, const char *exe, const char *root, const char *theme,
                     const char *name, int launch, const char *bmp, const char *draws, int wide,
                     const char **argv, int max, char *buf, size_t bufn);

/* ---- hit boxes ---- */
typedef struct ez2_screen_box {
    char   section[160];
    float  (*quads)[8];        /* outline order */
    int    nquads;
    int    anchor[2];          /* the top-left the manifest's x / y name */
} ez2_screen_box;
/* `bases`: the folders a draw's texture path may be under (the theme, the
 * root, the HD pack) - it is taken relative to the first that holds it */
int  ez2_screen_boxes(const ez2_screen_info *info, const char *draws, const char *const *bases, int nbases,
                      ez2_screen_box **out);
/* the same from draws in memory - a running session's (platform.h
 * ezDrawListGet: the texture path, the clip, the corners) */
typedef struct ez2_screen_draw { const char *tex, *clip; float xy[8]; } ez2_screen_draw;
int  ez2_screen_boxes_from(const ez2_screen_info *info, const ez2_screen_draw *d, int n,
                           const char *const *bases, int nbases, ez2_screen_box **out);
void ez2_screen_boxes_free(ez2_screen_box *b, int n);

#ifdef __cplusplus
}
#endif

#endif
