/* See playeropts.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "playeropts.h"

#include "noteorder.h"

void ez2_player_opts_defaults(ez2_player_opts *o)
{
    if (!o)
        return;
    /* Every one of these is what PlayOpts held before this struct existed.
     * They are not chosen here; they are transcribed, so that a player who
     * touches nothing gets the run the port has always given. */
    o->speed_index    = -1;          /* the mode's default */
    o->speed_pct      = -1;          /* the mode's default */
    o->order          = EZ2_OPT_NONE;
    o->order_seed     = 0;
    o->order_seed_set = 0;
    o->note_style     = 0;           /* the default NoteAniTexture */
    o->black          = 0;
}

int ez2_player_opts_equal(const ez2_player_opts *a, const ez2_player_opts *b)
{
    if (a == b)
        return 1;
    if (!a || !b)
        return 0;

    /* Field by field rather than memcmp: a struct compared by its bytes is a
     * comparison that goes wrong the day someone adds a member and the
     * padding between them stops being zero. This has to be RIGHT, because
     * saying "equal" wrongly means one player silently plays on the other's
     * settings. */
    if (a->speed_index != b->speed_index) return 0;
    if (a->speed_pct   != b->speed_pct)   return 0;
    if (a->order       != b->order)       return 0;
    if (a->note_style  != b->note_style)  return 0;
    if (a->black       != b->black)       return 0;

    /* THE SEED ONLY MATTERS WHEN AN ORDER ACTUALLY SHUFFLES. With the option
     * off, one side having a seed and the other not is a difference that
     * changes nothing - and treating it as one would load a second skin and
     * split the scroll for no reason on the commonest two-player run there
     * is. */
    if (a->order != EZ2_OPT_NONE) {
        if (a->order_seed_set != b->order_seed_set) return 0;
        if (a->order_seed_set && a->order_seed != b->order_seed) return 0;
    }
    return 1;
}
