/* ez2play/deck.c - the control deck: the cabinet's controls as a skin sees
 * them (EZS_SIG_DECK_* in scene/ez2embed.h, MODDING.md 2.11).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * A skin replaces a screen's whole picture (S1), and with it every hint the
 * classic art gave about which button does what. So every skinned screen
 * tells its scene, each frame, two things per control: whether it is held
 * (a lit button), and what it does on this screen NOW (an EZS_ACT_*, which
 * the screen states where its input is read - a page, a layer or a seat
 * changes it). The scene draws the deck its own way and labels it in its
 * own words; the port also sends English words, `{deck.key1}` ..., for a
 * skin that has none.
 *
 * Presentation only: nothing here reads an event - the held state is the
 * polled view (ezInputDown), so the screens' own input is untouched. */
#include "ez2play.h"

#include <string.h>

/* EZS_ACT_* by number: the English word for each. */
static const char *const k_act_word[EZS_ACT_COUNT] = {
    "",             /* EZS_ACT_NONE */
    "Select",       /* EZS_ACT_DECIDE */
    "Back",         /* EZS_ACT_BACK */
    "Move",         /* EZS_ACT_MOVE */
    "Previous",     /* EZS_ACT_PREV */
    "Next",         /* EZS_ACT_NEXT */
    "Page",         /* EZS_ACT_PAGE */
    "Options",      /* EZS_ACT_OPTIONS */
    "Difficulty",   /* EZS_ACT_TIER */
    "Speed -",      /* EZS_ACT_SPEED_DOWN */
    "Speed +",      /* EZS_ACT_SPEED_UP */
    "Category",     /* EZS_ACT_CATEGORY */
    "Start",        /* EZS_ACT_START */
    "Skip",         /* EZS_ACT_SKIP */
    "Join",         /* EZS_ACT_JOIN */
    "Letter",       /* EZS_ACT_LETTER */
    "Delete",       /* EZS_ACT_DELETE */
    "Play",         /* EZS_ACT_PLAY */
    "Effect",       /* EZS_ACT_EFFECT */
    "Change",       /* EZS_ACT_CHANGE */
    "Ranking",      /* EZS_ACT_RANKING */
    "Style",        /* EZS_ACT_STYLE */
};

const char *deck_action_word(int act)
{
    return act > 0 && act < EZS_ACT_COUNT ? k_act_word[act] : "";
}

void deck_hints_clear(DeckHints *h)
{
    memset(h, 0, sizeof *h);
}

void deck_hints_keys(DeckHints *h, int side, int first, int last, int act)
{
    int k;

    for (k = first; k <= last && k <= DECK_KEY7; k++)
        h->side[side & 1][k] = (unsigned char)act;
}

void deck_hints_both(DeckHints *h, int control, int act)
{
    h->side[0][control] = h->side[1][control] = (unsigned char)act;
}

/* The polled channels of a side's controls, by DECK_* (keys 1..7, the
 * turntable's two directions, the pedal, START). */
static const int k_p1[] = {
    EZ_IN_KEY1, EZ_IN_KEY2, EZ_IN_KEY3, EZ_IN_KEY4, EZ_IN_KEY5, EZ_IN_KEY6, EZ_IN_KEY7
};
static const int k_p2[] = {
    EZ_IN_P2_KEY1, EZ_IN_P2_KEY2, EZ_IN_P2_KEY3, EZ_IN_P2_KEY4, EZ_IN_P2_KEY5,
    EZ_IN_P2_KEY6, EZ_IN_P2_KEY7
};

/* What the scene was last told, per scene (a few are open at once at most):
 * the words go only when they change. */
#define DECK_SEEN 4
static struct {
    const ez2_scene *s;
    unsigned char    side[2][DECK_SIDE], fx[4];
    int              sent;
    float            turn[2];
    int              pos[2];        /* the analog encoder last frame, -1 none */
    int              spin_hold[2];  /* frames the last analog movement stays shown */
    float            spin[2];
} g_seen[DECK_SEEN];

static int seen_slot(const ez2_scene *s)
{
    int i, free_i = -1;

    for (i = 0; i < DECK_SEEN; i++) {
        if (g_seen[i].s == s)
            return i;
        if (!g_seen[i].s && free_i < 0)
            free_i = i;
    }
    if (free_i < 0)
        free_i = 0;                     /* the oldest goes: its words are sent again */
    memset(&g_seen[free_i], 0, sizeof g_seen[free_i]);
    g_seen[free_i].s = s;
    g_seen[free_i].pos[0] = g_seen[free_i].pos[1] = -1;
    return free_i;
}

void deck_forget(const ez2_scene *s)
{
    int i;

    for (i = 0; i < DECK_SEEN; i++)
        if (g_seen[i].s == s)
            memset(&g_seen[i], 0, sizeof g_seen[i]);
}

static void word(ez2_scene *s, const char *name, int act)
{
    ez2_scene_word(s, name, deck_action_word(act));
}

void scene_deck_feed(ez2_scene *s, const DeckHints *h)
{
    static const DeckHints none;
    char name[24];
    int side, k, slot, swap;

    if (!s)
        return;
    if (!h)
        h = &none;
    slot = seen_slot(s);
    /* THE PANELS AS THEY STAND. A lone player seated at 2P plays on 1P's
     * channels (ezInputSeat, g_seat): the deck shows them on the right-hand
     * panel, where their hands are - its "player one" is the left panel. */
    swap = g_seat == 1 && !g_p2_join;
    for (side = 0; side < 2; side++) {
        int ls = side ^ swap;           /* the channels this panel drives */
        const int *ch = ls ? k_p2 : k_p1;
        unsigned off = side ? EZS_SIG_P2 : 0u;
        int up = ezInputDown(ls ? EZ_IN_P2_SCRATCH_UP : EZ_IN_SCRATCH_UP);
        int down = ezInputDown(ls ? EZ_IN_P2_SCRATCH_DOWN : EZ_IN_SCRATCH_DOWN);
        float spin = (float)(up - down), step = spin / 60.0f;
        int tt = ls ? EZ_TT_P2 : EZ_TT_P1;

        /* AN ANALOG TURNTABLE raises no scratch channel while the menus read
         * it: its encoder position, read without taking the menus' deltas
         * (ezAnalogPos), turns the disc as far as the platter went and
         * shows the spin a few frames past each movement. */
        if (ezAnalogBound(tt) && !ezAnalogVirtual(tt)) {
            int pos = ezAnalogPos(tt), d;

            if (g_seen[slot].pos[side] >= 0) {
                d = pos - g_seen[slot].pos[side];
                if (d > 128)
                    d -= 256;
                else if (d < -128)
                    d += 256;
                if (d) {
                    g_seen[slot].spin[side] = d > 0 ? 1.0f : -1.0f;
                    g_seen[slot].spin_hold[side] = 6;
                    step = (float)d / 256.0f;
                    spin = g_seen[slot].spin[side];
                } else if (g_seen[slot].spin_hold[side] > 0) {
                    g_seen[slot].spin_hold[side]--;
                    spin = g_seen[slot].spin[side];
                    step = 0.0f;
                }
            }
            g_seen[slot].pos[side] = pos;
        } else if (spin != 0.0f) {
            /* digital directions come as pulses: shown past each one too */
            g_seen[slot].spin[side] = spin;
            g_seen[slot].spin_hold[side] = 6;
        } else if (g_seen[slot].spin_hold[side] > 0) {
            g_seen[slot].spin_hold[side]--;
            spin = g_seen[slot].spin[side];
        }

        for (k = 0; k < 7; k++)
            ez2_scene_signal(s, off + EZS_SIG_DECK_KEY_1 + (unsigned)k,
                             ezInputDown(ch[k]) ? 1.0f : 0.0f);
        /* digital: a turn a second while it spins; analog: the platter's own */
        g_seen[slot].turn[side] += step;
        ez2_scene_signal(s, off + EZS_SIG_DECK_TURNTABLE, spin);
        ez2_scene_signal(s, off + EZS_SIG_DECK_TURN, g_seen[slot].turn[side]);
        ez2_scene_signal(s, off + EZS_SIG_DECK_PEDAL,
                         ezInputDown(ls ? EZ_IN_P2_PEDAL : EZ_IN_PEDAL) ? 1.0f : 0.0f);
        ez2_scene_signal(s, off + EZS_SIG_DECK_START,
                         ezInputDown(ls ? EZ_IN_P2_START : EZ_IN_START) ? 1.0f : 0.0f);
        for (k = 0; k < 7; k++)
            ez2_scene_signal(s, off + EZS_SIG_DECK_KEY_1_DOES + (unsigned)k,
                             (float)h->side[ls][DECK_KEY1 + k]);
        ez2_scene_signal(s, off + EZS_SIG_DECK_TURNTABLE_DOES, (float)h->side[ls][DECK_TT]);
        ez2_scene_signal(s, off + EZS_SIG_DECK_PEDAL_DOES, (float)h->side[ls][DECK_PEDAL]);
        ez2_scene_signal(s, off + EZS_SIG_DECK_START_DOES, (float)h->side[ls][DECK_START]);
    }
    for (k = 0; k < 4; k++) {
        ez2_scene_signal(s, EZS_SIG_DECK_FX_1 + (unsigned)k,
                         ezInputDown(EZ_IN_EFFECT1 + k) ? 1.0f : 0.0f);
        ez2_scene_signal(s, EZS_SIG_DECK_FX_1_DOES + (unsigned)k, (float)h->fx[k]);
    }

    /* the words, when they change: {deck.key1} .. {deck.start},
     * {deck.p2.key1} .., {deck.fx1} .. */
    for (side = 0; side < 2; side++)
        for (k = 0; k < DECK_SIDE; k++) {
            int a = h->side[side ^ swap][k];

            if (g_seen[slot].sent && g_seen[slot].side[side][k] == a)
                continue;
            g_seen[slot].side[side][k] = (unsigned char)a;
            if (k <= DECK_KEY7)
                snprintf(name, sizeof name, "deck.%skey%d", side ? "p2." : "", k + 1);
            else
                snprintf(name, sizeof name, "deck.%s%s", side ? "p2." : "",
                         k == DECK_TT ? "turntable" : k == DECK_PEDAL ? "pedal" : "start");
            word(s, name, a);
        }
    for (k = 0; k < 4; k++) {
        if (g_seen[slot].sent && g_seen[slot].fx[k] == h->fx[k])
            continue;
        g_seen[slot].fx[k] = h->fx[k];
        snprintf(name, sizeof name, "deck.fx%d", k + 1);
        word(s, name, h->fx[k]);
    }
    g_seen[slot].sent = 1;
}
