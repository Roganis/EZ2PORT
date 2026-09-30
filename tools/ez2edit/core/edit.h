/* The clip editor's edits beyond one pose (EZ2EDIT-ROADMAP.md step 2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * Layers, and a key on the clipboard. Like core/tween.c they work in place
 * on the engine's own struct and leave every key they do not touch as it
 * was; the caller brackets each in ez2_cmd_begin / ez2_cmd_end.
 *
 * LAYER 0 IS THE CLEAR COLOUR, not a sprite (scene/bga.c): the engine fills
 * the screen with its colour. It stays first - nothing is moved in front of
 * it and it is never moved - but it can be edited like any row.
 */
#ifndef EZ2EDIT_EDIT_H
#define EZ2EDIT_EDIT_H

#include "../../../ez2/str.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An empty layer inserted at `at` (1..layer_count; clamped). Returns its
 * index, or -1. */
int ez2_edit_layer_add(ez2_str *s, int at);
/* A copy of layer L right after it. Returns the copy's index, or -1. */
int ez2_edit_layer_duplicate(ez2_str *s, int L);
/* Layer L gone (not layer 0). */
int ez2_edit_layer_delete(ez2_str *s, int L);
/* Layer `from` moved to position `to` - the draw order (neither may be 0). */
int ez2_edit_layer_move(ez2_str *s, int from, int to);

/* A texture name's index in layer L, appended when it is not there
 * (compared without case, as the game's file system does). */
int ez2_edit_texture_index(ez2_str *s, int L, const char *name);

/* THE CLIPBOARD FORM OF A KEY: a line `ez2edit-key linear=0|1`, then a
 * one-layer clip in the JSON edit form (ez2/clipjson.h) holding the pose,
 * its delta if it has one, and the texture it names - so a key pastes into
 * any layer of any clip, the texture found by name there. malloc'd;
 * 0 for a key that is not a pose. */
char *ez2_edit_copy_pose(const ez2_str *s, int L, int pose, int linear);
/* The clipboard's key at `frame` of layer L, replacing a pose there. A
 * LINEAR pose before it is re-derived toward it, and it is re-derived
 * toward its own next when it was copied LINEAR. Returns its index, or -1
 * for text that is not a copied key. */
int ez2_edit_paste_pose(ez2_str *s, int L, int frame, const char *text);

#ifdef __cplusplus
}
#endif

#endif
