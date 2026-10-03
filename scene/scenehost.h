/* Scenes drawn by EZ2DEMOSCENE on the port's GL context (SCENE-RENDERER.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The host loads the optional ez2embed library (scene/ez2embed.h) the first
 * time a scene is asked for, from EZ2_EMBED_LIB or beside the executable.
 * No library, a library of another ABI, a scene that fails to open or a
 * render that fails: each is logged ONCE and the scene is simply not drawn,
 * so the caller's own drawing is the fallback. The port with no scene asked
 * for never loads anything.
 *
 * Presentation only: a scene reads the clock it is handed and draws. */
#ifndef EZ2_SCENE_SCENEHOST_H
#define EZ2_SCENE_SCENEHOST_H

#include "ez2embed.h"

typedef struct ez2_scene ez2_scene;

/* `spec` is a project file or a preset name; w x h is the render size.
 * 0 when there is no library or the scene does not open (logged). */
ez2_scene *ez2_scene_open(const char *spec, int w, int h);
/* The rate the scene's screen draws at, frames a second: its budget is half
 * a frame of it (open assumes the display's refresh - the play screen's;
 * the menus are paced to the game's 60 whatever the display). An
 * EZ2_SCENE_BUDGET_MS setting stays. */
void ez2_scene_set_rate(ez2_scene *s, double hz);
void       ez2_scene_close(ez2_scene *s);

/* Render at `clock` and draw the picture over the canvas rect x,y,w,h
 * (design space, like ezDrawTex). 0 once the scene has failed; the caller
 * then draws what it would have drawn without one. */
int  ez2_scene_draw(ez2_scene *s, const EzsClock *clock,
                    float x, float y, float w, float h);

/* The game this frame, for the next ez2_scene_draw: a value by EZS_SIG_*
 * id, a moment by EZS_HIT_* kind (`lane` -1 when it has none). A scene
 * that does not declare the channel ignores it. */
void ez2_scene_signal(ez2_scene *s, unsigned id, float value);
void ez2_scene_hit(ez2_scene *s, unsigned kind, int lane, double song_ms);

/* This frame's play field, for the next ez2_scene_draw. Returns 0 when the
 * library is too old to take one (or the scene has failed): the caller
 * then keeps drawing its own notes. */
int  ez2_scene_field(ez2_scene *s, const EzsNote *notes, int n,
                     const EzsLane *lanes, int lanes_n);

/* What each lane is (EZS_LANE_*, roles[lane]), once a stage; and this
 * frame's measure lines, sent with the field. Ignored by an older
 * library. */
void ez2_scene_lane_roles(ez2_scene *s, const unsigned char *roles, int n);
void ez2_scene_measures(ez2_scene *s, const EzsMeasure *lines, int n);
/* Each note's beam, for the notes of the last ez2_scene_field in order. */
void ez2_scene_note_beams(ez2_scene *s, const EzsNoteBeam *beams, int n);

/* A note in `lane` was just judged `kind` (EZS_HIT_KOOL .. EZS_HIT_FAIL),
 * for the scene's judgement bursts. Ignored by an older library. */
void ez2_scene_note_judged(ez2_scene *s, int lane, unsigned kind);

/* A word from the game (EZS_TEXT_*), for `{title}` etc. in the scene's
 * text. Ignored by an older library. */
void ez2_scene_text(ez2_scene *s, unsigned id, const char *utf8);

/* A word by name (`{name}` in the scene's text): a screen's plates as
 * `text.<role>`, the inventory's words (SKIN-INVENTORY.md). The library
 * is told on every call; an older one ignores it. */
void ez2_scene_word(ez2_scene *s, const char *name, const char *utf8);

/* A picture for the scene's `slot` (SKIN-EDITOR-ROADMAP.md A3): the
 * texture's pixels copied on the GPU before the next draw. _wants says
 * whether the scene shows that slot at all (0 for an older library or a
 * recorder), so a screen feeds only what is used. */
struct EzTexture;
int  ez2_scene_wants_image(ez2_scene *s, const char *slot);
/* _image: a still picture (sent as pixels when the texture changes - any
 * GL format); _image_live: one that changes every frame (a movie's RGBA8
 * texture, copied on the GPU each call). */
void ez2_scene_image(ez2_scene *s, const char *slot, struct EzTexture *t);
void ez2_scene_image_live(ez2_scene *s, const char *slot, struct EzTexture *t);
/* The same from a bare GL_RGBA8 texture (a canvas target's), w x h. */
void ez2_scene_image_gl(ez2_scene *s, const char *slot, unsigned int gl, int w, int h);

/* THE WAY BETWEEN SCREENS: a game screen in a transition, for a scene
 * that is the theme's [scene.transition] - the screen's name, how much of
 * the scene's own picture (the gap) shows, 0..1 (below 0: none, the scene
 * draws as itself), and whether it is going out. Its picture is the slot
 * "screen" (ez2_scene_image_gl). Ignored by an older library: _has_ says
 * whether the loaded one takes it (0 before any library came up). */
void ez2_scene_transition(ez2_scene *s, const char *screen, float gap, int leaving);
/* The theme's pace for `screen`: seconds out, in, and the gap's hold (0 =
 * the game's own). 0 returned (all 0) for a library that has none. */
int  ez2_scene_transition_timing(ez2_scene *s, const char *screen, float *out_s, float *in_s,
                                 float *hold_s);
int  ez2_scene_has_transition_api(void);

/* A list's entries this frame (SKIN-EDITOR-ROADMAP.md A3) and an entry's
 * words; _wants_list says whether the scene draws the stream (always 1
 * while recording, so a run keeps its lists). */
int  ez2_scene_wants_list(ez2_scene *s, const char *stream);
void ez2_scene_list(ez2_scene *s, const char *stream, const EzsItem *items, int n);
void ez2_scene_item_word(ez2_scene *s, const char *stream, int i, const char *name,
                         const char *utf8);

/* RECORDING (SCENE-RENDERER.md step 5): from now on, write what this
 * scene is told - clock, values, hits, judged notes, words, the field - to
 * `path`, one JSON line per frame, for EZ2SKIN's editor to play back. The
 * file is the run's: the first scene starts it, every later one (another
 * screen) appends, its first line naming `screen`.
 * _open_recorder makes a scene with no library behind it, only for
 * recording: its draw writes the frame and returns 0, so the caller draws
 * its own as always. */
void       ez2_scene_record(ez2_scene *s, const char *path, const char *screen);
ez2_scene *ez2_scene_open_recorder(void);

/* Whether the scene library came up in this process: 1 it did, 0 it was
 * tried and is missing or refused, -1 not tried yet (no scene opened). */
int ez2_scene_library_state(void);

/* Milliseconds the last ez2_scene_draw spent in the library (for the
 * spike's measurements). EZ2_SCENE_TIMES=1 logs the mean every two seconds
 * with the scene's beat and tempo; =2 also waits for the GPU around each
 * render (glFinish), so the figure is the whole cost - a measuring mode,
 * never for play. The =1 line also counts the hits sent (KOOL/COOL/GOOD/
 * MISS/FAIL) and gives the last combo and gauge. */
double ez2_scene_last_ms(const ez2_scene *s);

#endif
