/* The original machine's I/O card, played by a made-up one: which bit is
 * which button, the turntables and the coins going round, the lamps, and a
 * driver that stops.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * Links the backend and opens no window, as test_inputchannel does.
 */
#include "../platform/platform.h"
#include "../platform/common/ezcabinet.h"
#include "../platform/common/ezinput.h"

#include <stdio.h>
#include <string.h>

static int failures;
static int g_port[7] = { 0xff, 0xff, 0xff, 250, 7, 254, 0xff };
static int g_lamp[4], g_refuse;
static unsigned long long g_ms = 1000;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static int  card_in(int port)              { return g_refuse ? -1 : g_port[port - 0x100]; }
static void card_out(int port, int value)  { g_lamp[port - 0x100] = value; }

static void look(int ms)
{
    g_ms += (unsigned)ms;
    ez2_cabinet_sample(g_ms * 1000000ull);
}

/* everything since: how many edges of `ch`, and the last one's time */
static int edges(int ch, unsigned int *at, int *others)
{
    EzInputEvent ev[64];
    int n, i, hits = 0;

    ez2_cabinet_frame();
    n = ezInputEvents(ev, 64);
    if (others)
        *others = 0;
    for (i = 0; i < n; i++) {
        if (ev[i].channel == ch) {
            hits++;
            if (at)
                *at = ev[i].time_ms;
        } else if (others) {
            ++*others;
        }
    }
    return hits;
}

int main(void)
{
    static const struct { int port, bit, ch; } map[] = {
        { 1, 0, EZ_IN_START },    { 1, 1, EZ_IN_P2_START },
        { 1, 2, EZ_IN_EFFECT1 },  { 1, 3, EZ_IN_EFFECT2 },
        { 1, 4, EZ_IN_EFFECT3 },  { 1, 5, EZ_IN_EFFECT4 },
        { 1, 6, EZ_IN_SERVICE },  { 1, 7, EZ_IN_TEST },
        { 2, 0, EZ_IN_KEY1 },     { 2, 4, EZ_IN_KEY5 },     { 2, 7, EZ_IN_PEDAL },
        { 6, 0, EZ_IN_P2_KEY1 },  { 6, 4, EZ_IN_P2_KEY5 },  { 6, 7, EZ_IN_P2_PEDAL }
    };
    unsigned int at = 0;
    int i, others = 0, ok = 1;

    check(!ezCabinetPresent() && ezCabinetRead(0x101) == 0xff, "no card, nothing held");

    ez2_cabinet_simulate(card_in, card_out);
    g_refuse = 1;
    ez2_cabinet_open();
    check(!ezCabinetPresent(), "ports that Windows refuses are no card");
    g_refuse = 0;
    g_port[3] = g_port[4] = g_port[5] = 0xff;
    ez2_cabinet_open();
    check(!ezCabinetPresent(), "nor is an empty bus, all ones");
    g_port[3] = 250; g_port[4] = 7; g_port[5] = 254;
    ez2_cabinet_open();
    check(ezCabinetPresent(), "the card is found");
    look(1);
    check(edges(EZ_IN_COIN, 0, &others) == 0 && !others,
          "where its counters stand at the start is neither a coin nor a turn");

    for (i = 0; i < (int)(sizeof map / sizeof map[0]); i++) {
        unsigned int down_at;

        g_port[map[i].port] &= ~(1 << map[i].bit);
        look(20);
        down_at = (unsigned int)g_ms;
        look(3);                                /* nothing new */
        if (edges(map[i].ch, &at, &others) != 1 || others || at != down_at ||
            !ezInputDown(map[i].ch))
            ok = 0, printf("FAIL: port 10%d bit %d\n", map[i].port, map[i].bit);
        g_port[map[i].port] |= 1 << map[i].bit;
        look(20);
        if (edges(map[i].ch, 0, &others) != 1 || others || ezInputDown(map[i].ch))
            ok = 0, printf("FAIL: port 10%d bit %d released\n", map[i].port, map[i].bit);
    }
    check(ok, "every button is its channel, with the time it was seen at");

    look(20);
    g_port[2] = 0xfe; look(20);
    g_port[2] = 0xff; look(20);
    g_port[2] = 0xfe; look(20);
    g_port[2] = 0xff; look(20);
    check(edges(EZ_IN_KEY1, 0, 0) == 4, "two presses between two frames are two presses");

    g_port[5] = 1; look(1);                     /* 254 -> 1 */
    check(edges(EZ_IN_COIN, 0, 0) == 6, "three coins, past the counter's end");

    ezAnalogDelta(EZ_TT_P1); ezAnalogDelta(EZ_TT_P2);
    g_port[3] = 4; g_port[4] = 5; look(1);      /* 250 -> 4, 7 -> 5 */
    ez2_cabinet_frame();
    ez2_pad_frame((unsigned int)g_ms);
    check(ezAnalogDelta(EZ_TT_P1) == 10 && ezAnalogDelta(EZ_TT_P2) == -2,
          "the turntables turn, past the counter's end too");
    check(ezInputDown(EZ_IN_SCRATCH_UP) && !ezInputDown(EZ_IN_SCRATCH_DOWN) &&
          ezInputDown(EZ_IN_P2_SCRATCH_DOWN) && !ezInputDown(EZ_IN_P2_SCRATCH_UP),
          "each raising its own scratch");
    ez2_pad_frame((unsigned int)(g_ms += 200));
    check(!ezInputDown(EZ_IN_SCRATCH_UP) && !ezInputDown(EZ_IN_P2_SCRATCH_DOWN),
          "and dropping it at rest");

    ezCabinetWrite(0x102, 0x115);
    check(g_lamp[2] == 0x15, "a lamp byte goes out");

    g_port[2] = 0xfe; look(20);
    edges(EZ_IN_KEY1, 0, 0);
    check(ezInputDown(EZ_IN_KEY1), "a key is held");
    g_refuse = 1; look(20);
    edges(EZ_IN_KEY1, 0, 0);
    check(!ezCabinetPresent() && !ezInputDown(EZ_IN_KEY1),
          "the driver stopping lets it go, and the card is gone");

    g_refuse = 0; g_port[2] = 0xff;
    ez2_cabinet_open();
    ezCabinetWrite(0x100, 0x1f);
    ez2_cabinet_close();
    check(!ezCabinetPresent() && !g_lamp[0] && !g_lamp[1] && !g_lamp[2] && !g_lamp[3],
          "closing puts every lamp out");

    printf(failures ? "%d FAILED\n" : "PASSED\n", failures);
    return failures != 0;
}
