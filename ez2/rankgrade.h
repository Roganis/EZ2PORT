/* THE LETTERS of the scores in `sound/rank_*.bin` (ranking.h).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE PORT'S OWN (the owner, 2027-01-01). The game's table has five names and five
 * scores in sixty bytes, and no room for what each was graded; a score does not say it,
 * as the combo is in it. So the letters are kept beside the settings, by the chart and
 * the score, and the game's files stay as the game reads them. A score from before this,
 * or from another machine, has none. */
#ifndef EZ2_RANKGRADE_H
#define EZ2_RANKGRADE_H

#include "ranking.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ez2_rankgrade {
    char mode[16], key[64];
    int  tier, score, grade;            /* 1 = F .. 11 = S4 */
} ez2_rankgrade;

typedef struct ez2_rankgrades {
    int            n, cap, ok;          /* ok: read whole, and may be written */
    ez2_rankgrade *of;
} ez2_rankgrades;

void ez2_rankgrades_load(ez2_rankgrades *g, const char *path);
int  ez2_rankgrades_save(const ez2_rankgrades *g, const char *path);
void ez2_rankgrades_free(ez2_rankgrades *g);
/* 0 = not known. */
int  ez2_rankgrades_of(const ez2_rankgrades *g, const char *mode, const char *key, int tier, int score);
/* One in; those of the chart that are in `t` no more go. 1 = something changed. */
int  ez2_rankgrades_put(ez2_rankgrades *g, const char *mode, const char *key, int tier, int score, int grade,
                        const ez2_ranking *t);

#ifdef __cplusplus
}
#endif

#endif
