/* The clip editor's keyframe model, over the engine's own key list
 * (EZ2EDIT-ROADMAP.md P4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * THE FILE'S MODEL IS THE PLAYER'S (ez2/strplay.h): a layer's keys are
 * POSES (frametype 0), each copied into the row's accumulator at its frame,
 * and DELTAS (anything else), each ADDED to it every frame until the next
 * key starts. A pose followed by a delta at the same frame is a PAIR - a
 * pose that moves. An editor shows poses and says how each one moves:
 *
 *   NONE     no delta paired with it: the pose holds by being re-copied
 *   HOLD     a paired delta that is zero in every tweened channel
 *   LINEAR   a paired delta that reaches the next pose on its frame:
 *            (next - this) / frames, channel by channel
 *   CUSTOM   anything else - a fade that stops short, a spin with no next
 *            pose, a delta the authoring tool wrote by hand
 *
 * The tweened channels are pos, quad, colour, rotation and uv0 (what the
 * reference editor tweens). uv1 - the second texture stage's rect - and a
 * delta's cell animation are the delta's own and nothing here rewrites them.
 *
 * WHAT THIS NEVER DOES: re-derive a delta the edit did not touch. The
 * browser editor's Save re-derived every tweened delta, gave every lone
 * pose a zero delta and moved unpaired keys to the end of the list - each
 * of which can change what the engine plays (a lone LAST pose is what
 * retires a row; see tests/test_tween.c for what it did to the library).
 * Here an edit re-derives only the LINEAR poses whose segment it changed,
 * and leaves every other key's bytes alone.
 *
 * Every function keeps the list in the order the player needs: sorted by
 * frame, a pose before its paired delta. Key indices are into
 * layer->keys; a "pose" argument is the index of a frametype-0 key.
 */
#ifndef EZ2EDIT_TWEEN_H
#define EZ2EDIT_TWEEN_H

#include "../../../ez2/str.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ez2_tween_kind {
    EZ2_TWEEN_NONE = 0,
    EZ2_TWEEN_HOLD,
    EZ2_TWEEN_LINEAR,
    EZ2_TWEEN_CUSTOM
} ez2_tween_kind;

/* ---- reading --------------------------------------------------------- */

int ez2_tween_is_pose(const ez2_str_layer *L, int i);
/* the delta paired with pose `i` (the next key, a delta at its frame), or -1 */
int ez2_tween_delta_of(const ez2_str_layer *L, int pose);
/* the next / previous pose after / before key `i`, or -1 */
int ez2_tween_next_pose(const ez2_str_layer *L, int i);
int ez2_tween_prev_pose(const ez2_str_layer *L, int i);
/* the pose at exactly `frame`, or -1 */
int ez2_tween_pose_at(const ez2_str_layer *L, int frame);
/* the last pose at or before `frame` - the one whose segment `frame` is
 * in - else the first pose, else -1 (clip.html activeKf) */
int ez2_tween_active(const ez2_str_layer *L, int frame);
int ez2_tween_pose_count(const ez2_str_layer *L);

ez2_tween_kind ez2_tween_kind_of(const ez2_str_layer *L, int pose);

/* What layer `layer` of `s` holds after frame `frame` has been played -
 * the row's accumulator, which is what a pose placed there must carry for
 * playback to go on unchanged. 0 when the row does not draw at that frame. */
int ez2_tween_sample(const ez2_str *s, int layer, int frame, ez2_str_key *out);

/* ---- editing --------------------------------------------------------- */

/* Make pose `pose` LINEAR toward the next pose, adding a delta if it has
 * none (cell animation still). 0 when there is no next pose. */
int ez2_tween_set_linear(ez2_str_layer *L, int pose);
/* Zero its delta's tweened channels (a HOLD); a pose with no delta is left
 * as it is - it already holds. */
int ez2_tween_set_hold(ez2_str_layer *L, int pose);
/* The delta paired with `pose`, a zero one (a HOLD, cell still) added when
 * it has none - for an edit that needs one, a cell animation. The index of
 * the delta, or -1. */
int ez2_tween_ensure_delta(ez2_str_layer *L, int pose);

/* A new pose at `frame` carrying exactly what the layer shows there, and a
 * copy of the delta in force, so playback does not change (a ping-pong
 * cell, anim type 5, restarts its fold there - the one exception). An
 * existing pose at `frame` is returned as it is. Before the layer's first
 * pose the new one copies the first; with no pose at all it is `fresh`
 * (or a centred white square when that is 0). Returns the new pose's index,
 * or -1 out of memory. */
int ez2_tween_add_pose(ez2_str *s, int layer, int frame, const ez2_str_key *fresh);
/* Remove pose `pose` and its delta; a LINEAR pose before it is re-derived
 * toward the pose that now follows. 0 for a key that is not a pose. */
int ez2_tween_remove_pose(ez2_str_layer *L, int pose);
/* Move pose `pose` (and its delta) to `frame`. The LINEAR poses whose
 * segments change - it, the one before it where it was, the one before it
 * where it lands - are re-derived. Returns its new index, or -1 when
 * another pose is at `frame` already. */
int ez2_tween_move_pose(ez2_str_layer *L, int pose, int frame);
/* Ease the segment from `pose` to the next pose: `pieces` LINEAR pieces on
 * an ease-in-out curve (the format tweens linearly per frame). Poses are
 * not added on frames that already have one. Returns the number added, -1
 * when there is no next pose. Rounds positions, corners, colour and angle
 * to whole units as the browser editor did. */
int ez2_tween_ease(ez2_str_layer *L, int pose, int pieces);

/* AN EDIT OF A POSE'S VALUES (its position, corners, colour, angle, uv):
 * begin notes which of it and the pose before it are LINEAR, end
 * re-derives exactly those - their segments end at the changed pose. End
 * may be called on every step of a drag; the record is by frame, so it
 * holds while other keys are inserted or removed. */
typedef struct ez2_tween_edit {
    int self_frame, prev_frame;         /* -1 when not LINEAR before the edit */
} ez2_tween_edit;
void ez2_tween_edit_begin(const ez2_str_layer *L, int pose, ez2_tween_edit *e);
void ez2_tween_edit_end(ez2_str_layer *L, const ez2_tween_edit *e);

#ifdef __cplusplus
}
#endif

#endif
