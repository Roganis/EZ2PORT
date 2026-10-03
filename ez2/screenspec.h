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
 *     (a quoted block of the reconstruction is left out of this copy)
 *
 * THE SCREENS THAT STAY IN C USE THE SAME FILE BY ROLE. The title and the
 * mode select are credits, seats, timers and a wheel - logic a theme may not
 * own (decisions 1 and 7) - so their manifests (title.ini, modeselect.ini)
 * carry no phases: only [clip.NAME] / [sound.NAME] / [texture.NAME] /
 * [movie.NAME] roles the code asks for by name, with their paths, cells and
 * positions, and the code keeps every rule. A path may hold a `%s` / `%d`
 * the code fills (a page's glow, a digit); a role the manifest lacks falls
 * back to the code's own path, so a tree without screens/ is unchanged.
 *
 * A THEME MAY CHANGE THE ART, NOT THE TIMING (MODDING.md section 5,
 * decisions 1 and 7). ez2_screenspec_overlay takes a theme's copy of the
 * manifest and applies the paths, cells and positions of roles the default
 * already has (a new [texture.NAME] is allowed - art and nothing else, and
 * a texture inside a clip has no default entry to overlay) - and nothing
 * else: a [phase.N] key, `credit`, `coins`, `loop`, `past_end` or a new
 * clip / sound role in a theme manifest is ignored and counted, so a
 * theme cannot make the port unfaithful by accident. Ticks are
 * the original's 60 Hz frames, paced by the frame pacer. */
#ifndef EZ2_SCREENSPEC_H
#define EZ2_SCREENSPEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sized for the song select's role table (screens/select.ini), where a role
 * is a game path. A spec is ~180 KB: hold it on the heap, never on the stack
 * (screens.c's screen_spec_reload). */
#define EZ2_SCREEN_CLIPS    64
#define EZ2_SCREEN_SOUNDS   24
#define EZ2_SCREEN_TEXTURES 96
#define EZ2_SCREEN_MOVIES   4
/* scenes: play.ini names one per mode and seats (skin.<mode>, skin.<mode>.2p
 * for every mode, skin, skin.2p) - a theme skinning them all needs ~30 */
#define EZ2_SCREEN_SCENES   40
#define EZ2_SCREEN_TEXTS    16
#define EZ2_SCREEN_TEXT_LEN 160
#define EZ2_SCREEN_PHASES   4
#define EZ2_SCREEN_VARIANTS 4
#define EZ2_SCREEN_CELLS    4
#define EZ2_SCREEN_PATH     224
#define EZ2_SCREEN_ROLE     128
#define EZ2_SCREEN_DATA     768

typedef struct ez2_screen_variant {
    char family[16];                    /* "" = the default */
    char path[EZ2_SCREEN_PATH];
} ez2_screen_variant;

/* A ROLE'S WIDESCREEN ANCHOR (MODDING.md decision 9, WIDESCREEN.md
 * section 4): `anchor = left | center | right | cover` on a clip or texture
 * role, a theme's to set. The values are the platform's EZ_ANCHOR_* + 1, so
 * 0 means "the code's own". `canvas` is not offered: it is for full-screen
 * fills, and art under it would leave the design grid. */
enum {
    EZ2_SCREEN_ANCHOR_NONE   = 0,
    EZ2_SCREEN_ANCHOR_LEFT   = 1,
    EZ2_SCREEN_ANCHOR_CENTER = 2,
    EZ2_SCREEN_ANCHOR_RIGHT  = 3,
    EZ2_SCREEN_ANCHOR_COVER  = 5
};

typedef struct ez2_screen_clip {
    char  role[EZ2_SCREEN_ROLE];
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    struct { int layer; char path[EZ2_SCREEN_PATH]; } cell[EZ2_SCREEN_CELLS];
    int   ncell;
    float x, y;
    int   has_xy;                       /* the manifest set a position */
    int   anchor;                       /* EZ2_SCREEN_ANCHOR_*, 0 = the code's */
    int   hold;                         /* past_end = hold */
    char  data[EZ2_SCREEN_DATA];        /* the inventory: see "data" below */
    int   order;                        /* where the manifest lists it: the draw order */
} ez2_screen_clip;

typedef struct ez2_screen_sound {
    char  role[EZ2_SCREEN_ROLE];
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    int   loop;
    char  data[EZ2_SCREEN_DATA];
    int   order;                        /* where the manifest lists it: the draw order */
} ez2_screen_sound;

typedef struct ez2_screen_texture {
    char  role[EZ2_SCREEN_ROLE];
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    float x, y;
    int   has_xy;                       /* the manifest set a position */
    int   anchor;                       /* EZ2_SCREEN_ANCHOR_*, 0 = the code's */
    char  data[EZ2_SCREEN_DATA];
    int   order;                        /* where the manifest lists it: the draw order */
} ez2_screen_texture;

typedef struct ez2_screen_movie {
    char  role[EZ2_SCREEN_ROLE];
    ez2_screen_variant path[EZ2_SCREEN_VARIANTS];
    int   npath;
    char  data[EZ2_SCREEN_DATA];
    int   order;                        /* where the manifest lists it: the draw order */
} ez2_screen_movie;

/* THE INVENTORY (SKIN-EDITOR-ROADMAP.md A2): `data = ...` on a role says
 * what drives it - the game's state a skin gets as a channel, a word or a
 * stream (their names are EZ2SKIN's crates/ez_game vocabulary, the ids
 * scene/ez2embed.h's). Every role of a shipped manifest carries one; the
 * port's own key, so a theme's overlay may not set it. The skin importer
 * (tools/ez2play/skinexport.c) reads it to link each imported layer.
 * Terms, separated by `,` (a `;` starts the line's comment):
 *
 * A CHANNEL is a vocabulary name, spaces and all ("Credit enough"); where
 * more arguments follow it, a `:` ends it ("per Menu page: A B").
 *
 *   loop                  plays round from the screen's start
 *   once [CHANNEL]        once from the start, or from each hit / change
 *   hold [CHANNEL]        the same, then its last frame stays
 *   when CHANNEL [is|not|atleast|below N]   shown only while it holds
 *   when !CHANNEL         shown only while it is 0
 *   backdrop              covers the wide screen (the COVER anchor)
 *   at X Y                the code's position for a texture (design px)
 *   size W H              the code's size for it (design px)
 *   spacing S             digits: from one glyph to the next (design px)
 *   blend SRC DST         the code's D3DBLEND pair for a texture
 *   color AARRGGBB        the code's colour word for a texture
 *   digits CHANNEL[: W [zero]]  a %d glyph family showing the number
 *   cells CHANNEL [+N]    a clip's %02d cells take the channel's value (+N)
 *   digit L CHANNEL: P FROM  clip layer L's cell is digit P (0 = ones) of
 *                         the channel, from the %d texture role FROM
 *   per CHANNEL: V0 V1 ... a %s family: the Vk picture shown while the
 *                         channel is k
 *   pick CHANNEL: N AARRGGBB  the selected entry: in that colour while
 *                         the channel is N (the menu's highlight)
 *   fill RRGGBB           a movie's page clears to this under it (an
 *                         additive movie shows the colour it lands on)
 *   list STREAM: DX DY    drawn once per entry of a list (a song wheel),
 *                         stepped DX DY design px an entry from the
 *                         selection; with `gap B A`, `reach R`, `value K`
 *                         (the entry's number K a digits / sheet plate
 *                         shows), `place x|y K` (placed by the entry's own
 *                         number K: the host's layout), `shade K` (dimmed
 *                         by it, 0..255)
 *   picture               a list entry's own picture (its slot)
 *   slot NAME             a picture the port hands over (`disc`)
 *   sheet N               a %d family as one sheet of N frames (a still
 *                         frame, `frame CHANNEL [+N]` or the entry's value)
 *   glyphs CHARS          a %d family as a glyph font for CHARS (\x3b and
 *                         \x2c spell ; and ,), drawing `words TEXT` or a
 *                         number (`field W [zero]`)
 *   move x|y CHANNEL: B A placed at B + A x the channel (a cursor)
 *   arg VALUE             a %s role's member the import takes
 *   layer N               the draw order (a C screen's manifest is sorted
 *                         by path); `|` separates a role's layers
 *   on HIT                a sound: played on each of the channel's hits
 *   phase                 a clip screen's: its [phase.N]s play it
 *   none                  drawn by nothing (the role feeds another)
 *   code                  the code draws it in a way the terms do not
 *                         say yet: the importer places it statically
 *
 * A text plate's words reach a skin as the word `text.<role>` (with no
 * data key needed). */

/* A SCENE (SCENE-RENDERER.md step 4): an EZ2SKIN project drawn by the scene
 * renderer, e.g. [scene.background] behind a screen. Unlike the other
 * roles a theme's overlay may ADD one - a scene is new art the original
 * never had, so there is no port role to replace. `path` is relative to
 * `base`, the folder holding the manifest's `screens/` directory (a
 * theme's root, or the port's own folder), unless it is absolute. */
typedef struct ez2_screen_scene {
    char  role[EZ2_SCREEN_ROLE];
    char  path[EZ2_SCREEN_PATH];
    char  base[256];
} ez2_screen_scene;

typedef struct ez2_screen_text {
    char  role[EZ2_SCREEN_ROLE];
    char  key[64];                      /* the strings file's key, or "" */
    char  text[EZ2_SCREEN_TEXT_LEN];    /* the literal, or "" */
    float x, y, size;
    int   align;                        /* 0 left, 1 center, 2 right */
    unsigned color;
    int   phase;                        /* 1-based; 0 = every phase */
    char  data[EZ2_SCREEN_DATA];
    int   order;                        /* where the manifest lists it: the draw order */
} ez2_screen_text;

enum { EZ2_SCREEN_PRESS_NONE = 0, EZ2_SCREEN_PRESS_START, EZ2_SCREEN_PRESS_PLAYKEY, EZ2_SCREEN_PRESS_ANY };

typedef struct ez2_screen_phase {
    char clip[EZ2_SCREEN_ROLE];         /* a clip role, "" = none */
    char sound[EZ2_SCREEN_ROLE];        /* a sound role, started with the phase */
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
    ez2_screen_texture texture[EZ2_SCREEN_TEXTURES];
    int  ntexture;
    ez2_screen_movie movie[EZ2_SCREEN_MOVIES];
    int  nmovie;
    ez2_screen_scene scene[EZ2_SCREEN_SCENES];
    int  nscene;
    ez2_screen_text text[EZ2_SCREEN_TEXTS];
    int  ntext;
    ez2_screen_phase phase[EZ2_SCREEN_PHASES];
    int  nphase;
    /* what an overlay refused, for the log: count of ignored timing keys */
    int  refused;
    /* the colour the screen clears to before it draws (RRGGBB; the
     * inventory's, for a skin's base - 0 = black) */
    unsigned clear;
    /* roles made so far, across the kinds (each role's `order`) */
    int  nroles;
} ez2_screen_spec;

/* Parse a manifest. Returns 1, or 0 when the file is missing or names
 * nothing at all (a `[screen] name` alone counts: play.ini, whose only
 * content is what a theme adds to it). A runner checks `nphase` itself: a
 * role manifest for a C screen has none. */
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

/* THE FOUR SCREENS THAT STAY IN C (song select, result, ranking / name
 * entry, test menu) key their roles BY THE GAME PATH THE CODE ASKS FOR -
 * `[texture.system/songselect/vf/o_scrollcusor.bmp]` - generated from the
 * code's own literals, so the manifest is a complete table of what the
 * screen draws and a theme's copy re-points any entry. A path role compares
 * ignoring case and with `\\` and `/` equal; a `%s` / `%d` in it is part of
 * the role (the code fills it). ez2_screen_any_ref answers the path for a
 * literal whatever its kind, or 0 when the manifest has no such role. */
const char *ez2_screen_any_ref(const ez2_screen_spec *s, const char *literal);

/* THE OFFSET A PATH-KEYED ROLE GIVES AN ASSET. `path` is what was opened -
 * the game-relative literal or the resolved file, either way ending in the
 * game path - and a clip or texture role whose pattern matches its tail
 * (`%s` any component, `%d` / `%02d` digits, case and separators free)
 * and that set x / y answers them. 0 when none does. This is how the four
 * C screens honour a theme's positions without a role name at each draw. */
int ez2_screen_role_offset(const ez2_screen_spec *s, const char *path,
                           float *x, float *y);

/* The anchor a path-keyed role gives an asset, by the path's tail as for
 * the offset; 0 when none sets one. */
int ez2_screen_role_anchor(const ez2_screen_spec *s, const char *path);

/* A role's entry, or 0. Roles compare ignoring case, `\\` and `/` equal. */
const ez2_screen_clip    *ez2_screen_clip_get(const ez2_screen_spec *s, const char *role);
const ez2_screen_sound   *ez2_screen_sound_get(const ez2_screen_spec *s, const char *role);
const ez2_screen_texture *ez2_screen_texture_get(const ez2_screen_spec *s, const char *role);
const ez2_screen_movie   *ez2_screen_movie_get(const ez2_screen_spec *s, const char *role);
const ez2_screen_text    *ez2_screen_text_get(const ez2_screen_spec *s, const char *role);
const ez2_screen_scene   *ez2_screen_scene_get(const ez2_screen_spec *s, const char *role);

/* A scene role's file on disk: `path` joined to its `base` (or as it is,
 * when absolute). 0 when the role is missing or has no path. */
int ez2_screen_scene_file(const ez2_screen_spec *s, const char *role, char *out, size_t n);

#ifdef __cplusplus
}
#endif
#endif
