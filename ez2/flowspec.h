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
 *     after  = title           ; or before = ...; the points: title, mode,
 *                              ; select, play, result, ranking, gameover,
 *                              ; ending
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
 * The port's own screens/flow.ini ships empty of inserts; a theme's
 * screens/flow.ini ADDS to it and can remove nothing. */
#ifndef EZ2_FLOWSPEC_H
#define EZ2_FLOWSPEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_FLOW_MAX   16
#define EZ2_FLOW_WHENS 4

enum { EZ2_FLOW_BEFORE = 0, EZ2_FLOW_AFTER, EZ2_FLOW_OVERLAY };
enum { EZ2_FLOW_ONCE_NEVER = 0, EZ2_FLOW_ONCE_CREDIT, EZ2_FLOW_ONCE_PROCESS };

typedef struct ez2_flow_insert {
    char name[32];
    char screen[64];                    /* the manifest's name, no .ini */
    int  where;                         /* EZ2_FLOW_* */
    char point[16];                     /* title, mode, select, play, ... */
    char when[EZ2_FLOW_WHENS][32];
    int  nwhen;
    int  once;
    /* run-time: how many times it fired this process / this credit */
    int  fired_process, fired_credit;
} ez2_flow_insert;

typedef struct ez2_flow {
    ez2_flow_insert insert[EZ2_FLOW_MAX];
    int n;
} ez2_flow;

/* Parse a flow file's text INTO `flow`, appending (a theme's file adds to
 * the default's). Returns how many inserts were added. */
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
 * it; the caller bumps the fired counts when it runs it. */
int ez2_flow_applies(const ez2_flow_insert *ins, int where, const char *point,
                     const ez2_flow_ctx *ctx);
void ez2_flow_new_credit(ez2_flow *flow);  /* resets the per-credit counts */

#ifdef __cplusplus
}
#endif
#endif
