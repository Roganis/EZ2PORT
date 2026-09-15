/* THEMES - an ordered overlay over the game tree (MODDING.md 2.2, section 5).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * A theme is a folder shaped like the game tree that carries ONLY the files
 * it changes (decision 11: a theme is a diff). When the port resolves a path
 * under the game root, the enabled themes are asked first, in order, for the
 * same relative path; the first that has it wins, and a file no theme has
 * resolves to the game's own. An empty theme is the original. The HD pack is
 * a theme like any other, the last in the list (decision 5), so a theme's
 * own art beats the pack's upscale of the original's.
 *
 * WHAT A THEME MAY REPLACE is decided here by extension (decision 1: art,
 * layout, clips and sounds - never timers, flow or rules): `.str`, `.scr`,
 * `.abm`, `.bmp`, `.dds`, `.png`, `.wav`, `.ssf`, `.spv`, `.mp4`, `.pvi`. A
 * `.gds` (a mode's lanes and keys), an `.ini`, a chart or a key table is not
 * a theme's to change, and the resolver never asks a theme for one.
 *
 * FAITHFUL MODE HAS NO THEMES (decision 2): ez2play registers none under
 * EZ2_FAITHFUL or an oracle run, so this list is empty and every resolve is
 * the game tree's. The list is also empty in every tool that does not
 * register one, which is all of them but ez2play and ez2bga.
 *
 * The lookup itself is ez2/vfs.h's: a theme folder is walked case-insensitively
 * exactly as the game tree is, so a theme may spell its files as it likes. */
#ifndef EZ2_THEME_H
#define EZ2_THEME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_THEME_MAX 8

/* The game tree the themes overlay. A path is only ever redirected when it
 * lies under this root; a user-song package or a tool's literal argument has
 * no theme counterpart. */
void ez2_theme_set_root(const char *game_root);

/* Append a theme folder to the list. Earlier entries win. Returns 1, or 0
 * when the list is full or `dir` is empty. */
int  ez2_theme_add(const char *dir);
void ez2_theme_clear(void);

/* A THEME'S OWN CARD - `theme.ini` (or `mod.ini`) in its folder, optional:
 *
 *     [theme]
 *     Name        = Neon
 *     Version     = 1.2
 *     Author      = someone
 *     GameVersion = 1510      ; the version.ini number the data it was
 *                             ; built against reports; a theme carrying one
 *                             ; is REFUSED on a tree whose number differs
 *     Description = one line
 *
 * Everything is optional; a folder with no card is a theme named after its
 * folder, accepted on any data. */
typedef struct ez2_theme_info {
    char name[64];
    char version[32];
    char author[64];
    char description[160];
    int  game_version;                  /* 0 = not stated */
} ez2_theme_info;

/* Read the card. Returns 1 when a card was found (fields it lacks are
 * empty / 0), 0 when the folder has none - `info` is then the folder's own
 * name and nothing else. */
int  ez2_theme_read_info(const char *dir, ez2_theme_info *info);
int  ez2_theme_count(void);
const char *ez2_theme_dir(int i);

/* 1 if a file with this name is a theme's to replace (the extension list
 * above). */
int  ez2_theme_allows(const char *path);

/* The path of `resolved` relative to the game root, or 0 when it is not
 * under it. `resolved` may be the root itself (rel = ""). */
int  ez2_theme_rel(const char *resolved, char *out, size_t n);
/* The same, under the game root OR any theme folder - the game path a file
 * of any layer stands in for. */
int  ez2_theme_rel_any(const char *path, char *out, size_t n);
const char *ez2_theme_root(void);          /* "" until set */

/* The first theme that holds `rel` (relative to the game root, any spelling),
 * as a full path. 0 when none does - which is the normal case. */
int  ez2_theme_find(const char *rel, char *out, size_t n);
/* The same in ONE theme, by index - for a lookup that tries several spellings
 * per theme before moving to the next (the texture pack's `.dds` form). */
int  ez2_theme_find_in(int i, const char *rel, char *out, size_t n);

#ifdef __cplusplus
}
#endif
#endif
