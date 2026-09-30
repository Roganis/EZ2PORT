/* Themes as objects (EZ2EDIT-ROADMAP.md step 8): the folder of themes,
 * a theme's card, what it changes, its package, which ones the game plays.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * tools/editor/themes.py in C (retired in step 9; what the two agreed on is
 * golden in tests/test_themes.py) -
 * plus RENAME and the play list's ENABLE / DISABLE / ORDER, which the page
 * had only as "play this one first".
 *
 * A theme is a diff (MODDING.md decision 11): every file in it stands in
 * for a game file by the same path, or is one of the port's own overlays
 * (a screens/ manifest, text/manifest.ini, fonts under text/), its card
 * (theme.ini), or a backup (.bak1..3). Anything else is an ORPHAN - it
 * changes nothing - and is shown as one, so a mistyped folder is seen.
 *
 * THE PLAY LIST is settings.ini's `Themes =`, beside the themes folder,
 * first wins. It is written with COMMAS: settings.ini takes ';' as a
 * comment (ez2/portcfg.c), so `Themes = a;b` - what themes.py wrote -
 * plays `a` alone; the list is read with either.
 */
#ifndef EZ2EDIT_THEMES_H
#define EZ2EDIT_THEMES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_theme_card { char name[128], version[64], author[128], description[512], game_version[32]; } ez2_theme_card;

typedef struct ez2_theme_row {
    char dir[1024], folder[256];
    ez2_theme_card card;
    int  current;             /* the theme the editor writes into */
    int  playing;             /* 1-based place in the play list, 0 = not played */
} ez2_theme_row;

/* the themes folder a theme sits in (or <config>/themes) */
void ez2_themes_dir(const char *theme, char *out, size_t n);
/* the folder's themes by name, the current one first when it is elsewhere */
int  ez2_themes_list(const char *theme, ez2_theme_row **out);

void ez2_theme_read_card(const char *dir, ez2_theme_card *card);
int  ez2_theme_write_card(const char *dir, const ez2_theme_card *card);
/* the data's GameVersion (system\title\common\version.ini), 0 unknown */
int  ez2_theme_data_version(const char *root, const char *exe);

/* ---- what a theme changes ---- */
typedef struct ez2_theme_file {
    char path[1024];          /* relative to the theme, forward slashes */
    long long size;
    char kind[32];            /* texture, clip (edited), manifest, backup, orphan, ... */
    char stands_for[1024];    /* "" when it stands for nothing */
    int  has_for;
} ez2_theme_file;
/* sorted as a walk of sorted folders; returns the count, *orphans set */
int  ez2_theme_diff(const char *theme, const char *root, const char *screens_dir,
                    ez2_theme_file **out, long long *total, int *orphans);
/* one theme file (and its backups) deleted, empty folders with it - not the card */
int  ez2_theme_remove(const char *theme, const char *rel, char *err, size_t errn);
/* a .bak1..3 put back over the file it backs up (which is kept, rotated) */
int  ez2_theme_restore(const char *theme, const char *rel, char *err, size_t errn);

/* ---- packages ---- */
/* the theme folder as a zip, <folder>/... inside, backups and scratch left out */
int  ez2_theme_export(const char *theme, const char *zip, char *msg, size_t n);
/* a theme zip unpacked into the themes folder; *out_dir the new folder */
int  ez2_theme_import(const char *theme, const char *zip, int replace, char *out_dir, size_t on,
                      char *msg, size_t n);

/* ---- making, naming, playing ---- */
int  ez2_theme_new(const char *theme, const char *name, const char *root, const char *exe,
                   char *out_dir, size_t on, char *err, size_t errn);
/* the folder renamed; the play list follows */
int  ez2_theme_rename(const char *dir, const char *name, char *out_dir, size_t on, char *err, size_t errn);
/* settings.ini's play list: read, and written in the order given */
int  ez2_theme_playlist(const char *theme, char (*out)[256], int max);
int  ez2_theme_set_playlist(const char *theme, const char *const *folders, int n, char *err, size_t errn);

#ifdef __cplusplus
}
#endif

#endif
