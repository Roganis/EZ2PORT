/* THE FLOW FILE (MODDING.md 2.5) - screens INSERTED between the game's own.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE FLOW ITSELF IS NOT IN THIS FILE. Which screen follows which - the
 * credit gate, the seat count, the mode's runner, game over on a death - is
 * the session machine (ez2/session.h) and the runners' code, byte-verified
 * against the original, and no file changes it (MODDING.md section 5,
 * decision 1). What this file holds is ADDITIVE: custom screens - manifests
 * of the runner's own vocabulary (ez2/screenspec.h) - inserted at named
 * points between the original's screens, and overlays drawn over the play
 * screen. The original's screens run unchanged around them; under faithful
 * mode no theme is read and nothing is inserted.
 *
 *     [insert.tutorial]
 *     screen = tutorial        ; screens/tutorial.ini
 *     after  = title           ; or before = ...; the points and their
 *                              ; sides are ez2_flow_points (below): after
 *                              ; title, before/after mode, select and play,
 *                              ; after result, before gameover and ending
 *     when   = solo, credited  ; every condition must hold (optional):
 *                              ; solo | duo | credited | freeplay |
 *                              ; first_stage | later_stage | mode:<name>
 *     once   = process         ; process | credit | never (the default:
 *                              ; every time the point is passed)
 *
 *     [overlay.hint]
 *     screen = lane_hint       ; drawn OVER the play screen, its first phase
 *     on     = play            ; only, until that phase's press or ticks
 *     when   = first_stage
 *
 * AND A THEME MAY SKIP A GAME SCREEN, OR PICK A VARIANT OF A STEP (the
 * owner, 2026-10-03: MODDING.md 5.2 R1-R3, SKIN-TREE-ROADMAP.md A, B).
 * Neither is a rule a theme writes: a skip removes one screen from the
 * runners' order and supplies what that screen would have decided, and a
 * variant picks one of the ways the port's C already plays a step.
 *
 *     [skip.no_mode_select]
 *     screen = mode            ; ez2_flow_skippable(): warning, warningshort,
 *                              ; mode, modeintro, interlude, eyecatch, result,
 *                              ; totalresult, ranking, name, gameover, ending
 *     mode   = 5KeyMix         ; the mode select's: required for `mode`
 *     name   = last            ; the name entry's: last (the name entered
 *                              ; earlier this credit, else no write) | none
 *     when   = solo            ; and `when` / `once` as an insert's
 *
 *     [select]                 ; a step's variant: [screen] key = value
 *     difficulty = none        ; page (the original) | none - a white key on
 *                              ; the wheel plays the wheel's tier at once
 *
 * Inserts at a skipped screen's point still run (before and after it).
 *
 * The port's own screens/flow.ini ships empty of inserts, skips and
 * variants; a theme's screens/flow.ini ADDS inserts and skips and can
 * remove nothing, and the theme read LAST sets a variant (flow.c reads the
 * highest-priority theme last). */
#ifndef EZ2_FLOWSPEC_H
#define EZ2_FLOWSPEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_FLOW_MAX      32
#define EZ2_FLOW_WHENS    4
#define EZ2_FLOW_VARIANTS 16

enum { EZ2_FLOW_BEFORE = 0, EZ2_FLOW_AFTER, EZ2_FLOW_OVERLAY, EZ2_FLOW_SKIP };
enum { EZ2_FLOW_ONCE_NEVER = 0, EZ2_FLOW_ONCE_CREDIT, EZ2_FLOW_ONCE_PROCESS };
enum { EZ2_FLOW_NAME_LAST = 0, EZ2_FLOW_NAME_NONE };

typedef struct ez2_flow_insert {
    char name[32];
    char screen[64];                    /* the manifest's name, no .ini */
    int  where;                         /* EZ2_FLOW_* */
    char point[16];                     /* title, mode, select, play, ...;
                                         * a skip's skipped screen */
    char mode[24];                      /* a skip of `mode`: the mode */
    int  name_rule;                     /* a skip of `name`: EZ2_FLOW_NAME_* */
    char when[EZ2_FLOW_WHENS][32];
    int  nwhen;
    int  once;
    /* run-time: how many times it fired this process / this credit */
    int  fired_process, fired_credit;
} ez2_flow_insert;

/* One `[screen] key = value` line: key is "screen.key" ("select.difficulty"). */
typedef struct ez2_flow_variant {
    char key[48];
    char value[24];
} ez2_flow_variant;

typedef struct ez2_flow {
    ez2_flow_insert insert[EZ2_FLOW_MAX];
    int n;
    ez2_flow_variant variant[EZ2_FLOW_VARIANTS];
    int nvariant;
} ez2_flow;

/* Parse a flow file's text INTO `flow`, appending (a theme's file adds to
 * the default's; a variant it names replaces the one read before). Returns
 * how many inserts, overlays, skips and variants were read. */
int ez2_flow_parse(const char *text, size_t n, ez2_flow *flow);
int ez2_flow_load(const char *path, ez2_flow *flow);

/* The conditions, as the caller knows them at a point. */
typedef struct ez2_flow_ctx {
    int solo;                           /* one player seated */
    int credited;                       /* coins in, or free play */
    int freeplay;
    int stage;                          /* 1-based; 0 = not in a session */
    const char *mode;                   /* the mode's canonical name, or 0 */
} ez2_flow_ctx;

/* 1 if `ins` applies at (where, point) under `ctx` and its `once` allows
 * it; the caller bumps the fired counts when it runs it. A skip applies at
 * (EZ2_FLOW_SKIP, the skipped screen) - and never when ez2_flow_check
 * refuses it. */
int ez2_flow_applies(const ez2_flow_insert *ins, int where, const char *point,
                     const ez2_flow_ctx *ctx);

/* THE GAME'S POINTS - every screen a credit can meet, in the order it meets
 * them, and what a flow file may do at each: insert before / after it,
 * overlay it, skip it (and what a skip must supply). main.c's call sites
 * name these and nothing else (flow.c says so if one does not), `ez2play
 * --list-points` prints the table, and EZ2SKIN's spine (ez_game::flow) is
 * checked against that print - so the three cannot drift apart.
 * (SKIN-TREE-ROADMAP.md C2.) */
enum {
    EZ2_FLOW_HOOK_BEFORE  = 1,
    EZ2_FLOW_HOOK_AFTER   = 2,
    EZ2_FLOW_HOOK_OVERLAY = 4,
    EZ2_FLOW_HOOK_SKIP    = 8
};

typedef struct ez2_flow_point {
    const char *name;
    unsigned    hooks;                  /* EZ2_FLOW_HOOK_* */
    const char *needs;                  /* what a skip supplies: "mode",
                                         * "name", or 0 */
} ez2_flow_point;

/* The table, and its length in *n. */
const ez2_flow_point *ez2_flow_points(int *n);
/* A point by name (case-insensitive), or 0. */
const ez2_flow_point *ez2_flow_point_find(const char *name);
/* One line per point, the table as `ez2play --list-points` prints it:
 *
 *     select hooks=before,after needs=- variants=difficulty:page|none
 *
 * `out` receives up to n bytes; returns the length it wanted. */
size_t ez2_flow_points_print(char *out, size_t n);

/* 1 for a screen a theme may skip (EZ2_FLOW_HOOK_SKIP in the table). The
 * title (the credit gate), the channel select, the song select, the play
 * and the test menu are never skipped. */
int ez2_flow_skippable(const char *point);

/* 0 when an entry or a variant is usable, else why not, in English for the
 * log: a skip of a screen that cannot be skipped, a mode select skipped
 * with no known mode, an unknown variant or value. */
const char *ez2_flow_check(const ez2_flow_insert *ins);
const char *ez2_flow_variant_check(const ez2_flow_variant *v);

/* The value a usable variant was given ("none"), or 0 when no file set
 * it - the original's way. `key` is "screen.key". */
const char *ez2_flow_variant_get(const ez2_flow *flow, const char *key);
void ez2_flow_new_credit(ez2_flow *flow);  /* resets the per-credit counts */

#ifdef __cplusplus
}
#endif
#endif
