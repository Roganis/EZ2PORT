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
 * UNLIKE THE JUDGE ARM, THIS ONE IS AUTHORITATIVE. `PlayerSlot::commit`
 * @0x42e620 is MATCHED at 100% and lives in src/sink.cpp, so what this arm
 * runs is the original's behaviour rather than the decomp's reading of it.
 * It was written while the function was still parked in wip/ and carried the
 * judge arm's caveat until 2026-08-10; the caveat is gone because the reason
 * for it is. (The move is also what silently broke the build: this script
 * followed the file to wip/ and stayed there. See run.sh.)
 *
 * It is the only mechanical check that exists for the scoring and gauge rules,
 * all of which were verified by eye until it existed, and three of which
 * turned out to be wrong when they were.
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
/* The stage teardown @0x42e360 and the course result @0x42e2e0 joined this TU
 * in 85a90c5; these four are theirs. `g_1b2ea2c` forces a perfect stage and is
 * left at zero - it is a service path, not a play. */
int g_1b2ea2c, g_1b5f180, g_1b2eb28, g_1b2ea4c;

/* The sink's neighbours. Only `m420570` is ever reached by the sweep (the
 * game-over notification), and only when the gauge bottoms out. */
void SinkDirector::m420570(SinkSlot *) {}
/* Compiled out in the original (@0x402880 is a folded `ret`), and the sweep
 * only reaches it on the audience path, which it does not turn on. */
void Log(const char *, ...) {}

/* THE TWO-PLAYER LIST - and the 2P sweep DRIVES it now (sink_two below,
 * 2026-08-13), so the gap this comment used to record is closed: with two
 * slots registered every commit runs `checkBothPlayers` @0x42e83e, and the
 * sweep checks the clamps, the sticky down flags and the both-down raise
 * against ez2_score_game_over at every event. With one slot registered the
 * behaviour is exactly what it was - `countListA() == 1` takes the 1P path.
 * Note that the sink's declaration returns `ListNode *` (src/sink.cpp), not
 * `PlayerSlot *`: the two mangle differently and a `PlayerSlot *` definition
 * here would not link. */
static ListNode *s_slots[2];
static int       s_slotCount = 1;

void sink_set_slots(ListNode *a, ListNode *b)
{
    s_slots[0] = a;
    s_slots[1] = b;
    s_slotCount = (b != 0) ? 2 : 1;
}

int countListA() { return s_slotCount; }
ListNode *findListA(int i)
{
    return (i >= 0 && i < s_slotCount) ? s_slots[i] : 0;
}

static void sink_init_mult(void)
{
    int c;

    g_comboMult[0] = 1.0f;
    g_comboMult[1] = 1.0f;
    for (c = 2; c < 1500; c++)
        g_comboMult[c] = (float)(1.0 + log10((double)c) / 3.0);
}

/* THE THREE SCORING STATES the sweep drives, and the globals that select
 * them - the sink's own gate at 0x42e638. State 2 is the hard option on a
 * Radio mode: `g_1b2eb6c` stays zero (so no multiplier and the keys combo
 * arms) while `g_1b2ea20` + mode 6 pick the alternate value table. Mode 6
 * is safe for the rest of the TU: the only other mode test the sweep can
 * reach is breakCombo's RubyMix (mode 1) special case, which modes 2 and 6
 * fall out of identically. */
static const char *sink_prefix(int state)
{
    return state == 1 ? "cv2" : state == 2 ? "alt" : "key";
}

static void sink_state(int state)
{
    g_1b2eb6c = (state == 1);
    g_modeIndex = (state == 1) ? 12 : (state == 2) ? 6 : 2;
    g_1b2ea20 = (state == 2);
}

/* One scripted play, printed event by event so a `diff` localises a
 * divergence to the note it happened on rather than to the total. */
static void sink_play(int state, const char *name,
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

    sink_state(state);
    g_useAudiencePanel = 0;      /* the audience meter is its own arm's job */
    g_1b2e7d4 = 0;
    g_elemCount = 0;
    g_1b2ea28 = 0;

    for (i = 0; i < n; i++) {
        ((PlayerSlot *)self)->m42e620(grades[i], 1, 1);
        printf("sink %s-%s %d g=%d score=%d combo=%d max=%d gauge=%.4f "
               "n=%d,%d,%d,%d,%d\n",
               sink_prefix(state),
               name, i, grades[i], self->score, self->combo, self->maxCombo,
               (double)self->gauge,
               self->counts[1], self->counts[2], self->counts[3],
               self->counts[4], self->counts[5]);
    }
    free(self);
    free(dir);
}

/* ---- THE EVENT SWEEP: `count` AND `flag`, WHICH sink_play PINS AT 1 --------
 *
 * The sweep above drives `m42e620(grade, 1, 1)` and so exercises the grade
 * dimension and only that. The other two parameters are not decoration:
 *
 *   count  advances the combo by `count` while the counter and the score move
 *          by ONE. `SlotOwner::applyTracks` @0x422bf0 (matched) really does
 *          call `m42e620(5, total, 1)` with a summed total.
 *   flag   gates the combo and nothing else - zero still scores and still
 *          moves the gauge.
 *
 * Separate driver and separate output prefix so the 6,037 cases above stay
 * byte-identical; this is purely additive. */
struct SinkEvent { int grade, count, flag; };

static void sink_events(int state, const char *name,
                        const SinkEvent *ev, int n)
{
    SinkSlot *self = (SinkSlot *)calloc(1, sizeof(SinkSlot));
    SinkDirector *dir = (SinkDirector *)calloc(1, sizeof(SinkDirector));
    int i;

    self->dir = dir;
    self->gauge = 100.0f;
    self->noteCount = n;

    dir->gaugeRate[1] = -4.2f;
    dir->gaugeRate[2] = -1.8f;
    dir->gaugeRate[3] =  0.2f;
    dir->gaugeRate[4] =  0.3f;
    dir->gaugeRate[5] =  0.3f;

    sink_state(state);
    g_useAudiencePanel = 0;
    g_1b2e7d4 = 0;
    g_elemCount = 0;
    g_1b2ea28 = 0;

    for (i = 0; i < n; i++) {
        ((PlayerSlot *)self)->m42e620(ev[i].grade, ev[i].count, ev[i].flag);
        printf("sinkev %s-%s %d g=%d c=%d f=%d score=%d combo=%d max=%d "
               "gauge=%.4f n=%d,%d,%d,%d,%d\n",
               sink_prefix(state),
               name, i, ev[i].grade, ev[i].count, ev[i].flag,
               self->score, self->combo, self->maxCombo, (double)self->gauge,
               self->counts[1], self->counts[2], self->counts[3],
               self->counts[4], self->counts[5]);
    }
    free(self);
    free(dir);
}

/* ---- THE TWO-PLAYER SWEEP - the arm the BLIND SPOT note was about ---------
 *
 * With two slots registered, EVERY commit by EITHER player runs
 * checkBothPlayers @0x42e83e: both gauges are clamped, the down flags
 * (g_player0Down/g_player1Down) are sticky globals, and game over is raised
 * only when BOTH are set - where the 1P path @0x42ea05 raises on its own
 * zero. That difference is the whole point of the sweep, so each event
 * prints BOTH slots' state plus the two down flags and the raise
 * (g_1b2ea28, which both raise arms set).
 *
 * The down flags and the raise flag are reset at play start, as slot setup
 * does in the game - the sink itself never clears them, which is what makes
 * them sticky within a play and is itself part of what is being checked. */
struct Sink2pEvent { int player, grade; };

static void sink_two(const char *name, const Sink2pEvent *ev, int n)
{
    SinkSlot *p0 = (SinkSlot *)calloc(1, sizeof(SinkSlot));
    SinkSlot *p1 = (SinkSlot *)calloc(1, sizeof(SinkSlot));
    SinkDirector *dir = (SinkDirector *)calloc(1, sizeof(SinkDirector));
    int i;

    p0->dir = dir;  p0->gauge = 100.0f;  p0->noteCount = n;
    p1->dir = dir;  p1->gauge = 100.0f;  p1->noteCount = n;

    dir->gaugeRate[1] = -4.2f;
    dir->gaugeRate[2] = -1.8f;
    dir->gaugeRate[3] =  0.2f;
    dir->gaugeRate[4] =  0.3f;
    dir->gaugeRate[5] =  0.3f;

    sink_state(0);               /* plain keys - the 2P arm is mode-blind */
    g_useAudiencePanel = 0;
    g_1b2e7d4 = 0;
    g_elemCount = 0;
    g_1b2ea28 = 0;
    g_1b2ea34 = 0;
    g_player0Down = 0;
    g_player1Down = 0;
    g_1b2e7d8 = 0;

    sink_set_slots((ListNode *)p0, (ListNode *)p1);

    for (i = 0; i < n; i++) {
        SinkSlot *self = ev[i].player ? p1 : p0;

        ((PlayerSlot *)self)->m42e620(ev[i].grade, 1, 1);
        printf("sink2p %s %d p=%d g=%d s0=%d c0=%d g0=%.4f "
               "s1=%d c1=%d g1=%.4f d0=%d d1=%d go=%d\n",
               name, i, ev[i].player, ev[i].grade,
               p0->score, p0->combo, (double)p0->gauge,
               p1->score, p1->combo, (double)p1->gauge,
               g_player0Down, g_player1Down, g_1b2ea28);
    }

    sink_set_slots(0, 0);        /* back to one (empty) slot - the 1P sweeps
                                    never fetch it */
    free(p0);
    free(p1);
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

    for (i = 0; i < 3; i++) {
        sink_play(i, "kool",  all_kool, 64);
        sink_play(i, "good",  all_good, 64);
        sink_play(i, "mixed", mixed,    64);
        sink_play(i, "kill",  killer,   64);
        sink_play(i, "long",  longrun,  400);
    }

    /* Batch commits: the combo jumps by `count` while the tally and the score
     * move by one. `applyTracks`' shape, at four sizes. */
    static const SinkEvent batch[] = {
        { 5, 1, 1 }, { 5, 3, 1 }, { 5, 7, 1 }, { 5, 20, 1 },
        { 4, 5, 1 }, { 3, 2, 1 }, { 5, 1, 1 }
    };
    /* A zero flag scores and moves the gauge without touching the combo - and
     * a zero-flag MISS must NOT break a combo that is running. */
    static const SinkEvent flagoff[] = {
        { 5, 1, 1 }, { 5, 1, 1 }, { 5, 1, 1 },   /* combo = 3 */
        { 5, 1, 0 },                             /* scores, combo stays 3 */
        { 1, 1, 0 },                             /* drains, combo stays 3 */
        { 2, 1, 0 },
        { 5, 1, 1 },                             /* combo = 4 */
        { 1, 1, 1 }                              /* and now it breaks */
    };
    /* count <= 0 returns before touching anything, including the tally. */
    static const SinkEvent zero[] = {
        { 5, 1, 1 }, { 5, 0, 1 }, { 5, -3, 1 }, { 1, 0, 1 }, { 5, 1, 1 }
    };
    /* CV2's latch with a batch: the first hit after a break ASSIGNS count-1. */
    static const SinkEvent latch[] = {
        { 5, 4, 1 },                             /* first ever: combo = 3 */
        { 5, 2, 1 },                             /* then adds: combo = 5 */
        { 1, 1, 1 },                             /* break */
        { 4, 6, 1 },                             /* re-latch: combo = 5 */
        { 5, 1, 1 }
    };

    for (i = 0; i < 3; i++) {
        sink_events(i, "batch",   batch,
                    (int)(sizeof batch / sizeof batch[0]));
        sink_events(i, "flagoff", flagoff,
                    (int)(sizeof flagoff / sizeof flagoff[0]));
        sink_events(i, "zero",    zero,
                    (int)(sizeof zero / sizeof zero[0]));
        sink_events(i, "latch",   latch,
                    (int)(sizeof latch / sizeof latch[0]));
    }

    /* Two players. `clean` holds both at the ceiling (the >100 clamp on the
     * CROSS path, which only checkBothPlayers takes); `bothdie` is the whole
     * life cycle: P0 misses to death while P1 stays clean (down flag set, NO
     * raise - the 1P path would have raised here), both play on (a dead
     * gauge stays dead under cross-clamping, and the dead player still
     * scores), then P1 dies too (the raise, sticky ever after). At -4.2 a
     * MISS, a player's 24th miss is fatal: 100 - 4.2*23 = 3.4, then -0.8. */
    {
        static Sink2pEvent clean[32], bothdie[112];
        int m = 0;

        for (i = 0; i < 32; i++) {
            clean[i].player = i & 1;
            clean[i].grade = 5;
        }
        for (i = 0; i < 48; i++, m++) {      /* P0 misses 24 times - dead */
            bothdie[m].player = i & 1;
            bothdie[m].grade = (i & 1) ? 5 : 1;
        }
        for (i = 0; i < 8; i++, m++) {       /* both play on - no raise */
            bothdie[m].player = i & 1;
            bothdie[m].grade = 5;
        }
        for (i = 0; i < 48; i++, m++) {      /* P1 misses to death - raise */
            bothdie[m].player = i & 1;
            bothdie[m].grade = (i & 1) ? 1 : 5;
        }
        for (i = 0; i < 8; i++, m++) {       /* go stays, gauges stay 0 */
            bothdie[m].player = i & 1;
            bothdie[m].grade = 5;
        }

        sink_two("clean",   clean,   32);
        sink_two("bothdie", bothdie, m);
    }
}

/* ---- THE BREAK RUN - g_1b5f19c, the gauge-over's own counter -------------
 *
 * The sink adds one to g_1b5f19c on every flagged combo break (0x42e720) and
 * zeroes it on every flagged combo increment (0x42e78d); under RubyMix
 * (g_modeIndex 1) a break ZEROES it until the game-over latch g_1b2ea28 is up.
 * Panel::m429170 raises the gauge-over only at >= 50 (0x429322), so this
 * number decides when a dead stage ends. States 0..2 as sink_state, plus 3 =
 * RubyMix under the plain keys table. m420570 is a stub here, so the latch is
 * set the way m4204b0 would have it: raised once the gauge is down. */
static int break_script(SinkEvent *ev)
{
    int n = 0, i;

    for (i = 0; i < 30; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 1; }
    for (i = 0; i < 20; i++) { ev[n].grade = 2; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 5; ev[n].count = 1; ev[n++].flag = 1;
    for (i = 0; i < 49; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 3; ev[n].count = 1; ev[n++].flag = 1;     /* CV2: no reset */
    for (i = 0; i < 10; i++) { ev[n].grade = 1; ev[n].count = 1; ev[n++].flag = 0; }
    ev[n].grade = 5; ev[n].count = 1; ev[n++].flag = 0;     /* flag 0: no reset */
    for (i = 0; i < 55; i++) { ev[n].grade = i & 1 ? 2 : 1; ev[n].count = 1; ev[n++].flag = 1; }
    ev[n].grade = 4; ev[n].count = 3; ev[n++].flag = 1;
    ev[n].grade = 1; ev[n].count = 0; ev[n++].flag = 1;     /* count 0: nothing */
    for (i = 0; i < 5; i++) { ev[n].grade = 2; ev[n].count = 1; ev[n++].flag = 1; }
    return n;
}

void break_sweep()
{
    static SinkEvent ev[256];
    int n = break_script(ev), state, i;

    for (state = 0; state < 4; state++) {
        SinkSlot *self = (SinkSlot *)calloc(1, sizeof(SinkSlot));
        SinkDirector *dir = (SinkDirector *)calloc(1, sizeof(SinkDirector));

        self->dir = dir;
        self->gauge = 100.0f;
        self->noteCount = n;
        dir->gaugeRate[1] = -4.2f;
        dir->gaugeRate[2] = -1.8f;
        dir->gaugeRate[3] =  0.2f;
        dir->gaugeRate[4] =  0.3f;
        dir->gaugeRate[5] =  0.3f;

        sink_state(state == 3 ? 0 : state);
        if (state == 3)
            g_modeIndex = 1;
        g_useAudiencePanel = 0;
        g_1b2e7d4 = 0;
        g_elemCount = 0;
        g_1b5f19c = 0;

        for (i = 0; i < n; i++) {
            g_1b2ea28 = self->gauge <= 0.0f;
            ((PlayerSlot *)self)->m42e620(ev[i].grade, ev[i].count, ev[i].flag);
            printf("brk %d %d g=%d c=%d f=%d run=%d combo=%d dead=%d\n",
                   state, i, ev[i].grade, ev[i].count, ev[i].flag,
                   g_1b5f19c, self->combo, self->gauge <= 0.0f);
        }
        free(self);
        free(dir);
    }
}
