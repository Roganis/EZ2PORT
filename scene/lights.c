/* The lamp path, wired up. See lights.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 */
#include "lights.h"

#include "../platform/platform.h"
#include "../platform/common/ezinput.h"
#include "../ez2/lampcfg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ez2_lamps   g_lamps;
static ez2_lampcfg g_cfg;
static int         g_bound;
static int         g_devices;
static int         g_screen     = EZ2_LIGHTS_DARK;
static int         g_screen_at  = -1;    /* the shape the routing is set for */
static int         g_mode;
static int         g_both_banks;
static int         g_p1, g_p2;
static int         g_credit;
static int         g_ready;

/* The last value written per channel, so a frame that moves nothing writes
 * nothing. ezLightSet filters too, but doing it here saves the lookup. */
static signed char g_last[EZ2_LAMP_CHANNELS];

/* ---- the port's input channels onto the cabinet's slots ------------------ */

/* One row per cabinet slot that a lamp can follow. Two entries because four
 * cabinet buttons appear twice in the port's enum - see lights.h. -1 is "no
 * port channel raises this slot", which is true of TEST and SERVICE as far as
 * the lamps are concerned. */
typedef struct slot_map {
    signed char slot;
    signed char channel_a;
    signed char channel_b;
} slot_map;

static const slot_map g_slots[] = {
    /* The two STARTs - slots 4 and 5, which update2 @0x4249e0 reads by number. */
    { 0x04, EZ_IN_START,           -1 },
    { 0x05, EZ_IN_P2_START,        -1 },
    /* Keys six and seven of each side, which are the effector row. */
    { 0x06, EZ_IN_KEY6,            EZ_IN_EFFECT1 },
    { 0x07, EZ_IN_KEY7,            EZ_IN_EFFECT2 },
    { 0x08, EZ_IN_P2_KEY6,         EZ_IN_EFFECT3 },
    { 0x09, EZ_IN_P2_KEY7,         EZ_IN_EFFECT4 },
    /* Player one: five keys, the scratch pair, the pedal. */
    { 0x0a, EZ_IN_KEY1,            -1 },
    { 0x0b, EZ_IN_KEY2,            -1 },
    { 0x0c, EZ_IN_KEY3,            -1 },
    { 0x0d, EZ_IN_KEY4,            -1 },
    { 0x0e, EZ_IN_KEY5,            -1 },
    { 0x0f, EZ_IN_SCRATCH_UP,      -1 },
    { 0x10, EZ_IN_SCRATCH_DOWN,    -1 },
    { 0x11, EZ_IN_PEDAL,           -1 },
    /* Player two. */
    { 0x12, EZ_IN_P2_KEY1,         -1 },
    { 0x13, EZ_IN_P2_KEY2,         -1 },
    { 0x14, EZ_IN_P2_KEY3,         -1 },
    { 0x15, EZ_IN_P2_KEY4,         -1 },
    { 0x16, EZ_IN_P2_KEY5,         -1 },
    { 0x17, EZ_IN_P2_SCRATCH_UP,   -1 },
    { 0x18, EZ_IN_P2_SCRATCH_DOWN, -1 },
    { 0x19, EZ_IN_P2_PEDAL,        -1 },
    /* The operator pair, for completeness: no lamp is routed to either, but a
     * slot the tracker never sees would read as permanently up, and the model
     * is meant to be a faithful copy of the table rather than of the lamps. */
    { 0x01, EZ_IN_TEST,            -1 },
    { 0x02, EZ_IN_SERVICE,         -1 }
};

#define SLOT_COUNT ((int)(sizeof(g_slots) / sizeof(g_slots[0])))

/* ---- bring-up ----------------------------------------------------------- */

int ez2_lights_open(const char *cfg_path)
{
    char path[512];
    int  bad = 0, r;

    ez2_lamps_init(&g_lamps);
    if (ezCabinetPresent())
        ez2_lamps_reset(&g_lamps);
    ez2_lampcfg_defaults(&g_cfg);
    memset(g_last, -1, sizeof(g_last));
    g_bound   = 0;
    g_devices = 0;
    g_ready   = 1;

    if (!cfg_path) {
        if (!ez2_lampcfg_path(path, sizeof(path)))
            return 0;
        cfg_path = path;
    }

    r = ez2_lampcfg_load(cfg_path, &g_cfg, &bad);
    if (r < 0 && r != EZ2_LAMPCFG_ABSENT) {
        fprintf(stderr, "lights: %s could not be read\n", cfg_path);
        return 0;
    }
    if (r >= 0 && bad)
        fprintf(stderr, "lights: %s line %d names no lamp I know - ignored\n",
                cfg_path, bad);

    g_bound = ez2_lampcfg_count(&g_cfg);
    if (g_bound == 0) {
        /* NOTHING BOUND - no file, or one that names nothing. The cabinet's
         * own I/O bridge (EZ2USB/ez2_hid_bridge.ino) is one HID device with
         * an output report of exactly 24 one-bit LED usages, 1..24, and the
         * sketch's cheat sheet says which lamp each is: LED 1-5 P1 1-5, 6 P1
         * turntable, 7-11 P2 1-5, 12 P2 turntable, 13/14 the STARTs, 15-18
         * the effectors, 19 the neons, 20/21 red L/R, 22/23 blue L/R, 24
         * spare. That shape is specific enough to bind on sight - the
         * cabinet ran dark for want of a lights.ini (the owner, 2026-09-05)
         * - and the binding is written out as lights.ini so it can be read
         * and edited like one a person made. Any other board stays unbound:
         * an index guessed wrong drives an unknown lamp. */
        static const int kBridge[24] = {
            EZ2_LAMP_P1_1, EZ2_LAMP_P1_2, EZ2_LAMP_P1_3, EZ2_LAMP_P1_4, EZ2_LAMP_P1_5,
            EZ2_LAMP_P1_TT,
            EZ2_LAMP_P2_1, EZ2_LAMP_P2_2, EZ2_LAMP_P2_3, EZ2_LAMP_P2_4, EZ2_LAMP_P2_5,
            EZ2_LAMP_P2_TT,
            EZ2_LAMP_P1_START, EZ2_LAMP_P2_START,
            EZ2_LAMP_EFFECT1, EZ2_LAMP_EFFECT2, EZ2_LAMP_EFFECT3, EZ2_LAMP_EFFECT4,
            EZ2_LAMP_NEON,
            EZ2_LAMP_RED_L, EZ2_LAMP_RED_R, EZ2_LAMP_BLUE_L, EZ2_LAMP_BLUE_R,
            -1
        };
        EzLightDevice devs[8];
        int nd, i, found = 0;

        g_devices = ezLightsOpen();
        nd = g_devices > 0 ? ezLightDevices(devs, 8) : 0;
        for (i = 0; i < nd && !found; i++) {
            int o, ok = devs[i].outputs == 24;

            for (o = 0; ok && o < 24; o++) {
                int page = 0, usage = 0;
                if (!ezLightOutputUsage(devs[i].key, o, &page, &usage) ||
                    page != 0x08 || usage != o + 1)
                    ok = 0;
            }
            if (!ok)
                continue;
            for (o = 0; o < 24; o++)
                if (kBridge[o] >= 0)
                    ez2_lampcfg_bind(&g_cfg, kBridge[o], devs[i].key, o);
            found = 1;
            g_bound = ez2_lampcfg_count(&g_cfg);
            fprintf(stderr, "lights: the cabinet's I/O bridge (%s, %s) - %d lamps "
                            "bound by its LED table\n", devs[i].key, devs[i].name, g_bound);
            if (ez2_lampcfg_save(cfg_path, &g_cfg))
                fprintf(stderr, "lights: written to %s\n", cfg_path);
        }
        if (!found) {
            g_devices = 0;
            return 0;                   /* no lamps on this machine */
        }
        return g_bound;
    }

    g_devices = ezLightsOpen();
    if (g_devices <= 0) {
        g_devices = 0;
        return 0;
    }
    return g_bound;
}

void ez2_lights_close(void)
{
    if (!g_ready)
        return;
    ez2_lamps_clear(&g_lamps);
    if (g_devices > 0) {
        /* Push the dark state before the devices go, so the write happens
         * while there is still something to write to. */
        int c;

        for (c = 0; c < EZ2_LAMP_CHANNELS; c++) {
            const ez2_lampbind *b = &g_cfg.light[c];

            if (b->device[0] && b->output >= 0)
                ezLightSet(b->device, b->output, 0.0f);
        }
        ezLightsFlush();
        ezLightsClose();
    }
    g_devices = 0;
    g_bound   = 0;
    g_ready   = 0;
}

/* ---- what the caller tells us ------------------------------------------- */

void ez2_lights_screen(int screen)   { g_screen = screen; }
void ez2_lights_players(int p1, int p2) { g_p1 = p1; g_p2 = p2; }
void ez2_lights_credit(int enough)   { g_credit = enough; }
static int g_title_seated, g_title_restart;
static int g_fx_live, g_fx_page, g_fx_v[4];
void ez2_lights_title_seated(int seated) { g_title_seated = seated; }
/* Latched until a tick consumes it: the loop's 60 Hz gate can skip a call. */
void ez2_lights_title_restart(void) { g_title_restart = 1; }
/* The title's beat clock - TitleDirector's pump, rebuilt with the screen. */
static unsigned int g_title_t0, g_title_beats;
void ez2_lights_select_fx(int page, const int v[4])
{
    g_fx_live = 1;                       /* until the next tick consumes it */
    g_fx_page = page;
    memcpy(g_fx_v, v, sizeof g_fx_v);
}
static unsigned char g_auto[EZ2_LAMP_SLOTS];
void ez2_lights_auto(int slot, int down)
{
    if (slot >= 0 && slot < EZ2_LAMP_SLOTS)
        g_auto[slot] = down != 0;
}
static int g_ready_pulse, g_beat_on = -1;
void ez2_lights_ready(int on)        { g_ready_pulse = on; }
void ez2_lights_beat(int on)
{
    if (on != g_beat_on) {
        g_beat_on = on;
        ez2_lamps_set(&g_lamps, 4, on);
    }
}

void ez2_lights_mode(int mode, int both_banks)
{
    g_mode       = mode;
    g_both_banks = both_banks;
}

ez2_lamps *ez2_lights_model(void) { return &g_lamps; }
int ez2_lights_bound(void)        { return g_bound; }
int ez2_lights_devices(void)      { return g_devices; }

/* ---- the frame ---------------------------------------------------------- */

/* The stage-setup routing, from MainGameDirector's own block (src/maingame.cpp
 * around 0x46dba0's caller): the shared bank always, then each player's row if
 * that seat is in the game - or both rows, whoever is seated, in the four modes
 * one player plays across both panels (update2 @0x4249e0). Teardown hands the same three functions a zero,
 * which is what every screen's exit does.
 *
 * The LIGHTING TEST page arms all three unconditionally - TestLighting's ctor
 * @0x476020 calls m4189e0(1), m418a50(1) and m418af0(1) with no test at all,
 * which is right for a page whose job is to prove every lamp works whether or
 * not anyone has joined. */
static void set_routing(int screen)
{
    int play = (screen == EZ2_LIGHTS_PLAY);
    int test = (screen == EZ2_LIGHTS_TEST);

    ez2_lamps_route(&g_lamps, EZ2_LAMP_ROUTE_KEY67, play || test);
    ez2_lamps_route(&g_lamps, EZ2_LAMP_ROUTE_P1, test || (play && (g_p1 || g_both_banks)));
    ez2_lamps_route(&g_lamps, EZ2_LAMP_ROUTE_P2, test || (play && (g_p2 || g_both_banks)));
}

/* EZ2_TRACE_LAMPS: every lamp that changes, for the tests. */
static void trace_lamps(void)
{
    static int on = -1, was[EZ2_LAMP_PORTS];
    int c;

    if (on < 0)
        on = getenv("EZ2_TRACE_LAMPS") != 0;
    for (c = 0; on && c < EZ2_LAMP_CHANNELS; c++)
        if (((was[c / 8] >> c % 8) & 1) != (ez2_lamps_get(&g_lamps, c) != 0) && ez2_lamp_name(c))
            printf("lamp: %u %s %s\n", ezTimeMs(), ez2_lamp_name(c), ez2_lamps_get(&g_lamps, c) ? "on" : "off");
    for (c = 0; on && c < EZ2_LAMP_PORTS; c++)
        was[c] = ez2_lamps_port(&g_lamps, c);
}

void ez2_lights_frame(int advance)
{
    static unsigned added_seen;
    int i, c;

    if (!g_ready)
        return;
    /* A board that came back (the cabinet's bridge re-enumerating) has a new
     * HID handle: the old one writes nowhere, and the lamps stayed dark until
     * a restart (PERF-REVIEW.md P12). */
    if (ezPadAddedCount() != added_seen) {
        added_seen = ezPadAddedCount();
        if (g_bound > 0) {
            g_devices = ezLightsOpen();
            if (g_devices < 0)
                g_devices = 0;
            memset(g_last, -1, sizeof(g_last));   /* every lamp sent again */
        }
    }

    /* The press trackers, from the port's polled levels - the PHYSICAL ones: a
     * lamp is on the panel its button is on. ezInputDown answers after the
     * seat swap, which left a lone player on the 2P side with no key lamp. */
    for (i = 0; i < SLOT_COUNT; i++) {
        int down = 0;

        if (g_slots[i].channel_a >= 0 && ez2_input_down_raw(g_slots[i].channel_a))
            down = 1;
        if (!down && g_slots[i].channel_b >= 0 && ez2_input_down_raw(g_slots[i].channel_b))
            down = 1;
        if (g_screen == EZ2_LIGHTS_PLAY && g_auto[(int)g_slots[i].slot])
            down = 1;
        ez2_lamps_track(&g_lamps, g_slots[i].slot, down);
    }

    /* The routing follows the screen, and only changes when the screen does -
     * setChannel is a state change in the original too, made at stage setup
     * and undone at teardown, not re-made every tick. */
    if (g_screen != g_screen_at) {
        set_routing(g_screen);
        if (g_screen != EZ2_LIGHTS_PLAY)
            memset(g_auto, 0, sizeof g_auto);
        /* A new title is a new TitleDirector, and its ctor starts the beat
         * afresh (KSongPlayerBase::start zeroes the countdown, so the first
         * step fires at once). */
        g_title_t0      = ezTimeMs();
        g_title_beats   = 0;
        g_title_restart = 0;
        /* The play screen's neon is set only on a change; whatever the last
         * screen left on output 4 must not look like no change. */
        g_beat_on = -1;
        g_lamps.fx_page = 0;             /* no closing flash for a layer left up */
        if (g_screen == EZ2_LIGHTS_DARK)
            ez2_lamps_set_all(&g_lamps, 0);
        g_screen_at = g_screen;
    } else if (g_screen == EZ2_LIGHTS_PLAY) {
        /* A seat can join mid-screen; the routing has to follow. */
        set_routing(g_screen);
    }

    /* The shapes are 60 Hz frame counters - see the header - so they step only
     * on a tick. Everything else in this function runs every call. */
    switch (advance ? g_screen : -1) {
    case EZ2_LIGHTS_TITLE: {
        /* tickLamps then updateTitleStartLamps, titleupdate.cpp:205-206.
         * The port ran the mode select's alternate blink here: "attract
         * mode lights are not accurate" (the owner, 2026-09-05).
         *
         * TitleSong::step @0x44deb0 raises m_strobe every 405.4054 ms on the
         * pump thread; tickLamps sees at most one raise a frame however many
         * beats landed in between. Beat k is due at k * 60000/148 ms. */
        unsigned int due = (unsigned int)((double)(ezTimeMs() - g_title_t0) *
                                          148.0 / 60000.0) + 1;
        int strobe = due > g_title_beats;

        if (strobe)
            g_title_beats = due;
        ez2_lamps_title(&g_lamps, g_title_seated, strobe, g_title_restart);
        g_title_restart = 0;
        ez2_lamps_start(&g_lamps, g_credit, g_p1, g_p2);
        break;
    }
    case EZ2_LIGHTS_MODESELECT:
        ez2_lamps_blink(&g_lamps, g_p1, g_p2);
        ez2_lamps_start(&g_lamps, g_credit, g_p1, g_p2);
        break;
    case EZ2_LIGHTS_SELECT:
        ez2_lamps_select_blink(&g_lamps, g_both_banks, g_p1, g_p2);
        /* and keys 2 and 4 follow their buttons for a joined seat, in every
         * mode but the four radio ones, whose handlers have no such block */
        if (g_p1 && !(g_mode >= 6 && g_mode <= 9)) {
            ez2_lamps_set(&g_lamps, EZ2_LAMP_P1_2, ez2_input_down_raw(EZ_IN_KEY2));
            ez2_lamps_set(&g_lamps, EZ2_LAMP_P1_4, ez2_input_down_raw(EZ_IN_KEY4));
        }
        if (g_p2 && !(g_mode >= 6 && g_mode <= 9)) {
            ez2_lamps_set(&g_lamps, EZ2_LAMP_P2_2, ez2_input_down_raw(EZ_IN_P2_KEY2));
            ez2_lamps_set(&g_lamps, EZ2_LAMP_P2_4, ez2_input_down_raw(EZ_IN_P2_KEY4));
        }
        if (g_fx_live)
            ez2_lamps_select_fx(&g_lamps, g_fx_page, g_fx_v);
        g_fx_live = 0;
        ez2_lamps_start(&g_lamps, g_credit, g_p1, g_p2);
        break;
    case EZ2_LIGHTS_PLAY:
        /* `chart0.f210 == 1 && chart0.f8 >= 0xcd` - the pulse is the READY
         * count's, not the song's; `if (m_f2d != 0) setPlayerLamps(0)`
         * once the count has latched. */
        if (g_ready_pulse)
            ez2_lamps_battle_pulse(&g_lamps, g_mode, g_p1, g_p2);
        else
            ez2_lamps_player(&g_lamps, g_mode, g_p1, g_p2, 0);
        break;
    default:
        break;
    }

    /* applyOutputs @0x40c940 - the routed slots over the top of whatever the
     * screen set, which is the order tick @0x40cc90 does it in. */
    ez2_lamps_apply(&g_lamps);
    trace_lamps();

    /* And out at the cabinet, port by port, which is literally what the next
     * four lines of tick @0x40cc90 are:
     *
     *     writes `flags` to ports 0x100..0x103
     *
     * The original machine's card (platform/common/ezcabinet.c); on a PC there
     * is none and this is one question. */
    if (ezCabinetPresent()) {
        for (i = 0; i < EZ2_LAMP_PORTS; i++)
            ezCabinetWrite(0x100 + i, ez2_lamps_port(&g_lamps, i));
    }

    if (g_devices <= 0)
        return;

    for (c = 0; c < EZ2_LAMP_CHANNELS; c++) {
        const ez2_lampbind *b = &g_cfg.light[c];
        int on;

        if (!b->device[0] || b->output < 0)
            continue;
        on = ez2_lamps_get(&g_lamps, c);
        if (g_last[c] == (signed char)on)
            continue;
        g_last[c] = (signed char)on;
        ezLightSet(b->device, b->output, on ? 1.0f : 0.0f);
    }
    ezLightsFlush();
}
