/* The PORT's own settings - the ones the cabinet never had.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ---- why this is not the game's EZ2AC.ini --------------------------------
 *
 * The obvious home for a widescreen switch was the operator's own
 * `EZ2AC.ini`, which really does carry a `Wide` key - the original reads it
 * four times and never uses the value (../WIDESCREEN.md part 1). That file is
 * the wrong place for it anyway:
 *
 *   - it is the GAME's file, encrypted with the game's own table, and a port
 *     setting written into it is a port setting written into someone's
 *     install. Editing it means a decrypt/edit/re-encrypt round trip, and a
 *     mistake there costs the operator their coin counters;
 *   - it is per-INSTALL, and these are per-MACHINE preferences - which
 *     display you are on, which audio path your box wants;
 *   - and the port already has a config directory of its own, with the key
 *     map in it (`keys.ini`, ez2/keyconf.h). Two files, one place.
 *
 * So: `$XDG_CONFIG_HOME/ez2port/settings.ini`, or
 * `~/.config/ez2port/settings.ini`. Plain text, never encrypted, and the game
 * tree is not touched.
 *
 * ---- the format ----------------------------------------------------------
 *
 *     [Port]
 *     Wide      = 1            ; 0 = 640x480, 1 = 854x480 16:9, 2 = big 4:3
 *     Fullscreen = on          ; off | on
 *     BGA       = cover        ; cover | native | backdrop
 *     UI        = bg           ; bg | center | cover
 *     Audio     = exclusive    ; shared | exclusive
 *     AudioDevice = hw:0,0     ; optional; empty means the backend picks
 *
 * INI with a `;` comment, because the key map is and a person editing one
 * should not meet two syntaxes. An unknown key is ignored rather than
 * refused: a file written by a newer build must still load in an older one.
 * Every value has a default, so a missing file is not an error - it is the
 * defaults, which are what the port did before any of this existed.
 *
 * Nothing here reaches the platform layer. The caller applies these; this
 * decides nothing and draws nothing, so it lives in ez2core and is testable
 * with no window.
 */
#ifndef EZ2_PORTCFG_H
#define EZ2_PORTCFG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The audio path. The cabinet had one sound card and no question to answer;
 * a PC has a mixer in the way, and taking the device outright is worth
 * ~2.9 ms of output latency (../LATENCY.md). It is a real trade - exclusive
 * means nothing else on the machine can make a sound - so it is a setting,
 * not a default. */
enum {
    EZ2_AUDIO_SHARED = 0,
    EZ2_AUDIO_EXCLUSIVE
};

#define EZ2_PORTCFG_DEV 64

typedef struct ez2_portcfg {
    int  wide;              /* 0 | 1 | 2, as ez2/layout.h reads it */
    int  fullscreen;        /* 0 = a window, 1 = the whole display */
    int  bga_mode;          /* EZ2_BGA_*  */
    int  ui_mode;           /* EZ2_UI_*   */
    int  audio;             /* EZ2_AUDIO_* */
    char audio_device[EZ2_PORTCFG_DEV];   /* "" = let the backend choose */
} ez2_portcfg;

/* What the port does with no settings file at all: a 4:3 window, cover, bg,
 * shared audio - every one of them what it did before any of this existed. */
void ez2_portcfg_defaults(ez2_portcfg *c);

/* $XDG_CONFIG_HOME/ez2port/settings.ini, else ~/.config/ez2port/settings.ini.
 * Returns 0 when neither variable is set, leaving `out` untouched. */
int  ez2_portcfg_path(char *out, size_t n);

/* Reads what is there over `c` - so seed it with the defaults first, and a
 * file naming only one key changes only that one. Returns 1 when the file was
 * read, 0 when it was not there (which is not an error). */
int  ez2_portcfg_load(const char *path, ez2_portcfg *c);

/* Writes the whole set, with the comments above it. Returns 1 on success.
 * The directory has to exist; the caller makes it (it already does for the
 * key map). */
int  ez2_portcfg_save(const char *path, const ez2_portcfg *c);

/* The text a value round-trips as, for the writer and for the test menu's
 * choice lists. Never null. */
const char *ez2_portcfg_onoff_name(int on);
const char *ez2_portcfg_bga_name(int bga_mode);
const char *ez2_portcfg_ui_name(int ui_mode);
const char *ez2_portcfg_audio_name(int audio);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_PORTCFG_H */
