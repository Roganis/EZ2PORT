/* The cabinet's lamps: the model, the bindings and the HID report builder.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Every expectation here comes from a matched function's own constants, named
 * in the check's text, so a regression says which one it broke. Nothing in
 * this file touches a device: a descriptor is a byte string and a binding is
 * text, which is the whole reason both are in ez2core.
 */
#include "../ez2/lamps.h"
#include "../ez2/lampcfg.h"
#include "../ez2/hidout.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

/* ---- the channel map ---------------------------------------------------- */

static void test_channels(void)
{
    ez2_lamps l;

    ez2_lamps_init(&l);

    /* setOutput @0x40c780: channel c is bit c%8 of word c/8, and tick @0x40cc90
     * pushes word i at port 0x100 + i. */
    ez2_lamps_set(&l, EZ2_LAMP_RED_L, 1);
    check(ez2_lamps_port(&l, 0) == 0x01, "channel 0 is bit 0 of port 0x100");
    ez2_lamps_set(&l, EZ2_LAMP_NEON, 1);
    check(ez2_lamps_port(&l, 0) == 0x11, "the neon is bit 4 of the same port");
    ez2_lamps_set(&l, EZ2_LAMP_P1_START, 1);
    check(ez2_lamps_port(&l, 1) == 0x01, "P1 START is bit 0 of port 0x101");
    ez2_lamps_set(&l, EZ2_LAMP_P1_TT, 1);
    check(ez2_lamps_port(&l, 2) == 0x20, "the P1 turntable is bit 5 of 0x102");
    ez2_lamps_set(&l, EZ2_LAMP_P2_TT, 1);
    check(ez2_lamps_port(&l, 3) == 0x20, "and P2's the same bit of 0x103");

    ez2_lamps_set(&l, EZ2_LAMP_NEON, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_NEON) == 0 &&
          ez2_lamps_get(&l, EZ2_LAMP_RED_L) == 1,
          "clearing one channel leaves its neighbours alone");

    /* This is the map 2EZConfig's DJ output tables decode, bit for bit. */
    check(ez2_lamp_from_name("P1 Turntable") == EZ2_LAMP_P1_TT &&
          ez2_lamp_from_name("neons") == EZ2_LAMP_NEON &&
          ez2_lamp_from_name("Effector 4") == EZ2_LAMP_EFFECT4 &&
          ez2_lamp_from_name("Blue Lamp R") == EZ2_LAMP_BLUE_R,
          "the names are 2EZConfig's, and resolve case-insensitively");
    check(ez2_lamp_from_name("P3 Start") == -1 &&
          ez2_lamp_name(0x16) == 0,
          "a name nothing owns resolves to nothing, and so does a bare bit");

    /* setFlags @0x40c7d0 sets each word to SEVEN, not to 0xff. */
    ez2_lamps_set_all(&l, 1);
    check(ez2_lamps_port(&l, 0) == 7 && ez2_lamps_port(&l, 3) == 7,
          "setFlags @0x40c7d0 writes 7 to every word, not 0xff");
    ez2_lamps_set_all(&l, 0);
    check(ez2_lamps_port(&l, 0) == 0 && ez2_lamps_port(&l, 3) == 0,
          "and 0 on the way out, which is what every teardown calls");

    /* resetInputState @0x40c820 raises bits 6 and 7 of words 2 and 3. */
    ez2_lamps_reset(&l);
    check(ez2_lamps_port(&l, 2) == 0xc0 && ez2_lamps_port(&l, 3) == 0xc0 &&
          ez2_lamps_port(&l, 0) == 0,
          "resetInputState @0x40c820 raises bits 6 and 7 of words 2 and 3");
}

/* ---- routing and the claim rule ----------------------------------------- */

static void test_routing(void)
{
    ez2_lamps l;

    ez2_lamps_init(&l);
    check(l.channel[0x0a] == -1 && l.channel[0x12] == -1,
          "bindButtons @0x418c90 leaves every one of the 26 slots unrouted");

    /* m418a50 @0x418a50: slots 0x0a..0x10 onto 0x10..0x15, and 0x0f AND 0x10
     * both onto 0x15 - two scratch directions, one turntable lamp. */
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 1);
    check(l.channel[0x0a] == EZ2_LAMP_P1_1 && l.channel[0x0e] == EZ2_LAMP_P1_5,
          "m418a50 maps P1's five keys onto lamps 0x10..0x14");
    check(l.channel[0x0f] == EZ2_LAMP_P1_TT && l.channel[0x10] == EZ2_LAMP_P1_TT,
          "and BOTH scratch directions onto the one turntable lamp 0x15");

    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P2, 1);
    check(l.channel[0x17] == EZ2_LAMP_P2_TT && l.channel[0x18] == EZ2_LAMP_P2_TT,
          "m418af0 @0x418af0 repeats it for P2's pair onto 0x1d");

    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_KEY67, 1);
    check(l.channel[0x06] == EZ2_LAMP_EFFECT1 && l.channel[0x09] == EZ2_LAMP_EFFECT4,
          "m4189e0 @0x4189e0 maps slots 6..9 - the .gds's keys six and seven "
          "of each side - onto the four shared lamps");

    /* routeOutputs @0x418c10 and m418b90 @0x418b90 are the key-only halves. */
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P2, 0);
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P2_KEYS, 1);
    check(l.channel[0x16] == EZ2_LAMP_P2_5 && l.channel[0x17] == -1,
          "routeOutputs @0x418c10 takes the five keys and NOT the turntable");

    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 0);
    check(l.channel[0x0a] == -1 && l.channel[0x0f] == -1,
          "and a zero unhooks the group, which is what a teardown passes");
}

/* The song select's effector row (ez2_lamps_select_fx). */
static void test_select_fx(void)
{
    ez2_lamps l;
    static const int none[4] = { 0, 0, 0, 0 }, two[4] = { 0, 0, 5, 0 };
    static const int cv2[4] = { 1, 0, 1, 0 };
    int i, dark = 0, lit = 0, others = 0, solid = 1, blink = 0, flashes = 0, was = 0;

#define FX(n) ez2_lamps_get(&l, EZ2_LAMP_EFFECT1 + (n) - 1)
    ez2_lamps_init(&l);
    for (i = 0; i < 60; i++) {
        ez2_lamps_select_fx(&l, 0, none);
        if (FX(1)) lit++; else dark++;
        others += FX(2) + FX(3) + FX(4);
    }
    check(dark == 30 && lit == 30 && others == 0,
          "the layer down: effector 1 blinks, thirty ticks of sixty, alone");
    for (i = 0; i < 60; i++) {
        ez2_lamps_select_fx(&l, 1, two);
        solid = solid && FX(1) && FX(3);
        blink += FX(2);
    }
    check(solid && blink == 30, "the layer up: an option that is set is lit, one that is not blinks");
    for (i = 0; i < 15; i++) {
        ez2_lamps_select_fx(&l, 0, none);
        if (FX(1) && FX(4) && !was) flashes++;
        was = FX(4);
    }
    ez2_lamps_select_fx(&l, 0, none);
    check(flashes == 3 && !FX(1) && !FX(4), "closing it flashes all four three times");
    ez2_lamps_select_fx(&l, -1, cv2);
    check(FX(1) && !FX(2) && FX(3) && !FX(4), "CV2Mix's four dials are lit where they are set");
#undef FX
}

static void test_claim(void)
{
    ez2_lamps l;

    ez2_lamps_init(&l);
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 1);

    /* applyOutputs @0x40c940's asymmetry. Slot 0x0f held and slot 0x10 up,
     * both on channel 0x15: the held one must win however they are ordered,
     * because it claims the channel and the released one does not. */
    ez2_lamps_track(&l, 0x0f, 1);
    ez2_lamps_track(&l, 0x10, 0);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_TT) == 1,
          "applyOutputs: one scratch direction alone lights the turntable lamp");

    ez2_lamps_init(&l);
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 1);
    ez2_lamps_track(&l, 0x0f, 0);
    ez2_lamps_track(&l, 0x10, 1);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_TT) == 1,
          "and so does the OTHER one, though it is the later slot - the claim "
          "is recorded on the driving path only");

    ez2_lamps_track(&l, 0x10, 0);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_TT) == 0,
          "with neither held the lamp goes out");

    /* An unrouted slot must not touch anything. */
    ez2_lamps_init(&l);
    ez2_lamps_track(&l, 0x0a, 1);
    ez2_lamps_set(&l, EZ2_LAMP_P1_1, 1);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) == 1,
          "an UNROUTED slot leaves a lamp the screen set alone (channel -1)");
}

static void test_tracker(void)
{
    ez2_lamps l;

    ez2_lamps_init(&l);
    check(l.state[0x0a] == EZ2_LAMP_UP, "a slot starts idle");
    ez2_lamps_track(&l, 0x0a, 1);
    check(l.state[0x0a] == EZ2_LAMP_PRESSED, "first frame down is PRESSED (2)");
    ez2_lamps_track(&l, 0x0a, 1);
    check(l.state[0x0a] == EZ2_LAMP_HELD, "the next is HELD (3)");
    ez2_lamps_track(&l, 0x0a, 0);
    check(l.state[0x0a] == EZ2_LAMP_RELEASED, "letting go is RELEASED (1)");
    ez2_lamps_track(&l, 0x0a, 0);
    check(l.state[0x0a] == EZ2_LAMP_UP, "and then idle again - tick @0x40cc90");
}

/* ---- the screens -------------------------------------------------------- */

static void test_player_lamps(void)
{
    ez2_lamps l;

    /* setPlayerLamps @0x41bd20, first arm: modes 4/5/8/9 light both rows
     * whether or not the seat is occupied. */
    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 5, 0, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) && ez2_lamps_get(&l, EZ2_LAMP_P2_5) &&
          ez2_lamps_get(&l, EZ2_LAMP_P1_TT),
          "modes 4/5/8/9 light both rows with nobody in either seat");
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) == 0,
          "mode 5 leaves the shared bank alone");

    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 8, 0, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) && ez2_lamps_get(&l, EZ2_LAMP_EFFECT4),
          "mode 8 - and only mode 8 - adds the four shared lamps, which is "
          "what the original's `mode != 4 && mode == 8` decides");

    /* Second arm: an occupied seat only, and mode 0 holds the turntable back. */
    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 0, 1, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) && !ez2_lamps_get(&l, EZ2_LAMP_P2_1),
          "mode 0 lights only the seat that has a player in it");
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_TT) == 0,
          "and mode 0 alone holds the turntable lamp back");

    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 2, 1, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_TT) == 1,
          "mode 2 does not");

    /* Third arm: seven keys a side, two of the shared bank each. */
    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 3, 1, 1, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) && ez2_lamps_get(&l, EZ2_LAMP_EFFECT2) &&
          ez2_lamps_get(&l, EZ2_LAMP_EFFECT3) && ez2_lamps_get(&l, EZ2_LAMP_EFFECT4),
          "modes 3 and 7 give P1 lamps 0xa,0xb and P2 0xc,0xd - a 7-key layout");

    ez2_lamps_init(&l);
    ez2_lamps_player(&l, 3, 1, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT3) == 0,
          "and only for the seat that is occupied");

    /* Anything else falls through and touches nothing. */
    ez2_lamps_init(&l);
    ez2_lamps_set(&l, EZ2_LAMP_P1_1, 1);
    ez2_lamps_player(&l, 99, 1, 1, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) == 1,
          "an unknown mode leaves the lamps exactly as they were");
}

static void test_blinks(void)
{
    ez2_lamps l;
    int i, on = 0, off = 0;

    /* blinkAlternateLamps @0x44b330: thirty-tick counter, fifteen on, and the
     * shared bank held down on both arms. */
    ez2_lamps_init(&l);
    for (i = 0; i < 30; i++) {
        ez2_lamps_blink(&l, 1, 1);
        if (ez2_lamps_get(&l, EZ2_LAMP_P1_1))
            on++;
        else
            off++;
    }
    check(on == 15 && off == 15,
          "blinkAlternateLamps @0x44b330 is 15 frames on of 30");
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) == 0,
          "and holds the 0xa..0xd bank down throughout");

    ez2_lamps_init(&l);
    ez2_lamps_blink(&l, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) == 0 &&
          ez2_lamps_get(&l, EZ2_LAMP_P2_1) == 1,
          "an empty seat does not blink");
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_2) == 0,
          "and it is every OTHER lamp - 0x10, 0x12, 0x14 - not the whole row");

    /* SongSelectDirector::update2 @0x446540 is a DIFFERENT blink: sixty ticks,
     * thirty on, no shared bank. */
    ez2_lamps_init(&l);
    on = off = 0;
    for (i = 0; i < 60; i++) {
        ez2_lamps_select_blink(&l, 0, 1, 1);
        if (ez2_lamps_get(&l, EZ2_LAMP_P1_1))
            on++;
        else
            off++;
    }
    check(on == 30 && off == 30,
          "the select screen's blink @0x446540 is 30 of 60 - not the same "
          "counter as the mode select's");

    ez2_lamps_init(&l);
    ez2_lamps_select_blink(&l, 1, 0, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) && ez2_lamps_get(&l, EZ2_LAMP_P2_1),
          "and ClubMix/SpaceMix/10RadioMix/14RadioMix light both rows with "
          "neither seat joined");
}

static void test_start_lamps(void)
{
    ez2_lamps l;

    /* updateStartLamps @0x44b2c0: with credit, a lamp lights for a seat that
     * has NOT joined. It is an invitation, so the sense is inverted. */
    ez2_lamps_init(&l);
    ez2_lamps_start(&l, 1, 0, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_START) &&
          ez2_lamps_get(&l, EZ2_LAMP_P2_START),
          "with credit and nobody joined, both START lamps invite");

    ez2_lamps_start(&l, 1, 1, 0);
    check(!ez2_lamps_get(&l, EZ2_LAMP_P1_START) &&
          ez2_lamps_get(&l, EZ2_LAMP_P2_START),
          "a seat that has joined stops inviting");

    ez2_lamps_start(&l, 0, 0, 0);
    check(!ez2_lamps_get(&l, EZ2_LAMP_P1_START) &&
          !ez2_lamps_get(&l, EZ2_LAMP_P2_START),
          "and below the coins-per-credit setting both are dark");
}

static void test_battle_pulse(void)
{
    ez2_lamps l;
    int i, on = 0;

    /* BattleMode::update2 @0x41c660: sixty-tick counter, lit below 40. */
    ez2_lamps_init(&l);
    for (i = 0; i < 60; i++) {
        ez2_lamps_battle_pulse(&l, 5, 1, 1);
        if (ez2_lamps_get(&l, EZ2_LAMP_P1_1))
            on++;
    }
    check(on == 40,
          "BattleMode's intro pulse @0x41c660 is 40 lit of 60");
}

/* The ordering the in-game screen depends on: tick @0x40cc90 runs the screen's
 * update2 FIRST and applyOutputs @0x40c940 after it, so a channel that is
 * routed has its screen-set value overwritten every tick by the button. The
 * pulse and the key lamps do not fight - the button wins on a routed channel,
 * and the pulse keeps whatever is not routed. Getting this backwards would
 * make a held key flicker at the pulse's rate. */
static void test_screen_then_routing(void)
{
    ez2_lamps l;

    ez2_lamps_init(&l);
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 1);

    /* The pulse says dark; the key is held. */
    ez2_lamps_player(&l, 5, 1, 1, 0);
    ez2_lamps_track(&l, 0x0a, 1);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) == 1,
          "a held key lights its lamp even while the screen's pulse is off - "
          "applyOutputs runs after update2");

    /* The pulse says lit; the key is not held. */
    ez2_lamps_init(&l);
    ez2_lamps_route(&l, EZ2_LAMP_ROUTE_P1, 1);
    ez2_lamps_player(&l, 5, 1, 1, 1);
    ez2_lamps_track(&l, 0x0a, 0);
    ez2_lamps_apply(&l);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1) == 0,
          "and an unheld key darkens it again - the routing owns the channel");

    /* An UNROUTED channel keeps what the screen gave it. Mode 5's row includes
     * the turntable lamps, and only the P1 group is routed here. */
    check(ez2_lamps_get(&l, EZ2_LAMP_P2_1) == 1,
          "while a channel nothing routes keeps the screen's value");
}

/* ---- the bindings ------------------------------------------------------- */

static void test_bindings(void)
{
    ez2_lampcfg c;
    int bad = 0, n;
    static const char ini[] =
        "; a comment\n"
        "[Lights]\n"
        "P1 1         = 0810:e501, 0\n"
        "P1 Turntable = 0810:e501, 5\n"
        "Neons        = 1ccf:8048#1, 16   ; the second board\n";

    ez2_lampcfg_defaults(&c);
    check(ez2_lampcfg_count(&c) == 0,
          "nothing is bound by default - an invented output index would drive "
          "an unknown lamp on somebody's cabinet");

    n = ez2_lampcfg_parse(ini, sizeof(ini) - 1, &c, &bad);
    check(n == 3 && bad == 0, "three lamps bind and every line is understood");
    check(strcmp(c.light[EZ2_LAMP_P1_1].device, "0810:e501") == 0 &&
          c.light[EZ2_LAMP_P1_1].output == 0,
          "a lamp keeps its device and its output index");
    check(strcmp(c.light[EZ2_LAMP_NEON].device, "1ccf:8048#1") == 0 &&
          c.light[EZ2_LAMP_NEON].output == 16,
          "the #n suffix picks the n-th identical board, and a trailing "
          "comment is not part of the value");
    check(c.light[EZ2_LAMP_P1_TT].output == 5,
          "a name with a space in it is a key, not two tokens");

    /* A typo has to be reported. A binding that silently does nothing is the
     * failure a person cannot debug from outside the program. */
    ez2_lampcfg_defaults(&c);
    n = ez2_lampcfg_parse("[Lights]\nP1 Turntabel = 0810:e501, 5\n",
                          35, &c, &bad);
    check(n == 0 && bad == 2, "a misspelled lamp is reported by line number");

    ez2_lampcfg_defaults(&c);
    n = ez2_lampcfg_parse("[Lights]\nNeons = 0810:e501\n", 27, &c, &bad);
    check(n == 0 && bad == 2, "and so is a binding with no output index");
}

static void test_binding_roundtrip(void)
{
    ez2_lampcfg a, b;
    char buf[4096];
    int need, bad = 0;

    ez2_lampcfg_defaults(&a);
    ez2_lampcfg_bind(&a, EZ2_LAMP_P1_1, "0810:e501", 0);
    ez2_lampcfg_bind(&a, EZ2_LAMP_P2_TT, "0810:e501", 11);
    ez2_lampcfg_bind(&a, EZ2_LAMP_NEON, "0810:e501", 16);

    need = ez2_lampcfg_format(&a, buf, sizeof(buf));
    check(need > 0 && need < (int)sizeof(buf), "the file formats into a buffer");

    ez2_lampcfg_defaults(&b);
    ez2_lampcfg_parse(buf, strlen(buf), &b, &bad);
    check(bad == 0, "and reads back with no line it cannot understand");
    check(memcmp(&a, &b, sizeof(a)) == 0,
          "a written binding set round-trips exactly");

    ez2_lampcfg_bind(&a, EZ2_LAMP_NEON, 0, -1);
    check(ez2_lampcfg_count(&a) == 2, "and a lamp can be unbound again");
}

/* ---- the HID report descriptor ------------------------------------------ */

/* A lighting board of the shape these actually take: one output report of
 * sixteen Button usages, one bit each. This is the case 2EZConfig's flat index
 * has to agree with, because it is what every EZ2/IIDX-style board declares.  */
static const unsigned char desc_buttons[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop)   */
    0x09, 0x04,        /* Usage (Joystick)               */
    0xa1, 0x01,        /* Collection (Application)       */
    0x05, 0x09,        /*   Usage Page (Button)          */
    0x19, 0x01,        /*   Usage Minimum (1)            */
    0x29, 0x10,        /*   Usage Maximum (16)           */
    0x15, 0x00,        /*   Logical Minimum (0)          */
    0x25, 0x01,        /*   Logical Maximum (1)          */
    0x75, 0x01,        /*   Report Size (1)              */
    0x95, 0x10,        /*   Report Count (16)            */
    0x91, 0x02,        /*   OUTPUT (Data,Var,Abs)        */
    0xc0               /* End Collection                 */
};

/* The awkward one: an INPUT item first (whose bits must not move the output
 * cursor), then padding (which occupies bits but is not a control), then four
 * lamps, then an 8-bit ranged output - which must land AFTER every button in
 * the flat index, exactly as HidP_GetValueCaps' list does. */
static const unsigned char desc_mixed[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop)   */
    0x09, 0x05,        /* Usage (Game Pad)               */
    0xa1, 0x01,        /* Collection (Application)       */
    0x05, 0x09,        /*   Usage Page (Button)          */
    0x19, 0x01, 0x29, 0x08,
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08,
    0x81, 0x02,        /*   INPUT  - eight buttons in           */
    0x75, 0x04, 0x95, 0x01,
    0x91, 0x01,        /*   OUTPUT (Const) - four bits of padding */
    0x19, 0x01, 0x29, 0x04,
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x04,
    0x91, 0x02,        /*   OUTPUT - four lamps                 */
    0x05, 0x08,        /*   Usage Page (LED)                    */
    0x09, 0x4b,        /*   Usage (Generic Indicator)           */
    0x15, 0x00, 0x26, 0xff, 0x00,
    0x75, 0x08, 0x95, 0x01,
    0x91, 0x02,        /*   OUTPUT - one 8-bit intensity        */
    0xc0
};

static void test_hid_buttons(void)
{
    ez2_hid_outputs o;
    unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
    char label[64];
    int n, len;

    n = ez2_hid_parse(desc_buttons, sizeof(desc_buttons), &o);
    check(n == 16, "sixteen output buttons come out of a sixteen-lamp board");
    check(o.button_count == 16 && o.uses_ids == 0,
          "all of them buttons, and the descriptor declares no report IDs");
    check(o.out[0].usage == 1 && o.out[15].usage == 16,
          "a usage RANGE enumerates, so output 0 is Button 1 and 15 is "
          "Button 16 - which is the flat order 2EZConfig's index means");
    check(o.out[3].bit_offset == 3 && o.out[3].bit_size == 1,
          "and each takes the next bit of the report");

    check(strcmp(ez2_hid_out_label(&o, 2, label, sizeof(label)), "Button 3") == 0,
          "an output labels itself for a binding list");

    /* The report a bound lamp actually produces. */
    ez2_hid_out_set(&o, 0, 1.0f);
    ez2_hid_out_set(&o, 9, 1.0f);
    len = ez2_hid_out_report(&o, 0, buf, sizeof(buf));
    check(len == 2, "sixteen bits is a two-byte report, and no ID byte");
    check(buf[0] == 0x01 && buf[1] == 0x02,
          "outputs 0 and 9 set bit 0 of the first byte and bit 1 of the second");

    ez2_hid_out_clear(&o);
    len = ez2_hid_out_report(&o, 0, buf, sizeof(buf));
    check(len == 2 && buf[0] == 0 && buf[1] == 0,
          "and clearing writes a dark report - what a shutdown owes the cabinet");
}

static void test_hid_mixed(void)
{
    ez2_hid_outputs o;
    unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
    int n, len;

    n = ez2_hid_parse(desc_mixed, sizeof(desc_mixed), &o);
    check(n == 5, "four lamps and one intensity are five bindable outputs");
    check(o.button_count == 4,
          "the constant padding is not a control, and the INPUT item is not "
          "an output - neither is offered for binding");
    check(o.out[0].is_button && !o.out[4].is_button,
          "and the ranged output sorts AFTER every button, which is what "
          "HidP_GetValueCaps' list does and what the flat index depends on");
    check(o.out[0].bit_offset == 4,
          "the four padding bits still occupy the report");
    check(o.out[4].bit_offset == 8 && o.out[4].bit_size == 8 &&
          o.out[4].logical_max == 255,
          "the intensity is the next whole byte, 0..255");

    ez2_hid_out_set(&o, 1, 1.0f);
    ez2_hid_out_set(&o, 4, 0.5f);
    len = ez2_hid_out_report(&o, 0, buf, sizeof(buf));
    check(len == 2, "two bytes: four pad bits, four lamps, one intensity byte");
    check(buf[0] == 0x20, "lamp 1 is bit 5 - the fifth bit of the report");
    check(buf[1] == 128,
          "and a half-set intensity scales across the declared logical range, "
          "the way deviceWriteOutput does");
}

static void test_hid_report_ids(void)
{
    ez2_hid_outputs o;
    unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
    int len;
    static const unsigned char desc[] = {
        0x05, 0x01, 0x09, 0x00, 0xa1, 0x01,
        0x85, 0x02,              /* Report ID (2)          */
        0x05, 0x09,
        0x19, 0x01, 0x29, 0x08,
        0x15, 0x00, 0x25, 0x01,
        0x75, 0x01, 0x95, 0x08,
        0x91, 0x02,              /* OUTPUT - eight lamps   */
        0xc0
    };

    check(ez2_hid_parse(desc, sizeof(desc), &o) == 8, "eight lamps behind an ID");
    check(o.uses_ids == 1 && o.report_count == 1 && o.report[0].id == 2,
          "the report ID is remembered");

    ez2_hid_out_set(&o, 7, 1.0f);
    len = ez2_hid_out_report(&o, 0, buf, sizeof(buf));
    check(len == 2 && buf[0] == 2 && buf[1] == 0x80,
          "and the written report leads with the ID byte, payload after");
}

static void test_hid_junk(void)
{
    ez2_hid_outputs o;
    static const unsigned char truncated[] = { 0x05, 0x01, 0x09 };
    static const unsigned char keyboard[] = {
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
        0x09, 0x01, 0x15, 0x00, 0x25, 0x01,
        0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
        0xc0
    };

    check(ez2_hid_parse(truncated, sizeof(truncated), &o) == EZ2_HID_ERR_DESC,
          "an item running off the end is refused, not read past");
    check(ez2_hid_parse(keyboard, sizeof(keyboard), &o) == 0 &&
          o.report_count == 0,
          "a device with no outputs reports none - a binding list must not "
          "offer a mouse");
    check(ez2_hid_parse(0, 0, &o) == EZ2_HID_ERR_ARG, "and a null is an error");
}

/* TitleDirector::tickLamps @0x44e050 with TitleSong::step's beat (decomp
 * dbfae60): the neon for eight frames a beat, the step when it goes out, two
 * beats a picture, four pictures a cycle. */
static void title_frame(ez2_lamps *l, int seated, int strobe, int restart)
{
    ez2_lamps_title(l, seated, strobe, restart);
}

static void test_title_walk(void)
{
    ez2_lamps l;
    int beat, f;
    /* the picture after each beat's neon has gone out, steps 1..8 - step 8
     * shows the all-lit picture for its one frame before the wrap */
    static const int fx[8] = { 1, 0, 0, 0, 0, 1, 1, 1 };
    static const int p1[8] = { 0, 1, 1, 0, 0, 1, 1, 1 };
    static const int p2[8] = { 0, 0, 0, 1, 1, 1, 1, 1 };
    int ok_fx = 1, ok_p1 = 1, ok_p2 = 1;

    ez2_lamps_init(&l);
    title_frame(&l, 0, 0, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) && !ez2_lamps_get(&l, EZ2_LAMP_P1_1) &&
          !ez2_lamps_get(&l, EZ2_LAMP_P2_TT),
          "tickLamps: step 0 is the four effector lamps alone");

    title_frame(&l, 0, 1, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_NEON), "tickLamps: a beat lights the neon (output 4)");
    for (f = 0; f < 6; f++)
        title_frame(&l, 0, 0, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_NEON) && l.title_phase == 0,
          "tickLamps: the neon holds for eight frames and the step waits for it");
    title_frame(&l, 0, 0, 0);
    check(!ez2_lamps_get(&l, EZ2_LAMP_NEON) && l.title_phase == 1,
          "tickLamps: the neon going out moves the step");

    for (beat = 1; beat < 8; beat++) {
        title_frame(&l, 0, 1, 0);
        for (f = 0; f < 7; f++)
            title_frame(&l, 0, 0, 0);
        if (ez2_lamps_get(&l, EZ2_LAMP_EFFECT4) != fx[beat]) ok_fx = 0;
        if (ez2_lamps_get(&l, EZ2_LAMP_P1_TT)   != p1[beat]) ok_p1 = 0;
        if (ez2_lamps_get(&l, EZ2_LAMP_P2_1)    != p2[beat]) ok_p2 = 0;
    }
    check(ok_fx && ok_p1 && ok_p2,
          "tickLamps: effectors, P1 row, P2 row, all - two beats each, then round again");
    check(l.title_phase == 0, "tickLamps: step 8 wraps to 0");

    title_frame(&l, 0, 1, 0);
    for (f = 0; f < 7; f++)
        title_frame(&l, 0, 0, 0);
    title_frame(&l, 0, 1, 0);
    for (f = 0; f < 7; f++)
        title_frame(&l, 0, 0, 0);
    check(ez2_lamps_get(&l, EZ2_LAMP_P1_1), "tickLamps: two beats on, player one's row");
    title_frame(&l, 0, 0, 1);
    check(ez2_lamps_get(&l, EZ2_LAMP_EFFECT1) && !ez2_lamps_get(&l, EZ2_LAMP_P1_1),
          "tickLamps: m_restart == 1 (the first coin) puts the walk back to step 0");
}

int main(void)
{
    test_channels();
    test_routing();
    test_claim();
    test_select_fx();
    test_tracker();
    test_player_lamps();
    test_blinks();
    test_start_lamps();
    test_battle_pulse();
    test_title_walk();
    test_screen_then_routing();
    test_bindings();
    test_binding_roundtrip();
    test_hid_buttons();
    test_hid_mixed();
    test_hid_report_ids();
    test_hid_junk();

    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
