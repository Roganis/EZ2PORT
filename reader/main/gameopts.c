/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
#include "gameopts.h"

#include <stddef.h>

/* The values each option has, with the names the game's own menus give them. */

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const char *const on_off[]      = { "OFF", "ON" };

static const char *const arrange[]     = { "OFF", "RANDOM", "SRANDOM", "PS",
                                           "FR", "MRANDOM", "HRANDOM", "MIRROR",
                                           "MIRROR A", "KEY", "SP" };

static const char *const skin[]        = { "SKIN 00", "SKIN 01", "SKIN 02",
                                           "SKIN 03", "SKIN 04", "SKIN 05",
                                           "SKIN 06", "SKIN 07", "SKIN 08",
                                           "SKIN 09", "SKIN 10", "SKIN 11" };

static const char *const fader[]       = { "OFF", "FADE OUT", "FADE IN", "BLINK" };

static const char *const bga[]         = { "BG ON", "BLACK", "BG OFF" };

/* The game has nothing at 4..8. */
static const char *const panel[]       = { "REVERSE OFF", "REVERSE ON", "4D",
                                           "5D", "SCAN OFF", "SCAN ON" };
static const uint8_t     panel_codes[] = { 0, 1, 2, 3, 9, 10 };

static const char *const assist_keys[]   = { "OFF", "SCRATCH", "PEDAL", "SPEDAL" };
static const char *const assist_street[] = { "OFF", "LEFT", "RIGHT", "BOTH" };

static const char *const dimension[]   = { "4D OFF", "4D ON", "5D ON" };

typedef struct {
    const char        *label;
    const char        *key;
    const char *const *values;
    int                count;
    const uint8_t     *codes;      /* NULL when code == slot */
    uint8_t            def;        /* default code */
} opt_desc_t;

/* Order here is the order the option wheel shows them: the ones a player
 * changes every session first, the set-once machine assists last. */
static const opt_desc_t DESC[OPT_COUNT] = {
    [OPT_NOTE_ARRANGE]   = { "NOTE ARRANGE", "NoteArrange",  arrange,     ARRAY_LEN(arrange),   NULL,        0 },
    [OPT_NOTE_SKIN]      = { "NOTE SKIN",    "NoteSkin",     skin,        ARRAY_LEN(skin),      NULL,        0 },
    [OPT_FADER]          = { "FADER",        "Fader",        fader,       ARRAY_LEN(fader),     NULL,        0 },
    [OPT_BGA]            = { "BGA",          "BgaDisplay",   bga,         ARRAY_LEN(bga),       NULL,        0 },
    [OPT_PANEL_EFFECT]   = { "PANEL FX",     "PanelEffect",  panel,       ARRAY_LEN(panel),     panel_codes, 0 },
    [OPT_AUTO_ASSIST]    = { "AUTO ASSIST",  "AutoAssist",   assist_keys, ARRAY_LEN(assist_keys), NULL,      0 },
    [OPT_SWITCH]         = { "SWITCH",       "Switch",       on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_DIMENSION]      = { "DIMENSION",    "Dimension",    dimension,   ARRAY_LEN(dimension), NULL,        0 },
    [OPT_AUTOPLAY]       = { "AUTO PLAY",    "AutoPlay",     on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_FIX_TARGETBAR]  = { "FIX TARGETBAR","FixTargetBar", on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_CATCH_JUDGING]  = { "CATCH JUDGE",  "CatchJudging", on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_AUTO_SCRATCH_L] = { "AUTO SCR L",   "AutoScratchL", on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_AUTO_SCRATCH_R] = { "AUTO SCR R",   "AutoScratchR", on_off,      ARRAY_LEN(on_off),    NULL,        0 },
    [OPT_AUTO_PEDAL]     = { "AUTO PEDAL",   "AutoPedal",    on_off,      ARRAY_LEN(on_off),    NULL,        0 },
};

static game_opt_family_t s_family = OPT_FAMILY_KEYS;

static const opt_desc_t *desc(game_opt_id_t id)
{
    if (id < 0 || id >= OPT_COUNT) {
        return &DESC[0];
    }
    return &DESC[id];
}

/* Auto-assist is the one option whose labels depend on the mode family; the
 * stored code means something different in each. */
static const char *const *values_of(game_opt_id_t id)
{
    if (id == OPT_AUTO_ASSIST && s_family == OPT_FAMILY_STREET) {
        return assist_street;
    }
    return desc(id)->values;
}

void gameopts_defaults(game_opts_t *o)
{
    for (int i = 0; i < OPT_COUNT; i++) {
        o->v[i] = DESC[i].def;
    }
}

void gameopts_sanitise(game_opts_t *o)
{
    for (int i = 0; i < OPT_COUNT; i++) {
        if (gameopts_code_slot((game_opt_id_t)i, o->v[i]) < 0) {
            o->v[i] = DESC[i].def;
        }
    }
}

const char *gameopts_label(game_opt_id_t id) { return desc(id)->label; }
const char *gameopts_key(game_opt_id_t id)   { return desc(id)->key;   }
int gameopts_slot_count(game_opt_id_t id)    { return desc(id)->count; }

const char *gameopts_slot_label(game_opt_id_t id, int slot)
{
    const opt_desc_t *d = desc(id);
    if (slot < 0 || slot >= d->count) {
        return "?";
    }
    return values_of(id)[slot];
}

uint8_t gameopts_slot_code(game_opt_id_t id, int slot)
{
    const opt_desc_t *d = desc(id);
    if (slot < 0 || slot >= d->count) {
        return d->def;
    }
    return d->codes ? d->codes[slot] : (uint8_t)slot;
}

int gameopts_code_slot(game_opt_id_t id, uint8_t code)
{
    const opt_desc_t *d = desc(id);

    if (!d->codes) {
        return code < d->count ? (int)code : -1;
    }
    for (int i = 0; i < d->count; i++) {
        if (d->codes[i] == code) {
            return i;
        }
    }
    return -1;
}

const char *gameopts_value_label(game_opt_id_t id, uint8_t code)
{
    int slot = gameopts_code_slot(id, code);
    return slot < 0 ? "?" : gameopts_slot_label(id, slot);
}

uint8_t gameopts_step(game_opts_t *o, game_opt_id_t id, int delta)
{
    if (id < 0 || id >= OPT_COUNT) {
        return 0;
    }

    const opt_desc_t *d    = desc(id);
    int               slot = gameopts_code_slot(id, o->v[id]);

    if (slot < 0) {
        slot = 0;
    }
    slot += delta;
    if (slot < 0)         slot = 0;
    if (slot >= d->count) slot = d->count - 1;

    o->v[id] = gameopts_slot_code(id, slot);
    return o->v[id];
}

void gameopts_set_family(game_opt_family_t f) { s_family = f; }
game_opt_family_t gameopts_family(void)       { return s_family; }
