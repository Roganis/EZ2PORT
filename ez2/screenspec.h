/* SCREEN MANIFESTS (MODDING.md 2.4) - a flavour screen as DATA: its clips,
 * sounds, and the phases that string them together.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The screens that are "a clip, a timer and a key" - the boot warning, the
 * attract cycle's short warning, the mode intro, the ranking's interlude,
 * GAME OVER and the ENDING - used to be six C functions that each opened
 * clips by literal path, counted frames and read START. Each is now one INI
 * under screens/ beside the executable, in the port's own .pvi / manifest.ini
 * style, and ONE runner (tools/ez2play/screens.c) plays whichever it is
 * handed. The vocabulary is deliberately small and is not a language:
 *
 *     [screen]
 *     name   = gameover        ; the screen name the oracle and the trace use
 *     credit = yes             ; the credit plate is drawn (per screen - it
 *                              ; is NOT universal, SCREEN-AUDIT.md)
 *     coins  = no              ; the screen takes coins (the short warning)
 *
 *     [clip.1]                 ; numbered from 1, drawn in that order
 *     path       = System\Gameover\gameover.str
 *     path.catch = System\EZ2Catch\Gameover\c_gameover.str   ; per family
 *     path.cv2   = System\cv2mix\Gameover\gameover.str        ; (cv2, catch,
 *                                                             ;  radio)
 *     cell.4     = system\modeselect\VF_ModeInOut\modetext%02d_m.bmp
 *                              ; a texture stored into layer 4, slot 0;
 *                              ; %02d is the mode's index + 1
 *     x = 0                    ; the draw offset
 *     y = 0
 *     past_end   = hold        ; hold = the last frame stays; dark = one-shot
 *
 *     [sound.1]
 *     path = system\gameover\gameover.wav   ; .wav asked, .ssf accepted
 *     loop = yes
 *
 *     [phase.1]                ; run in order; the last one's end leaves
 *     clip  = 1                ; the clip on screen (0 = none)
 *     sound = 1                ; started when the phase begins (0 = none)
 *     min   = 60               ; ticks before any end below is honoured
 *     end   = done             ; what ends the phase: done (the clip's
 *                              ; last frame), ticks N, coin - any, joined
 *                              ; with |, e.g. "done|coin"
 *     press = playkey          ; a press that ends it: none, start, playkey
 *     press_leaves = yes       ; that press leaves the SCREEN at once
 *     fade_at = 200            ; a fade-out that starts at this tick anyway
 *     fade  = 7                ; the fade's step per tick; a phase with a
 *                              ; fade and no fade_at fades when it ENDS
 *                              ; (the picture held under it), and the
 *                              ; fade's end leaves the screen
 *
 * A THEME MAY CHANGE THE ART, NOT THE TIMING (MODDING.md section 5,
 * decisions 1 and 7). ez2_screenspec_overlay takes a theme's copy of the
 * manifest and applies its [clip.N] paths, cells and offsets and its
 * [sound.N] paths - and nothing else: a [phase.N] key, `credit`, `coins` or
 * `loop` in a theme manifest is ignored and reported, so a theme cannot make
 * the port unfaithful by accident. Ticks are the original's 60 Hz frames,
 * paced by the frame pacer. */
#ifndef EZ2_SCREENSPEC_H
#define EZ2_SCREENSPEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_SCREEN_CLIPS    4
#define EZ2_SCREEN_SOUNDS   2
#define EZ2_SCREEN_PHASES   4
#define EZ2_SCREEN_VARIANTS 4
#define EZ2_SCREEN_CELLS    4
#define EZ2_SCREEN_PATH     256

typedef struct ez2_screen_variant {
    char family[16];                    /* "" = the default */
    char path[EZ2_SCREEN_PATH];
} ez2_screen_variant;

typedef struct ez2_screen_clip {
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    struct { int layer; char path[EZ2_SCREEN_PATH]; } cell[EZ2_SCREEN_CELLS];
    int   ncell;
    float x, y;
    int   hold;                         /* past_end = hold */
} ez2_screen_clip;

typedef struct ez2_screen_sound {
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    int   loop;
} ez2_screen_sound;

enum { EZ2_SCREEN_PRESS_NONE = 0, EZ2_SCREEN_PRESS_START, EZ2_SCREEN_PRESS_PLAYKEY };

typedef struct ez2_screen_phase {
    int clip;                           /* 1-based, 0 = none */
    int sound;                          /* 1-based, 0 = none */
    int min_ticks;
    int end_done, end_ticks, end_coin;
    int press;                          /* EZ2_SCREEN_PRESS_* */
    int press_leaves;
    int fade_at;
    int fade;
} ez2_screen_phase;

typedef struct ez2_screen_spec {
    char name[32];
    int  credit;
    int  coins;
    ez2_screen_clip  clip[EZ2_SCREEN_CLIPS];
    int  nclip;
    ez2_screen_sound sound[EZ2_SCREEN_SOUNDS];
    int  nsound;
    ez2_screen_phase phase[EZ2_SCREEN_PHASES];
    int  nphase;
    /* what an overlay refused, for the log: count of ignored timing keys */
    int  refused;
} ez2_screen_spec;

/* Parse a manifest. Returns 1, or 0 when the file is missing or has no
 * [phase.1]. */
int ez2_screenspec_load(const char *path, ez2_screen_spec *out);
/* Parse `text` (n bytes) instead of a file - the tests' way in. */
int ez2_screenspec_parse(const char *text, size_t n, ez2_screen_spec *out);

/* Apply a theme's manifest over `spec`: art keys only (see above). Returns
 * the number of keys applied; `spec->refused` counts the ones ignored. */
int ez2_screenspec_overlay(const char *path, ez2_screen_spec *spec);
int ez2_screenspec_overlay_text(const char *text, size_t n, ez2_screen_spec *spec);

/* The path for a family ("cv2", "catch", "radio" or ""), falling back to
 * the default; 0 when the clip has none. */
const char *ez2_screen_variant_path(const ez2_screen_variant *v, int n,
                                    const char *family);

#ifdef __cplusplus
}
#endif
#endif
