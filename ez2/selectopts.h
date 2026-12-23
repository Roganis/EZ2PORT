/* The song select's option layer - which FX key steps which counter.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * With the layer up (f_20c6bc >= 1) each mode's own select handler reads FX2,
 * FX3 and FX4 (getState 7, 8, 9) and switches on the page, g_37dced4. The
 * handlers do NOT agree: ScratchMix's (inputScratchMix @0x43ad10) puts the
 * fader on FX2, the arrangement on FX3 and its own SWITCH on FX4, and a
 * second page of 4D/5D, reverse and BGA - where input5KeyMix @0x43ff00 has
 * arrangement, note skin and nothing. The panel's three value cells follow
 * the same handler (its setCell block at the end).
 *
 * Pages are the port's: 1 is the handler's `default:` arm (g_37dced4 == 0),
 * 2 its `case 1:`. ScratchMix and EZ2Catch are read here arm by arm (EZ2Catch
 * has counters of its own - the catcher, its note skin, the turntable's
 * direction and a 4D flag of its own); the other modes
 * keep the layout the port already had (5KeyMix's, RubyMix's flat page and
 * the modes whose page one FX4 is the auto assist: 7Street, Street, Club,
 * Space and the four radio modes). */
#ifndef EZ2_SELECTOPTS_H
#define EZ2_SELECTOPTS_H

#include "mode.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ez2_optrow {
    EZ2_OPTROW_NONE = 0,   /* no arm / a fixed cell                        */
    EZ2_OPTROW_ORDER,      /* g_37dcecc - note arrangement, f_bfee8         */
    EZ2_OPTROW_SKIN,       /* g_37dcea4 - note skin, f_bfe9c                */
    EZ2_OPTROW_FADER,      /* g_37dcec8 - fader, f_bfed4                    */
    EZ2_OPTROW_PANEL,      /* g_37dcee4 - reverse / 4D / 5D, f_bfe5c        */
    EZ2_OPTROW_BGA,        /* g_37dced0 - BGA display, f_bff58              */
    EZ2_OPTROW_AUTO,       /* g_37dcee8 - auto assist                       */
    EZ2_OPTROW_SWITCH,     /* g_1b2e7d0 - ScratchMix's switch, f_bff18      */
    EZ2_OPTROW_DIM,        /* g_1b2ea18 - ScratchMix's 4D/5D, f_bff20       */
    EZ2_OPTROW_CATCHER,    /* g_37dceb0 - EZ2Catch's catcher, f_bfe18       */
    EZ2_OPTROW_CATCHSKIN,  /* g_37dceac - EZ2Catch's note skin, f_bfdf0     */
    EZ2_OPTROW_TURN,       /* g_37dceb4 - EZ2Catch's turntable reverse      */
    EZ2_OPTROW_CATCH4D,    /* g_1b2ef60 - EZ2Catch's 4D, f_bfe3c            */
    EZ2_OPTROW_COUNT
} ez2_optrow;

/* The counter key `fx` (2, 3 or 4) steps on page `page` (1 or 2). */
ez2_optrow ez2_select_fx_row(ez2_mode mode, int page, int fx);

/* The counter the panel's value cell `cell` (4, 5 or 6) shows on `page`;
 * EZ2_OPTROW_NONE is 5KeyMix's fixed EFFECTOR_AUTO_DISABLE on page one. */
ez2_optrow ez2_select_cell_row(ez2_mode mode, int page, int cell);

/* One press of the key on `row`: the counter's next value. The order ring is
 * the mode's own (ez2_order_option_next). */
int ez2_select_opt_next(ez2_mode mode, ez2_optrow row, int value);

/* THE AUTO ASSIST IN PLAY: whether a lane driven by the cabinet's key `key`
 * (0x0f/0x10 and 0x17/0x18 the turntables, 0x11 and 0x19 the pedals) is
 * played for the player at `assist` (g_37dcee8, 0..3). update2
 * @0x446540:1343-1395 turns the counter into three flags, m41fb20 @0x41fb20
 * asks them. 1 is both sides' turntable and 2 the pedals - save in SpaceMix
 * and 14RadioMix, one player's two hands, where 1 is the left turntable and
 * 2 the right. 3 is everything (SpaceMix leaves the pedals out). */
int ez2_auto_assist_key(ez2_mode mode, int assist, int key);

/* FX3's HOLD-REPEAT on page one (the note skin): `heldFor(8) >= 0x96 &&
 * g_37dcea4 != 7` counts f_bfdc0 toward a step every five ticks. Only nine
 * handlers carry it - 5Key, Street, 7Street, Club, Space and the four radio
 * modes - and it stops AT SKIN 7: from there on only a press steps. 1 when a
 * hold may count on this tick. */
int ez2_select_fx3_repeats(ez2_mode mode, int skin);

/* CV2Mix's per-tick rules, inputCV2Mix @0x441fa0's tail (0x442672..
 * 0x4426c8) - run on EVERY tick after the press arms, for the cursor song,
 * not only on a press: 11ambit's speed dial never sits below 2; sub-mode 8
 * has no note skin (forced 0); StreetMix1st (sub-mode 7) keeps only the
 * stops 0, 2, 6 and 10 (anything else is 0). `kind` is the sub-mode byte
 * (g_selectedKey), `ambit` whether the song is 11ambit. Returns 1 when
 * either counter changed. */
int ez2_cv2_opts_tick(int kind, int ambit, int *speed, int *note);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_SELECTOPTS_H */
