/* What ONE player chose - the options that are theirs, not the machine's.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * ---- why this exists -----------------------------------------------------
 *
 * The play loop already has a per-player axis: `lane_player[lane]` says which
 * side owns a lane, and scoring has used it since duo existed - a hit goes to
 * `sc` or `sc2` by it. What has never been on that axis is the OPTIONS. The
 * note speed, the arrangement, the skin and the black panel were one each,
 * held in `PlayOpts` and in two file-scope globals (`g_scroll`, `g_skin`), so
 * a two-player credit ran both sides at whatever one of them picked.
 *
 * That is wrong on a cabinet in an obvious way - two people do not want the
 * same note speed - and it is the reason the card reader's own design has an
 * open question about it (`../cardreader/`, INTEGRATION-QUESTIONS #2: "if
 * these genuinely are scalars, two-card battle login cannot restore both
 * players' options"). Rather than answer that question about the ORIGINAL,
 * the port gives each player their own set.
 *
 * ---- this is an EXTENSION, and the fidelity rule that keeps it honest ----
 *
 * The original has one of each of these. The port is a reconstruction, so a
 * divergence needs a rule that makes it provably safe, and it is this:
 *
 *     WHEN BOTH PLAYERS' OPTIONS ARE EQUAL, THE PORT MUST BEHAVE EXACTLY AS
 *     IT DID WHEN THERE WAS ONLY ONE SET.
 *
 * `ez2_player_opts_equal` is what the play loop asks. When it says yes, one
 * skin is loaded and one scroll is computed, and every code path is the one
 * that ran before - so one-player runs and matched-options duo runs are
 * unchanged, and `play_autoplay`'s AUTOPLAY PERFECT still proves it. The
 * second skin and the second scroll exist only when the two sides actually
 * differ, which is also where the extra texture memory gets spent.
 *
 * ---- what is here, and what is deliberately not -------------------------
 *
 * Here: everything a player picks that changes what THEY see or how their
 * notes arrive. Not here: anything about the machine or the session - the
 * screen mode, the audio backend, the mode, the song, the tier. Those are one
 * per cabinet or one per credit, and putting them here would say they are
 * negotiable per side when they are not.
 */
#ifndef EZ2_PLAYEROPTS_H
#define EZ2_PLAYEROPTS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The two sides. `EZ2_PLAYERS` is the array bound everywhere; the game is a
 * two-player cabinet and always was. */
#define EZ2_PLAYERS 2

typedef struct ez2_player_opts {
    /* THE DIAL. `speed_index` is CV2Mix's own 0..20 step (ez2/speed.h);
     * `speed_pct` is the percentage every other mode uses. -1 in both means
     * "the mode's default", which is what a player who never touched it
     * gets. They are kept separate rather than resolved here because which
     * one applies is a property of the MODE, and this struct does not know
     * the mode. */
    int      speed_index;
    int      speed_pct;

    /* THE ARRANGEMENT, and the seed its shuffle draws from. A session plays
     * several charts and the option is the player's, not the chart's, so it
     * travels here. `order_seed_set` distinguishes "seed 0" from "no seed
     * given", which decides whether a run is repeatable. */
    int      order;
    unsigned order_seed;
    int      order_seed_set;

    /* WHAT THEIR LANE LOOKS LIKE. `note_style` is the NoteAniTexture index
     * (0 = the default); `black` selects the `_Black_` panel spelling. Both
     * feed ez2_skin_load_ex, which is why two players wanting different ones
     * costs a second skin. */
    int      note_style;
    int      black;
} ez2_player_opts;

/* What a player who has chosen nothing gets - and it must be exactly what the
 * port did before any of this existed. */
void ez2_player_opts_defaults(ez2_player_opts *o);

/* Are these two sets the same in every way that would make the field differ?
 *
 * THE PLAY LOOP BRANCHES ON THIS, so it is the whole fidelity guarantee: yes
 * means one skin, one scroll, and the code path that predates per-player
 * options. It compares every field that reaches the field or the arithmetic,
 * INCLUDING the seed - two sides shuffled from different seeds see different
 * charts and cannot share anything. */
int ez2_player_opts_equal(const ez2_player_opts *a, const ez2_player_opts *b);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_PLAYEROPTS_H */
