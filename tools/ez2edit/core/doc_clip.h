/* A clip open in the editor (EZ2EDIT-ROADMAP.md step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The document is the engine's own struct (ez2_str) and its player is the
 * engine's own clip, made from that struct in memory (scene/bga.h
 * ez2_bga_clip_open_str - P3), so what the editor draws is what the port
 * draws and no file is written to show an edit.
 *
 * OPENING takes a GAME PATH ("bg\Complex\b3.str", any spelling, relative to
 * the game root) or a FILE. A game path resolves the way the port resolves
 * it - the edited theme's copy first (a .str, or the .str.json that stands
 * in for it), else the game's - so the editor opens what the game would
 * play. A file under the root or a theme folder is given its game path back
 * (ez2_theme_rel_any); a file anywhere else opens with none. The clip's
 * textures resolve from the folder of the file read, and a theme's clip
 * finds the game's textures at the same relative place (scene/bga.c).
 */
#ifndef EZ2EDIT_DOC_CLIP_H
#define EZ2EDIT_DOC_CLIP_H

#include <stddef.h>

#include "../../../ez2/str.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ez2_bga_clip;

typedef struct ez2_doc_clip {
    char  game_path[1024];      /* relative to the root, "/"-separated; "" outside it */
    char  file[2048];           /* the file read */
    int   from_theme;           /* 1 when that file is the theme's copy */
    ez2_str str;                /* the document */
    struct ez2_bga_clip *clip;  /* its player, made from `str` */
    int   frames;               /* the last key's frame (ez2_bga_clip_frames) */
    int   period;               /* a loop's length (ez2_bga_clip_period) */
    int   fps;                  /* the clip's own - read, not assumed */
    int   dirty;
} ez2_doc_clip;

/* Open `path` (see above) against the game `root` ("" for none). Returns 1,
 * or 0 with a sentence in `err`. On 0 there is nothing to close. */
int  ez2_doc_clip_open(ez2_doc_clip *d, const char *root, const char *path,
                       char *err, size_t errn);
/* The player remade from `str` after an edit (reload_str - the textures of
 * unchanged cells kept). Returns 0 and leaves the old player when it cannot. */
int  ez2_doc_clip_refresh(ez2_doc_clip *d);
void ez2_doc_clip_close(ez2_doc_clip *d);

/* The label a tab shows: the file name, "*" when dirty. */
const char *ez2_doc_clip_name(const ez2_doc_clip *d);

#ifdef __cplusplus
}
#endif

#endif
