/* The port's OWN song-select banks, defined by a file the player can edit.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The game's 47 categories come out of `song.bin` (songdb.h) and are the
 * original's; nothing here touches them. What this module owns is the banks
 * the PORT adds after them - CUSTOM for bmson imports, DJM for converted
 * DJMAX Online songs, BM3 for beatmania III - which used to be three fixed
 * indices compiled into songdb.h, usersongs.c and select.c. A player who
 * wanted a fourth set, a different name on the strip, or the tabs in another
 * order had to rebuild the port.
 *
 * They now come from **`<songs root>/categories.ini`**, one `[section]` per
 * bank in the order they appear on the strip, after the game's 47:
 *
 *     [CUSTOM]
 *     Name = CUSTOM       ; the label drawn on the strip (default: the section)
 *     Show = always       ; always | nonempty (default) - whether an EMPTY
 *                         ; bank still gets a tab
 *     Art  = category_48.bmp   ; a Sortimage file to use instead of the label
 *
 * A song joins a bank by NAME - `song.ini`'s `[Song] Category = DJM` - which
 * is what the converters already write, so the file is optional: when it is
 * missing it is WRITTEN with the three the port has always had, and a
 * `Category` naming a bank the file does not define is APPENDED to it rather
 * than dropped. So dropping in a library with `Category = TECHNIKA` gives it
 * a tab, and the file then says so and can be reordered or renamed.
 *
 * A PACK, a folder of songs in the songs root, is a bank of its own name
 * (usersongs.h): it is appended the same way.
 *
 * A numeric `Category = 1..47` still selects one of the game's own banks, as
 * it always did.
 *
 * The strip index IS the group index (select.c), so a bank's position in this
 * file decides both. Reordering the sections reorders the tabs; the songs
 * follow their bank because they name it.
 */
#ifndef EZ2_USERCATS_H
#define EZ2_USERCATS_H

#ifdef __cplusplus
extern "C" {
#endif

/* How many banks the port can add after the game's 47. The group array is
 * sized for this (songdb.h), so it is the hard limit on the file. */
#define EZ2_USERCAT_MAX  48
#define EZ2_USERCAT_NAME 32

/* Read `<root>/categories.ini`, writing the default one if it is absent.
 * `ez2_usersongs_set_root` calls this; a null or empty root clears the banks.
 * Idempotent - a second call with the same root re-reads the file. */
void ez2_usercats_load(const char *root);

/* How many banks are defined (0 with no root). */
int ez2_usercats_count(void);

/* Bank `i`'s section name - what a song.ini's `Category` names - its strip
 * label, and the Sortimage leaf it asked for ("" for none). */
const char *ez2_usercats_name(int i);
const char *ez2_usercats_label(int i);
const char *ez2_usercats_art(int i);

/* 1 if bank `i` gets a tab even with no songs in this mode (`Show = always`).
 * CUSTOM is that by default: it is where a dropped-in bmson folder lands, so
 * it has to be reachable before anything is in it. */
int ez2_usercats_always(int i);

/* Bank index (0-based) for `name`, case-insensitively. Returns -1 when the
 * name is unknown AND could not be appended (no root, or the file is full).
 * A NEW name is appended to the file so it becomes editable. */
int ez2_usercats_find(const char *name);

/* The same for a pack's folder. One not in the file is appended with a `Name`
 * that has spaces for the folder's underscores. */
int ez2_usercats_pack(const char *folder);

/* The bank a song.ini with no `Category` joins - the first one, so the
 * shipped file puts it in CUSTOM. -1 when no bank is defined. */
int ez2_usercats_default(void);

#ifdef __cplusplus
}
#endif

#endif
