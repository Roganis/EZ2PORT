/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
/*
 * The per-player option block a card carries.
 *
 * The game resets all of it on every credit, which is the reason the card
 * exists: these are the settings that should survive between sessions.
 *
 * Two things are deliberately modelled rather than assumed:
 *
 *   - Some options have gaps in their valid range (panel effect uses 0..3
 *     then 9..10). The stored value
 *     is the game's own code, not a dense index, so a descriptor maps
 *     between the two rather than pretending the range is contiguous.
 *
 *   - Auto-assist means different things in different mode families, with
 *     different labels for the same stored integer. The label set is chosen
 *     at runtime; see gameopts_set_family().
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OPT_NOTE_ARRANGE = 0,
    OPT_NOTE_SKIN,
    OPT_FADER,
    OPT_BGA,
    OPT_PANEL_EFFECT,
    OPT_AUTO_ASSIST,
    OPT_SWITCH,
    OPT_DIMENSION,
    OPT_AUTOPLAY,
    OPT_FIX_TARGETBAR,
    OPT_CATCH_JUDGING,
    OPT_AUTO_SCRATCH_L,
    OPT_AUTO_SCRATCH_R,
    OPT_AUTO_PEDAL,
    OPT_COUNT
} game_opt_id_t;

/* The stored codes, one byte each — these are the game's values, not slot
 * indices. Kept as a plain array so it drops into an NVS blob unchanged. */
typedef struct {
    uint8_t v[OPT_COUNT];
} game_opts_t;

/* Which label set auto-assist uses. */
typedef enum {
    OPT_FAMILY_KEYS = 0,      /* 0 both OFF, 1 SCRATCH, 2 PEDAL, 3 SPEDAL */
    OPT_FAMILY_STREET,        /* 0 OFF, 1 LEFT, 2 RIGHT, 3 both          */
} game_opt_family_t;

void gameopts_defaults(game_opts_t *o);

/* Clamps every field to a value the descriptor actually knows, so a blob
 * from an older firmware cannot produce an out-of-range index. */
void gameopts_sanitise(game_opts_t *o);

const char *gameopts_label(game_opt_id_t id);   /* what the screen shows   */
const char *gameopts_key(game_opt_id_t id);     /* the KProfile key name   */

/* Options are addressed by *slot* in the UI (0..slot_count-1, always dense)
 * and by *code* in storage and on the wire (the game's own value). */
int         gameopts_slot_count(game_opt_id_t id);
const char *gameopts_slot_label(game_opt_id_t id, int slot);
uint8_t     gameopts_slot_code(game_opt_id_t id, int slot);
int         gameopts_code_slot(game_opt_id_t id, uint8_t code);

/* Label for a stored code, going through the slot map. */
const char *gameopts_value_label(game_opt_id_t id, uint8_t code);

/* Steps one option by +1/-1 slot, clamping at both ends. Returns the new
 * code. */
uint8_t gameopts_step(game_opts_t *o, game_opt_id_t id, int delta);

void              gameopts_set_family(game_opt_family_t f);
game_opt_family_t gameopts_family(void);

#ifdef __cplusplus
}
#endif
