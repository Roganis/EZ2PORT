/* The in-game option table - the forty words a player carries into a stage.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ---- what it is, and what it is NOT -------------------------------------
 *
 * GAMEPLAY-AUDIT.md finding 6 filed this as "the in-game option table is
 * unmodelled" and guessed at a panel the player opens mid-song. There is no
 * such panel. Read end to end, the table is:
 *
 *   - forty (a, b) int pairs at 0x1b2e8a8 (`g_table4184`), written by the
 *     song select's publish at the moment a song is confirmed
 *     (SongSelectDirector::update2 @0x446540, src/songselectupdate2.cpp
 *     :1226-1318, through `set_4184e0` @0x4184e0);
 *   - COPIED WHOLE into each player at the stage's start
 *     (PlayerSlot::beginStage @0x4305a0, `memcpy(me->opts, g_table4184,
 *     sizeof(me->opts))` into +0x474..+0x5b4) - and from then on the play
 *     screen reads its own copy, never the global;
 *   - switched further only by two things during the song: the speed keys
 *     9/10 (PlayerSlot::m42ee40 @0x42ee40, which set words 9/10 and, in
 *     CV2Mix, step the rung below), and a struck PUZZLE note
 *     (PlayerSlot::m42ebf0 @0x42ebf0, eight-period timers in
 *     Panel::m4298c0 @0x4298c0).
 *
 * So "building the panel" is building this table and its readers. The
 * choices themselves are made on the song select's option layer, which the
 * port already draws (ez2/selectopts.h).
 *
 * ---- the one address that is two things ----------------------------------
 *
 * Word 13's SECOND half, 0x1b2e8a8 + 13*8 + 4 = **0x1b2e914**, is the
 * effector's speed index `g_1b2e914` - the same int. The effector steps the
 * global during the song; the memcpy took a copy of it at the stage's start
 * into the player's +0x4e0, which is `slot->f4e0`: THE CV2 SCROLL RUNG that
 * Panel::update2 @0x429dd0 indexes `g_panelRateLadder` with. That is why the
 * two look independent in a listing (the effector never writes +0x4e0) and
 * yet start equal on every stage. ez2/speed.h's CORRECTED note is right that
 * they are separate counters, and this closes how they are seeded.
 *
 * ---- which words anything reads -----------------------------------------
 *
 * A reference sweep of +0x474..+0x5b4 across the decomp (2026-09-28):
 *
 *   0  FadeOut   Panel::m4270a0 @0x4270a0 - notes fade as they near the line
 *   1  FadeIn    the same - notes appear as they near the line
 *   2  Blink     the same - every note blinks on the beat
 *   4  SRANDOM   Panel::m42a630 @0x42a630 - the hold bar is drawn 24 game
 *                ticks short of its tail rather than 12
 *   6  4D        Panel::resetLanes @0x427680 - each lane's rate x 0.5..2.5
 *   7  5D        beginStage -> SlotOwner::randomizeHits @0x422a60 - each
 *                note's rate x 1.00..1.99
 *   9/10         the speed keys' latches (read back by the accessors)
 *   16 (0x10)    arms the PUZZLE pass (m42f080 @0x42f080) - see below
 *   21 (0x15)    arms the ROTATE-note pass (m42f1a0 @0x42f1a0) - see below
 *   24 (0x18)    the grey lane cover (Panel::m427750 @0x427750)
 *
 * and word 13's b half as the rung. The arrangement options (3, 4, 5, 0x16,
 * 0x17, 0x19, 0x1a, 0x1d, 0x1f) act once, at the stage's start, through the
 * director - the port already has every one of them as ez2/noteorder.h's
 * `order`, and this table only records that they are up.
 *
 * ---- what is deliberately not wired --------------------------------------
 *
 * PUZZLE and ROTATE notes (words 0x10 / 0x15). The publish sets 0x10 from
 * `g_37dcec0` and clears 0x15 unconditionally; and `g_37dcec0` has exactly
 * TWO references in the whole image (a scan for its address, 2026-09-28):
 * the credit reset that zeroes it and the publish that reads it. Nothing on
 * any select screen writes it. On the cabinet both passes are therefore
 * unreachable from a song select, and the port keeps them off. (The only
 * other writer of the global table is BattleMode::m41ca30 @0x41ca30's lamp
 * cycle, which lands after the copy the stage already took.)
 *
 * The grey lane cover (0x18) needs the fader counter at 4; every select
 * handler the port has read wraps that counter at 4, so it is unreachable
 * the same way and is not drawn.
 */
#ifndef EZ2_OPTWORD_H
#define EZ2_OPTWORD_H

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_OPTWORDS 40

/* The word numbers, named by the PuzzleNote texture rows that share them
 * (GAMEPLAY-AUDIT.md finding 31) and by the effect each arm applies. */
enum {
    EZ2_OW_FADE_OUT   = 0,
    EZ2_OW_FADE_IN    = 1,
    EZ2_OW_BLINK      = 2,
    EZ2_OW_RANDOM     = 3,
    EZ2_OW_SRANDOM    = 4,
    EZ2_OW_MRANDOM    = 5,
    EZ2_OW_4D         = 6,
    EZ2_OW_5D         = 7,
    EZ2_OW_BGA_8      = 8,     /* g_37dcec4 - rides the BGA counter */
    EZ2_OW_SPEED_UP   = 9,
    EZ2_OW_SPEED_DOWN = 10,
    EZ2_OW_RUNG       = 13,    /* its .b is the rung (0x1b2e914) */
    EZ2_OW_0F         = 0x0f,
    EZ2_OW_PUZZLE     = 0x10,
    EZ2_OW_BOMB       = 0x11,
    EZ2_OW_GAUGE_UP   = 0x12,
    EZ2_OW_SLOWER     = 0x13,
    EZ2_OW_FASTER     = 0x14,
    EZ2_OW_ROTATE     = 0x15,
    EZ2_OW_MIRROR     = 0x16,
    EZ2_OW_HRANDOM    = 0x17,
    EZ2_OW_COVER      = 0x18,
    EZ2_OW_KEY        = 0x19,
    EZ2_OW_SP         = 0x1a,
    EZ2_OW_PS         = 0x1d,
    EZ2_OW_1E         = 0x1e,
    EZ2_OW_MIRROR_A   = 0x1f,
    EZ2_OW_20         = 0x20,
    EZ2_OW_21         = 0x21
};

typedef struct ez2_optwords {
    int a[EZ2_OPTWORDS];   /* the switch */
    int b[EZ2_OPTWORDS];   /* the value - only word 13's is ever read */
} ez2_optwords;

/* The song select's counters the publish reads, by their globals. -1 is not
 * a value any of them takes; zero is "off" everywhere. */
typedef struct ez2_optword_select {
    int mode_index;   /* g_modeIndex, 0..12 (12 = CV2Mix)              */
    int fader;        /* g_37dcec8, 0..4 - FADE OUT / FADE IN / BLINK   */
    int order;        /* g_37dcecc, the arrangement value 0..10        */
    int panel;        /* g_37dcee4, 0..3 - REVERSE / 4D / 5D            */
    int bga;          /* g_37dcec4, which the BGA counter drives        */
    int cv2_speed;    /* g_37dcef8, CV2Mix's select dial 0..20          */
} ez2_optword_select;

/* The publish, update2 @0x446540's key-range block, in its order. Every word
 * the block does not name keeps what it had - the global table is one per
 * machine and carries between songs - so pass a table that was cleared once
 * per credit (the ctor's reset) and publish into it every stage.
 *
 * Returns the REVERSE flag the same block computes beside the table
 * (`g_1b2e588`, panel counter 1), which the game director turns into the
 * whole-screen vertical flip (`g_d36cb0`) rather than a word. */
int  ez2_optwords_publish(ez2_optwords *w, const ez2_optword_select *sel);

/* The rung the stage starts on: word 13's b, which is g_1b2e914 - 7 outside
 * CV2Mix, the select's dial inside it. */
int  ez2_optwords_rung(const ez2_optwords *w);

/* One press of speed key 9 (dir +1) or 10 (dir -1) on the PLAYER's rung,
 * m42ee40 @0x42ee40: up to 20, down to 0, in CV2Mix only (`g_1b2eb6c == 1`);
 * elsewhere the rung does not move. The effector's own index has other
 * clamps (StreetMix1st's 3, 11ambit's 2) and they are NOT this one's. */
int  ez2_rung_step(int rung, int dir, int cv2);

/* The note colour the fader words give, Panel::m4270a0 @0x4270a0: 0xffffffff
 * with none up; otherwise white with a computed alpha. `now` and `to` are
 * GAME ticks (the chart's own x4 - ez2/noteorder.h, FIDELITY-REVIEW C1),
 * `to` the note edge being drawn, `period` the beat in game ticks (Panel's
 * f2c). The alpha goes through `alpha << 24` exactly as the original's
 * helper does, so an out-of-range alpha wraps rather than clamps. */
unsigned int ez2_optwords_note_color(const ez2_optwords *w, unsigned int now,
                                     unsigned int to, unsigned int period);

/* How far short of its tail the hold bar is drawn, in game ticks:
 * m42a630's `width - offset - (slot->f494 != 0 ? 0x18 : 0xc)`. */
int  ez2_optwords_hold_debit(const ez2_optwords *w);

/* One lane's 4D factor, resetLanes' `(rand() % 1000) * 0.002f + 0.5f` -
 * one rand() per lane, in lane order. */
float ez2_optwords_lane_factor(void);

/* One note's 5D rate, randomizeHits' `(rand() % 100) * 0.01f + 1.0f` - one
 * rand() per note, in track order. */
float ez2_optwords_note_rate(void);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_OPTWORD_H */
