/* The channel resolver: a channel is the OR of its bindings.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * This one links the BACKEND, because the resolver is where a binding name
 * becomes a scancode and a level becomes an event - the half ez2core cannot
 * hold. It opens no window (SDL_VIDEODRIVER=offscreen) and needs no device.
 *
 * WHY IT EXISTS. The old resolver set a channel's level straight from the key
 * event that matched it, which is correct for exactly one binding. With two -
 * which is the normal case the moment a channel can be reached from a keyboard
 * AND a panel - releasing either one released the channel while the other was
 * still held. That is a stuck note, or worse a dropped hold, and it would show
 * up as "the port feels wrong" rather than as anything a person could report.
 */
#include "../platform/platform.h"
#include "../platform/common/ezinput.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static void drain(void)
{
    EzInputEvent ev[32];

    while (ezInputEvents(ev, 32) > 0)
        ;
}

/* How many events came out FOR ONE CHANNEL, and what the last of them said.
 *
 * Filtering by channel is not tidiness. The default map binds `A` to Scratch1,
 * so a test that pressed A and counted every event would see two - its own
 * channel and the default one - and read a correct resolver as broken. It did,
 * the first time this ran. */
static int pump(int channel, int *last_down)
{
    EzInputEvent ev[32];
    int n = ezInputEvents(ev, 32), i, hits = 0;

    for (i = 0; i < n; i++) {
        if (ev[i].channel != channel)
            continue;
        hits++;
        if (last_down)
            *last_down = ev[i].down;
    }
    return hits;
}

static void test_or(void)
{
    const char *two[2] = { "A", "B" };
    int down = -1;

    check(ezBindControls(EZ_IN_KEY1, two, 2) == 2,
          "a channel takes two bindings");
    drain();

    ez2_input_key(SDL_SCANCODE_A, 1, 100);
    check(pump(EZ_IN_KEY1, &down) == 1 && down == 1 && ezInputDown(EZ_IN_KEY1),
          "the first goes down and the channel follows");

    ez2_input_key(SDL_SCANCODE_B, 1, 110);
    check(pump(EZ_IN_KEY1, &down) == 0 && ezInputDown(EZ_IN_KEY1),
          "the SECOND going down is not a second press - the channel was "
          "already down, so no event is emitted");

    /* THE REGRESSION. Releasing one while the other is held must NOT release
     * the channel. */
    ez2_input_key(SDL_SCANCODE_A, 0, 120);
    check(pump(EZ_IN_KEY1, &down) == 0 && ezInputDown(EZ_IN_KEY1),
          "releasing one while the other is HELD leaves the channel down - "
          "this is what the old resolver got wrong");

    ez2_input_key(SDL_SCANCODE_B, 0, 130);
    check(pump(EZ_IN_KEY1, &down) == 1 && down == 0 && !ezInputDown(EZ_IN_KEY1),
          "and letting the last one go releases it, once");
}

/* Both STARTs down: the effector row plays nothing until it comes up. */
static void test_combo(void)
{
    int down = -1, i;

    drain();
    ez2_input_combo_watch(1);
    check(ezInputCombo() == 0, "combo: nothing down");
    ez2_input_channel(EZ_IN_EFFECT4, 1, 100);
    check(pump(EZ_IN_EFFECT4, &down) == 1 && down == 1 && ezInputCombo() == 1,
          "combo: an effector alone is heard as ever");
    ez2_input_channel(EZ_IN_START, 1, 110);
    check(ezInputDown(EZ_IN_EFFECT4) && ezInputDown(EZ_IN_START), "combo: ...and with one START");
    drain();
    ez2_input_channel(EZ_IN_P2_START, 1, 120);
    check(pump(EZ_IN_EFFECT4, &down) == 1 && down == 0 && !ezInputDown(EZ_IN_EFFECT4),
          "combo: the second START lets it go");
    ez2_input_channel(EZ_IN_EFFECT1, 1, 130);
    check(pump(EZ_IN_EFFECT1, 0) == 0 && !ezInputDown(EZ_IN_EFFECT1) && ezInputCombo() == 2,
          "combo: the fourth button is not heard, and the combo is whole");
    ez2_input_channel(EZ_IN_START, 0, 140);
    check(!ezInputDown(EZ_IN_EFFECT1) && !ezInputDown(EZ_IN_EFFECT4) && ezInputCombo() == 1,
          "combo: a START up does not give them back");
    ez2_input_channel(EZ_IN_EFFECT1, 0, 150);
    ez2_input_channel(EZ_IN_EFFECT4, 0, 150);
    check(pump(EZ_IN_EFFECT1, 0) == 0, "combo: nor is their release");
    ez2_input_channel(EZ_IN_P2_START, 0, 160);
    drain();
    ez2_input_channel(EZ_IN_EFFECT1, 1, 170);
    check(pump(EZ_IN_EFFECT1, &down) == 1 && down == 1 && ezInputDown(EZ_IN_EFFECT1), "combo: pressed again they play");
    ez2_input_channel(EZ_IN_EFFECT1, 0, 180);
    drain();
    ez2_input_combo_watch(0);
    for (i = 0; i < 2; i++) {
        ez2_input_channel(EZ_IN_START, !i, 200 + i);
        ez2_input_channel(EZ_IN_P2_START, !i, 200 + i);
        ez2_input_channel(EZ_IN_EFFECT1, !i, 200 + i);
        check(pump(EZ_IN_EFFECT1, &down) == 1 && down == !i && ezInputCombo() == 0,
              "combo: not watched for, every button is heard");
    }
}

static void test_timing(void)
{
    const char *one[1] = { "C" };
    EzInputEvent ev[4];

    ezBindControls(EZ_IN_KEY2, one, 1);
    drain();

    ez2_input_key(SDL_SCANCODE_C, 1, 4321);
    check(ezInputEvents(ev, 4) == 1 && ev[0].time_ms == 4321 &&
          ev[0].channel == EZ_IN_KEY2 && ev[0].down == 1,
          "an event carries the time it ARRIVED, not the frame's - which is "
          "the whole reason judgement takes events");
    ez2_input_key(SDL_SCANCODE_C, 0, 4327);
    check(ezInputEvents(ev, 4) == 1 && ev[0].time_ms == 4327,
          "and so does the release");

    /* TO THE NANOSECOND (BENCHMARK-ROADMAP.md P4): a stamped call carries
     * the device's own time; an unstamped one the milliseconds' worth; and
     * the stamp is one call's, not the next one's. */
    check(ev[0].time_ns == 4327000000ull,
          "unstamped, an event's nanoseconds are its milliseconds'");
    ez2_input_stamp_ns(5000123456ull);
    ez2_input_key(SDL_SCANCODE_C, 1, 5000);
    check(ezInputEvents(ev, 4) == 1 && ev[0].time_ns == 5000123456ull &&
          ev[0].time_ms == 5000,
          "stamped, an event carries the device's nanoseconds");
    ez2_input_key(SDL_SCANCODE_C, 0, 5050);
    check(ezInputEvents(ev, 4) == 1 && ev[0].time_ns == 5050000000ull,
          "and the stamp does not leak into the next call");
}

static void test_repeat(void)
{
    const char *one[1] = { "D" };

    ezBindControls(EZ_IN_KEY3, one, 1);
    drain();

    ez2_input_key(SDL_SCANCODE_D, 1, 200);
    ez2_input_key(SDL_SCANCODE_D, 1, 210);
    ez2_input_key(SDL_SCANCODE_D, 1, 220);
    check(pump(EZ_IN_KEY3, 0) == 1, "a key REPEAT is not a new press");
    ez2_input_key(SDL_SCANCODE_D, 0, 230);
    check(pump(EZ_IN_KEY3, 0) == 1, "and the release is one event");
}

static void test_specs(void)
{
    const char *pad[1]  = { "0810:e501/b3" };
    const char *hat[1]  = { "0810:e501/h0.up" };
    const char *junk[1] = { "0810:e501/b" };
    const char *axis[1] = { "0810:e501/a0" };

    check(ezControlNameValid("S") && ezControlNameValid("/") &&
          ezControlNameValid("Left Ctrl"),
          "key names resolve, punctuation included");
    check(!ezControlNameValid("Semicolon") && !ezControlNameValid(""),
          "and a name SDL does not have is reported rather than bound");

    /* A pad binding is accepted with the device ABSENT - refusing it would
     * delete a player's bindings on the one launch they forgot the
     * controller. */
    check(ezControlNameValid("0810:e501/b3") &&
          ezControlNameValid("0810:e501/h0.up"),
          "a pad binding is valid whether or not the device is plugged in");
    check(!ezControlNameValid("0810:e501/b"),
          "but a malformed one is not");

    check(ezBindControls(EZ_IN_KEY4, pad, 1) == 1 &&
          ezBindControls(EZ_IN_KEY5, hat, 1) == 1,
          "and both bind to a channel with nothing connected");
    check(ezBindControls(EZ_IN_KEY6, junk, 1) == 0,
          "a malformed spec binds nothing");
    check(ezBindControls(EZ_IN_KEY7, axis, 1) == 0,
          "and an AXIS is not a channel binding - a turntable is analog, and "
          "silently accepting it here would give a key that never fires");
}

static void test_analog(void)
{
    check(ezBindAnalog(EZ_TT_P1, "0810:e501/a0"), "a turntable takes an axis");
    check(ezBindAnalog(EZ_TT_P1, "0810:e501/a0:rev"), "reversed");
    check(ezBindAnalog(EZ_TT_P2, "vtt:4"), "the virtual one");
    check(ezBindAnalog(EZ_TT_P1, "mouse/x:8"), "and the mouse");
    check(!ezBindAnalog(EZ_TT_P1, "0810:e501/b3"),
          "but not a button - a wheel bound to a button could not turn");
    check(!ezBindAnalog(EZ_TT_P1, "S"), "nor a key");

    check(ezBindAnalog(EZ_TT_P1, 0) && !ezAnalogBound(EZ_TT_P1),
          "and null unbinds it");
    check(ezAnalogPos(EZ_TT_P1) == 128,
          "an unbound turntable rests at the middle of the encoder's range");
}

/* THE DEBOUNCE: a second edge within the window is chatter and is dropped,
 * the first edge is never delayed, and a change that outlives the window
 * lands when the level is next read. */
static void test_debounce(void)
{
    const char *one[1] = { "D" };
    EzInputEvent ev[8];

    ezBindControls(EZ_IN_KEY3, one, 1);
    drain();
    ezInputDebounce(8);
    ez2_input_key(SDL_SCANCODE_D, 1, 1000);
    check(ezInputEvents(ev, 8) == 1 && ev[0].down == 1 && ev[0].time_ms == 1000,
          "the press lands at once");
    ez2_input_key(SDL_SCANCODE_D, 0, 1002);         /* chatter */
    ez2_input_key(SDL_SCANCODE_D, 1, 1004);         /* chatter */
    check(ezInputEvents(ev, 8) == 0 && ezInputDown(EZ_IN_KEY3),
          "two bounces inside the window are nothing");
    ez2_input_key(SDL_SCANCODE_D, 0, 1040);
    check(ezInputEvents(ev, 8) == 1 && ev[0].down == 0 && ev[0].time_ms == 1040,
          "the real release, past the window, lands");
    ez2_input_key(SDL_SCANCODE_D, 1, 1043);         /* chatter on the way up */
    check(ezInputEvents(ev, 8) == 0 && !ezInputDown(EZ_IN_KEY3),
          "a bounce on release is nothing either");
    ez2_input_key(SDL_SCANCODE_D, 0, 1050);         /* level settles */
    ez2_input_key(SDL_SCANCODE_D, 1, 1100);
    check(ezInputEvents(ev, 8) == 1 && ev[0].down == 1,
          "the next real press lands");
    ez2_input_key(SDL_SCANCODE_D, 0, 1200);
    drain();
    ezInputDebounce(0);
}

/* THE RELEASE DEBOUNCE: a pedal springs back and closes again tens of ms
 * after it is let go (the cabinet, 2026-10-03). A press that soon after a
 * release is nothing; one held through the window lands when the level is
 * next read (ez2_input_settle, once a frame); a press after it lands at once. */
static void test_release_debounce(void)
{
    const char *one[1] = { "U" };
    EzInputEvent ev[8];

    ezBindControls(EZ_IN_PEDAL, one, 1);
    drain();
    ezInputDebounce(8);
    ezInputReleaseDebounce(30);
    ez2_input_key(SDL_SCANCODE_U, 1, 2000);
    ez2_input_key(SDL_SCANCODE_U, 0, 2100);
    check(ezInputEvents(ev, 8) == 2 && ev[1].down == 0 && ev[1].time_ms == 2100,
          "a pedal's press and release land");
    ez2_input_key(SDL_SCANCODE_U, 1, 2115);         /* the spring, past 8 ms */
    ez2_input_key(SDL_SCANCODE_U, 0, 2118);
    check(ezInputEvents(ev, 8) == 0 && !ezInputDown(EZ_IN_PEDAL),
          "the bounce 15 ms after the release is no press");
    ez2_input_key(SDL_SCANCODE_U, 1, 2125);         /* and held this time */
    ez2_input_settle(2126);
    check(ezInputEvents(ev, 8) == 0, "a press inside the window waits");
    ez2_input_settle(2131);
    check(ezInputEvents(ev, 8) == 1 && ev[0].down == 1 && ev[0].time_ms == 2131 &&
          ezInputDown(EZ_IN_PEDAL), "held through the window, it lands at the window's end");
    ez2_input_key(SDL_SCANCODE_U, 0, 2200);
    ez2_input_key(SDL_SCANCODE_U, 1, 2240);
    check(ezInputEvents(ev, 8) == 2 && ev[1].down == 1 && ev[1].time_ms == 2240,
          "a press 40 ms after a release is a press, at once");
    ez2_input_key(SDL_SCANCODE_U, 0, 2300);
    ezInputReleaseDebounce(0);
    ez2_input_key(SDL_SCANCODE_U, 1, 2315);
    check(ezInputEvents(ev, 8) == 2 && ev[1].down == 1, "0 turns it off");
    ez2_input_key(SDL_SCANCODE_U, 0, 2400);
    drain();
    ezInputDebounce(0);
}

/* THE DEBOUNCE'S LOST EDGE: a real release inside the 8 ms window used to
 * wait for the NEXT input event to be read again - a held channel with
 * nothing else touched stayed down. The frame's settle reads it. */
static void test_settle(void)
{
    const char *one[1] = { "V" };
    EzInputEvent ev[8];

    ezBindControls(EZ_IN_KEY2, one, 1);
    drain();
    ezInputDebounce(8);
    ez2_input_key(SDL_SCANCODE_V, 1, 3000);
    ez2_input_key(SDL_SCANCODE_V, 0, 3004);         /* a real, very short tap */
    drain();
    check(ezInputDown(EZ_IN_KEY2), "the release inside the window is held back");
    ez2_input_settle(3010);
    check(ezInputEvents(ev, 8) == 1 && ev[0].down == 0 && !ezInputDown(EZ_IN_KEY2),
          "the next frame's settle lets it go");
    drain();
    ezInputDebounce(0);
}

/* THE SEAT: with side 1 the banks swap in everything reported - a press on
 * 2P's key 1 is 1P's key 1 to the game, and ezInputDown agrees. */
static void test_seat(void)
{
    const char *p1[1] = { "E" }, *p2[1] = { "F" };
    EzInputEvent ev[8];

    ezBindControls(EZ_IN_KEY1, p1, 1);
    ezBindControls(EZ_IN_P2_KEY1, p2, 1);
    drain();
    ezInputSeat(1);
    ez2_input_key(SDL_SCANCODE_F, 1, 2000);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_KEY1 && ev[0].down,
          "2P's key 1 reports as 1P's under seat 1");
    check(ezInputDown(EZ_IN_KEY1) && !ezInputDown(EZ_IN_P2_KEY1),
          "and the level reads the same way");
    ez2_input_key(SDL_SCANCODE_F, 0, 2100);
    drain();
    ez2_input_key(SDL_SCANCODE_E, 1, 2200);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_P2_KEY1,
          "1P's key 1 reports as 2P's");
    ez2_input_key(SDL_SCANCODE_E, 0, 2300);
    drain();
    ezInputSeat(0);
    ez2_input_key(SDL_SCANCODE_F, 1, 2400);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_P2_KEY1,
          "seat 0 restores the banks");
    ez2_input_key(SDL_SCANCODE_F, 0, 2500);
    drain();
}

/* THE EMPTY SEAT: a lone player's credit silences the other bank - no
 * events, no level - except its START under EZ_SOLO_JOIN; and the seat
 * swap covers the turntables' encoders as well as their channels. */
void ez2_pad_script_move(int tt, int units, unsigned int now);

static void test_solo(void)
{
    const char *p1[1] = { "E" }, *p2[1] = { "F" }, *s2[1] = { "G" };
    EzInputEvent ev[8];

    ezBindControls(EZ_IN_KEY1, p1, 1);
    ezBindControls(EZ_IN_P2_KEY1, p2, 1);
    ezBindControls(EZ_IN_P2_START, s2, 1);
    drain();
    check(ezInputSolo(EZ_SOLO_ALL) == EZ_SOLO_OFF, "solo starts off");
    ez2_input_key(SDL_SCANCODE_F, 1, 3000);
    check(ezInputEvents(ev, 8) == 0 && !ezInputDown(EZ_IN_P2_KEY1),
          "the empty seat's key is nothing");
    ez2_input_key(SDL_SCANCODE_F, 0, 3100);
    ez2_input_key(SDL_SCANCODE_G, 1, 3200);
    check(ezInputEvents(ev, 8) == 0, "nor its START");
    ez2_input_key(SDL_SCANCODE_G, 0, 3300);
    ez2_input_key(SDL_SCANCODE_E, 1, 3400);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_KEY1,
          "the seated player's key still lands");
    ez2_input_key(SDL_SCANCODE_E, 0, 3500);
    drain();

    ezInputSolo(EZ_SOLO_JOIN);
    ez2_input_key(SDL_SCANCODE_G, 1, 3600);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_P2_START,
          "JOIN keeps the other START");
    ez2_input_key(SDL_SCANCODE_G, 0, 3700);
    drain();
    ez2_input_key(SDL_SCANCODE_F, 1, 3800);
    check(ezInputEvents(ev, 8) == 0, "but not its keys");
    ez2_input_key(SDL_SCANCODE_F, 0, 3900);
    drain();

    /* seated at 2P: 1P's panel is now the silent one */
    ezInputSeat(1);
    ezInputSolo(EZ_SOLO_ALL);
    ez2_input_key(SDL_SCANCODE_E, 1, 4000);
    check(ezInputEvents(ev, 8) == 0, "seat 1: 1P's panel is the empty seat");
    ez2_input_key(SDL_SCANCODE_E, 0, 4100);
    ez2_input_key(SDL_SCANCODE_F, 1, 4200);
    check(ezInputEvents(ev, 8) == 1 && ev[0].channel == EZ_IN_KEY1,
          "and 2P's is the player's");
    ez2_input_key(SDL_SCANCODE_F, 0, 4300);
    drain();

    /* the encoders: 2P's platter is the game's EZ_TT_P1, 1P's is still */
    ezAnalogDelta(EZ_TT_P1);
    ezAnalogDelta(EZ_TT_P2);
    ez2_pad_script_move(EZ_TT_P2, 7, 4400);
    ez2_pad_script_move(EZ_TT_P1, 3, 4400);
    check(ezAnalogBound(EZ_TT_P1) && ezAnalogDelta(EZ_TT_P1) == 7,
          "seat 1: the seated player's platter reads as P1's");
    check(!ezAnalogBound(EZ_TT_P2) && ezAnalogDelta(EZ_TT_P2) == 0 &&
          ezAnalogPos(EZ_TT_P2) == 128,
          "and the empty seat's platter is still");
    ezInputSolo(EZ_SOLO_OFF);
    ez2_pad_script_move(EZ_TT_P1, 5, 4500);
    check(ezAnalogDelta(EZ_TT_P2) == 5,
          "unsilenced, 1P's platter reads as P2's - nothing was banked");
    ezInputSeat(0);
    ez2_pad_script_move(EZ_TT_P1, 2, 4600);
    check(ezAnalogDelta(EZ_TT_P1) == 2, "seat 0 restores the platters");
    ezBindAnalog(EZ_TT_P1, 0);
    ezBindAnalog(EZ_TT_P2, 0);
    drain();
}

int main(void)
{
    /* The resolver is backend code but needs no window; the harness asks for
     * the offscreen driver so this runs on a build machine. */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("SKIP: no SDL video (%s)\n", SDL_GetError());
        return 77;
    }

    ezInputDebounce(0);      /* the timing cases tap faster than a switch chatters */
    test_or();
    test_combo();
    test_timing();
    test_repeat();
    test_specs();
    test_analog();
    test_debounce();
    test_release_debounce();
    test_settle();
    test_seat();
    test_solo();

    SDL_Quit();
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
