/* The ORACLE's sink arm - wip/sink.cpp driven with scripted plays.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Its own translation unit because it must DEFINE the dozen globals the sink
 * reads, and oracle_vc.cpp already defines several of them for the rank arm.
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "players.h"
#include "sink-view.h"

/* ---- the SINK arm: score, combo, gauge and the tallies ------------------
 *
 * SAME CAVEAT AS THE JUDGE ARM, AND FOR THE SAME REASON. `PlayerSlot::commit`
 * @0x42e620 is not matched - it is decoded in wip/sink.cpp and no reccmp run
 * has been made - so this arm compares the port against the decomp's READING
 * of the sink, not against the original. It is still the only mechanical check
 * that exists for the scoring and gauge rules, all of which were verified by
 * eye until now, and three of which turned out to be wrong when they were.
 *
 * ONE THING IT DELIBERATELY CANNOT CHECK. The CV2 combo multiplier is a
 * 1,500-entry table in the game's .data, and this repository may not carry a
 * copy of it - so the oracle side FILLS IT FROM THE SAME FORMULA the port
 * uses. That identity was verified separately, entry by entry against the real
 * executable (`1 + log10(c)/3`, worst error 5.96e-7 at c = 835); this arm
 * checks everything around it and takes the table itself as given. Said out
 * loud because an arm that quietly tested a formula against itself would look
 * exactly like a passing test.
 *
 * The globals below are the sink's inputs; the sweep turns them. */
/* These two are already defined by oracle_vc.cpp for the rank arm - shared
 * deliberately, since they are one global each in the real binary too. */
extern int g_1b2eb6c;
extern int g_elemCount;
int g_modeIndex, g_1b2ea20, g_useAudiencePanel;
int g_1b2e7d4, g_1b2ea28, g_1b2ea34, g_1b2e704, g_1b5f19c, g_1b2efb0;
int g_player0Down, g_player1Down, g_1b2e7d8;
float g_1b2f04c;
float g_1b2eaec[2];
float g_comboMult[1500];

/* The sink's neighbours. Only `m420570` is ever reached by the sweep (the
 * game-over notification), and only when the gauge bottoms out. */
void SinkDirector::m420570(SinkSlot *) {}
/* Compiled out in the original (@0x402880 is a folded `ret`), and the sweep
 * only reaches it on the audience path, which it does not turn on. */
void Log(const char *, ...) {}
int countListA() { return 1; }              /* one player, so the 2P arm is
                                               out of scope for this sweep */
PlayerSlot *findListA(int) { return 0; }

static void sink_init_mult(void)
{
    int c;

    g_comboMult[0] = 1.0f;
    g_comboMult[1] = 1.0f;
    for (c = 2; c < 1500; c++)
        g_comboMult[c] = (float)(1.0 + log10((double)c) / 3.0);
}

/* One scripted play, printed event by event so a `diff` localises a
 * divergence to the note it happened on rather than to the total. */
static void sink_play(int cv2, const char *name,
                      const int *grades, int n)
{
    SinkSlot *self = (SinkSlot *)calloc(1, sizeof(SinkSlot));
    SinkDirector *dir = (SinkDirector *)calloc(1, sizeof(SinkDirector));
    int i;

    self->dir = dir;
    self->gauge = 100.0f;
    self->noteCount = n;

    /* The rate block as the section parser @0x4206e0 leaves it, from the
     * reference chart's .ini: Cool 0.3, Good 0.2, Miss -1.8, Fail -4.2 into
     * +0x318, +0x314, +0x310, +0x30c, with +0x31c mirroring Cool. Written by
     * OFFSET rather than by name, because the crossing of the two negative
     * ones is exactly what this arm is here to pin. */
    dir->gaugeRate[1] = -4.2f;   /* +0x30c - the .ini's `Fail` */
    dir->gaugeRate[2] = -1.8f;   /* +0x310 - the .ini's `Miss` */
    dir->gaugeRate[3] =  0.2f;   /* +0x314 - `Good` */
    dir->gaugeRate[4] =  0.3f;   /* +0x318 - `Cool` */
    dir->gaugeRate[5] =  0.3f;   /* +0x31c - `Cool` mirrored */

    g_1b2eb6c = cv2;
    g_modeIndex = cv2 ? 12 : 2;
    g_1b2ea20 = 0;
    g_useAudiencePanel = 0;      /* the audience meter is its own arm's job */
    g_1b2e7d4 = 0;
    g_elemCount = 0;
    g_1b2ea28 = 0;

    for (i = 0; i < n; i++) {
        ((PlayerSlot *)self)->m42e620(grades[i], 1, 1);
        printf("sink %s %d g=%d score=%d combo=%d max=%d gauge=%.4f "
               "n=%d,%d,%d,%d,%d\n",
               name, i, grades[i], self->score, self->combo, self->maxCombo,
               (double)self->gauge,
               self->counts[1], self->counts[2], self->counts[3],
               self->counts[4], self->counts[5]);
    }
    free(self);
    free(dir);
}

/* The scripts. Between them they cross every branch the port models: each
 * tier alone, a combo broken by each of the two failing grades, a gauge driven
 * to zero and then fed KOOLs (which must not lift it), and a run long enough
 * that CV2's multiplier has moved. */
void sink_sweep(void)
{
    static int all_kool[64], all_good[64], mixed[64], killer[64], longrun[400];
    int i;

    sink_init_mult();

    for (i = 0; i < 64; i++) all_kool[i] = 5;
    for (i = 0; i < 64; i++) all_good[i] = 3;
    for (i = 0; i < 64; i++) mixed[i] = 5 - (i % 5);   /* 5,4,3,2,1,5,4,... */
    for (i = 0; i < 64; i++) killer[i] = (i < 40) ? 1 : 5;
    for (i = 0; i < 400; i++) longrun[i] = (i % 17 == 16) ? 3 : 5;

    for (i = 0; i < 2; i++) {
        sink_play(i, i ? "cv2-kool"  : "key-kool",  all_kool, 64);
        sink_play(i, i ? "cv2-good"  : "key-good",  all_good, 64);
        sink_play(i, i ? "cv2-mixed" : "key-mixed", mixed,    64);
        sink_play(i, i ? "cv2-kill"  : "key-kill",  killer,   64);
        sink_play(i, i ? "cv2-long"  : "key-long",  longrun,  400);
    }
}
