/* The lane covers: a plate let down over the top of a player's field, and one
 * that lifts the judgement line from below.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * NOT THE ORIGINAL'S (its own grey one, option word 0x18, no menu can reach).
 * It is chosen on the card reader's screen and nowhere in the game's, and each
 * side has its own two, which can be up together: the notes are then seen
 * between them. Nothing about it changes a judgement or a score.
 *
 * Every design is drawn here, by formula, in the manner of one of the game's
 * panel skins: no picture of the game's is in it, and it is sharp at any size. */
#ifndef EZ2_LANECOVER_H
#define EZ2_LANECOVER_H

#ifdef __cplusplus
extern "C" {
#endif

enum { EZ2_COVER_BLACK, EZ2_COVER_FINAL, EZ2_COVER_FN, EZ2_COVER_TRAVELER,
       EZ2_COVER_NIGHT, EZ2_COVER_EVOLVE, EZ2_COVER_AZURE, EZ2_COVER_STEEL,
       EZ2_COVER_DESIGNS };

#define EZ2_COVER_MIN   5               /* percent of the way from the field's top to the line */
#define EZ2_COVER_MAX   90
#define EZ2_COVER_FIRST 30
#define EZ2_LIFT_FIRST  20
#define EZ2_COVERS_MAX  90              /* the two together: a tenth is always seen */

typedef struct ez2_cover {
    int on;
    int design;                         /* EZ2_COVER_* */
    int at;                             /* EZ2_COVER_MIN..MAX */
} ez2_cover;

typedef struct ez2_covers {
    ez2_cover cover;                    /* from the top down */
    ez2_cover lift;                     /* from the line up, and the line with it */
    int       combo;                    /* and how far the combo is seen through: 0, as the game
                                         * draws it, to 100, not at all */
    int       judge;                    /* the judgement's own, the same way */
} ez2_covers;

const char *ez2_cover_name(int design);

/* Everything in range; an `at` of 0, never set, is the first one's. Where the two
 * would meet the cover gives way. */
void ez2_covers_clamp(ez2_covers *c);

/* THE GREEN NUMBER UNDER A COVER. The number is how fast the notes go; what a
 * player reads it for is how long they are seen, and a cover shortens that as a
 * higher speed would: 400 with a quarter covered is seen as long as 533. The
 * lift shortens it the same way. */
int  ez2_cover_number(const ez2_covers *c, int number);

/* Rows y0..y1-1 of the plate, `w` x `h` pixels of RGBA at `unit` pixels to one of
 * the game's: `rgba` is the whole picture. Its last row is the plate's lower
 * edge; for a lift (`up`) the first row is its upper one. In pieces, so that a design changed in a song costs no frame. */
void ez2_cover_paint(int design, int up, int w, int h, float unit, int y0, int y1,
                     unsigned char *rgba);

#ifdef __cplusplus
}
#endif
#endif
