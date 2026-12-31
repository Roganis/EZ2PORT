/* THE SONG SELECT'S TABS - which ones the strip has, in what order and how far apart.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * FULL is the original's strip: its 47 categories, a hundred units apart, two runs of
 * them passed over by the pager in RubyMix and 5KeyMix, and the port's own banks
 * (usercats.h) after them. A player's comes before those while it has what they
 * searched for on the card reader (songsearch.h).
 *
 * SHORT is the port's own (the owner, 2026-12-30), to make room for more banks: no LV1
 * to LV18+ and no ABC to OTH, nothing that is empty in this mode, and first a tab for
 * each player. A tab stands for a group of the song table (songdb.h); a player's are
 * numbered after those. */
#ifndef EZ2_SELECTTABS_H
#define EZ2_SELECTTABS_H

#include "mode.h"
#include "songdb.h"

#ifdef __cplusplus
extern "C" {
#endif

#define EZ2_TAB_PLAYER  EZ2_SONGDB_GROUPS           /* 1P's, and 2P's after it */
#define EZ2_TAB_CATS    (EZ2_SONGDB_GROUPS + 2)

#define EZ2_TAB_ROOM         35     /* the game's widest word */
#define EZ2_TAB_ROOM_PLAYER  62     /* at least, for a player's name */
#define EZ2_TAB_ROOM_MOST    220    /* a longer one is condensed */

typedef struct ez2_tabs {
    int   n;
    int   cat[EZ2_TAB_CATS];
    float at[EZ2_TAB_CATS];         /* its middle, in the strip's units */
    float ring;                     /* once round */
    int   room[EZ2_TAB_CATS];       /* how wide each one's word may be */
} ez2_tabs;

/* `shown[g]`: whether group g gets one. In FULL it is asked only of the port's own
 * banks, and may be the room its word wants (ez2_tab_room), as a
 * player's may. `players`: how many tabs of theirs, 0..2. */
void ez2_tabs_build(ez2_tabs *t, int is_short, int players, const int shown[EZ2_TAB_CATS]);

/* The room for a word `width` pixels wide, EZ2_TAB_ROOM to EZ2_TAB_ROOM_MOST. */
int ez2_tab_room(float width);
/* How wide the picture of one is, and where its middle: the game's 128 and 62
 * for as long as they do. */
int ez2_tab_picture(int room, int *mid);

/* What the plate of one of the game's 47 says (Sortimage\\category_01..47). */
const char *ez2_tab_word(int cat);

int   ez2_tabs_find(const ez2_tabs *t, int cat);    /* its place, or -1 */
float ez2_tabs_at(const ez2_tabs *t, int cat);      /* where the strip stands with it chosen; 0 without */
/* The pager's: the category after (dir > 0) or before `cat`. */
int   ez2_tabs_step(const ez2_tabs *t, ez2_mode m, int cat, int dir);

#ifdef __cplusplus
}
#endif

#endif
