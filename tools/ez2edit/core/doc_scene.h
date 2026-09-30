/* A scene open in the editor (EZ2EDIT-ROADMAP.md step 4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A `.scr` is ten sections played at once, each a list of records at 60 Hz
 * ticks (ez2/scr.h): a clip one-shot or looping, a stop, the waving flag,
 * the cloth mesh. The document is the engine's ez2_scr; its player is the
 * engine's scene made from it in memory (ez2_bga_open_scr - P3), remade
 * after an edit. Opening, saving and the theme-binary rule are the clip's
 * (core/doc_clip.h, core/io.h).
 *
 * THE ORDER IS THE SEQUENCER'S: each section walks its records in array
 * order, so every edit leaves the events sorted by section, then tick (a
 * stable sort - records at one tick keep their order), and section_count
 * matching. An edit returns the event's index AFTER that sort.
 *
 * Undo is the clip's model on a scene: every command keeps the scene as it
 * was, so undo gives back the original bytes.
 */
#ifndef EZ2EDIT_DOC_SCENE_H
#define EZ2EDIT_DOC_SCENE_H

#include <stddef.h>

#include "../../../ez2/scr.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ez2_bga;

typedef struct ez2_scene_state { ez2_scr scr; char label[64]; int rev; } ez2_scene_state;

typedef struct ez2_doc_scene {
    char  game_path[1024];
    char  file[2048];
    int   from_theme;
    ez2_scr scr;
    struct ez2_bga *bga;
    int   last_tick;
    int   dirty;
    /* the undo stack */
    ez2_scene_state *undo, *redo;
    int   nundo, nredo, open;
    ez2_scr before;
    char  label[64];
    int   rev, next_rev, saved_rev;
} ez2_doc_scene;

int  ez2_doc_scene_open(ez2_doc_scene *d, const char *root, const char *path, char *err, size_t errn);
void ez2_doc_scene_close(ez2_doc_scene *d);
/* the player remade from `scr` (every clip read again) */
int  ez2_doc_scene_refresh(ez2_doc_scene *d);
const char *ez2_doc_scene_name(const ez2_doc_scene *d);

void ez2_doc_scene_begin(ez2_doc_scene *d, const char *label);
int  ez2_doc_scene_end(ez2_doc_scene *d);
int  ez2_doc_scene_undo(ez2_doc_scene *d);
int  ez2_doc_scene_redo(ez2_doc_scene *d);
const char *ez2_doc_scene_undo_label(const ez2_doc_scene *d);
const char *ez2_doc_scene_redo_label(const ez2_doc_scene *d);

/* ---- edits: bracket them with begin / end ---- */
/* the events sorted (section, then tick; stable) and section_count redone;
 * returns where event `follow` went, or -1 */
int  ez2_scene_sort(ez2_scr *s, int follow);
/* a record added; returns its index */
int  ez2_scene_add(ez2_scr *s, int section, unsigned tick, unsigned type, const char *name);
int  ez2_scene_remove(ez2_scr *s, int i);
/* moved to another tick and / or section; returns its new index */
int  ez2_scene_move(ez2_scr *s, int i, int section, unsigned tick);
int  ez2_scr_equal(const ez2_scr *a, const ez2_scr *b);

/* ---- saving: <theme>/<game path>.json, .bak rotation, read back; the
 * theme's binary rewritten too when it has one; Export the .scr ---- */
int  ez2_doc_scene_save(ez2_doc_scene *d, const char *theme, char *msg, size_t n);
int  ez2_doc_scene_export(ez2_doc_scene *d, const char *theme, char *msg, size_t n);

/* the file a record's clip is read from - beside the scene, then the game's
 * at the same place (scene/bga.c) - 0 when nowhere */
int  ez2_doc_scene_clip_file(const ez2_doc_scene *d, const char *record_name, char *out, size_t n);
/* the .str clips in the scene's folder (the game's and the theme's) */
int  ez2_doc_scene_folder(const ez2_doc_scene *d, const char *root, const char *theme,
                          char (*names)[128], int max);

#ifdef __cplusplus
}
#endif

#endif
