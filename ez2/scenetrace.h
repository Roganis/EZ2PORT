/* THE SCENE TRACER (MODDING.md 2.3): what each screen opens, draws, plays
 * and receives, as one JSON object per line.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The screens are code (one file per screen under tools/ez2play), and only
 * the running code
 * knows which clips a screen opens, where it draws them, which sounds it
 * plays and when it hands over. This sink records exactly that from the
 * choke points every screen already goes through - the clip player's open /
 * first draw / free, the sound loader and player, the video opener, the
 * input queue, the screen change and the frame start - so the record comes
 * from the code rather than from a document, and stays true as the code
 * moves. tools/scenetrace.py turns the stream into the per-screen tables and
 * the flow graph the screen manifests (2.4) are written from.
 *
 * EZ2_TRACE_SCENES=<file> turns it on (`-` for stderr). Every line carries
 * the screen it happened on and the frame since that screen began:
 *
 *     {"ev":"screen","name":"title","t":1006}
 *     {"ev":"clip_open","screen":"title","frame":0,"path":"system/title/...","layers":3,"frames":150,"fps":60}
 *     {"ev":"clip_draw","screen":"title","frame":1,"path":"...","dx":0,"dy":0}
 *     {"ev":"sound_play","screen":"title","frame":0,"path":"system/title/Title.wav","loop":1}
 *     {"ev":"input","screen":"title","frame":120,"channel":0,"down":1}
 *
 * Every event also carries `t`, the wall clock in milliseconds. Four events
 * are about time alone: `sound_go` (sounds held for the screen's first picture
 * are let go: ezSoundHold), `slow` (a frame that took more than 22 ms, with its
 * `ms`), `movie_first` (an HD movie's first picture, with the `ms` the draw
 * waited for it) and `movie_late` (the decoder was behind the draw).
 *
 * Paths are relative to the game root where they lie under it (a theme's
 * file reports the game path it stands in for), so a trace taken on one
 * machine reads on another. Nothing here is on when the variable is unset:
 * one integer test per hook. */
#ifndef EZ2_SCENETRACE_H
#define EZ2_SCENETRACE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Open the sink; "-" is stderr. Returns 1 when tracing is on afterwards. */
int  ez2_scenetrace_open(const char *path);
/* The wall clock `t` is read from, in ms (ezTimeMsF); without one it is the
 * processor time used, which a wait does not show in. */
void ez2_scenetrace_clock(double (*ms)(void));
int  ez2_scenetrace_on(void);
void ez2_scenetrace_close(void);

/* One present - the frame counter every event is stamped with. */
void ez2_scenetrace_frame(void);
/* A screen change: resets the frame counter and records the wall clock. */
void ez2_scenetrace_screen(const char *name);
/* The screen most recently announced - kept whether or not tracing is on,
 * for the inspector overlay. */
const char *ez2_scenetrace_current(void);

/* One event. `fields` is the rest of the JSON object, already formed
 * (`"path":"...","loop":1`), or null for none. */
void ez2_scenetrace_event(const char *ev, const char *fields);

/* Helpers for callers building `fields`: a JSON string with the quotes and
 * escapes, and a path made relative to the game root when it is under it. */
int  ez2_scenetrace_quote(const char *s, char *out, int n);
int  ez2_scenetrace_path(const char *path, char *out, int n);

#ifdef __cplusplus
}
#endif
#endif
