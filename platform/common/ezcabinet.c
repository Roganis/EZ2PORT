/* The cabinet's own I/O card: ISA, ports 0x100 to 0x106. See ezcabinet.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * WHAT THE GAME READS, m40c4b0 @0x40c4b0, a button pressed being a 0:
 *
 *     0x101  P1 START, P2 START, effectors 1..4, SERVICE, TEST   bits 0..7
 *     0x102  P1 keys 1..5, bits 0..4, and the pedal, bit 7
 *     0x106  P2 the same
 *     0x103  0x104   the two turntables, a running position
 *     0x105  the coins, a running count
 *
 * The bits are bindButtons @0x418c90's slots; bits 5 and 6 of a key byte are
 * the scratch pair, which the game puts there itself from the position and
 * ezpad.c does here. The lamps go out on 0x100..0x103 (scene/lights.c).
 *
 * GETTING AT THE PORTS. Windows XP does not let a program use them, and the
 * original asks for nothing: the cabinet runs a driver, UserPort, that opens
 * a range to everybody. Opening \\.\UserPort opens it to the program that
 * does, even one started before the driver. With no such driver the first
 * read is refused and there is no card. On anything but 32-bit Windows there
 * is none either: the port instructions are not even compiled.
 *
 * SAMPLED ON ITS OWN THREAD, every millisecond, each change with its time:
 * judgement wants the moment of a press and not the frame's (platform.h). The
 * pump takes the changes in order, on the path a pad's buttons go.
 */
#include "../platform.h"
#include "ezcabinet.h"
#include "ezinput.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && defined(__i386__)
#define HAVE_PORTS 1
#include <windows.h>
#endif

enum { P_SYSTEM, P_P1, P_P2, P_TT1, P_TT2, P_COIN, P_COUNT };
static const int kPort[P_COUNT] = { 0x101, 0x102, 0x106, 0x103, 0x104, 0x105 };

static const signed char kButton[3][8] = {
    { EZ_IN_START, EZ_IN_P2_START, EZ_IN_EFFECT1, EZ_IN_EFFECT2,
      EZ_IN_EFFECT3, EZ_IN_EFFECT4, EZ_IN_SERVICE, EZ_IN_TEST },
    { EZ_IN_KEY1, EZ_IN_KEY2, EZ_IN_KEY3, EZ_IN_KEY4, EZ_IN_KEY5,
      -1, -1, EZ_IN_PEDAL },
    { EZ_IN_P2_KEY1, EZ_IN_P2_KEY2, EZ_IN_P2_KEY3, EZ_IN_P2_KEY4, EZ_IN_P2_KEY5,
      -1, -1, EZ_IN_P2_PEDAL }
};

typedef struct { Uint64 ns; unsigned char v[P_COUNT]; } sample;

/* One writer (the thread) and one reader (the pump). A full ring takes no
 * more: the thread's `g_last` stays, so the change is seen again later. */
#define RING 512
static sample        g_ring[RING];
static SDL_AtomicInt g_put, g_got;
static unsigned char g_last[P_COUNT];           /* the thread's */
static unsigned char g_seen[P_COUNT];           /* the pump's */
static unsigned char g_held[EZ_IN_COUNT];

static SDL_Thread   *g_thread;
static SDL_AtomicInt g_run, g_present;
static int  (*g_sim_in)(int);
static void (*g_sim_out)(int, int);

/* ---- the ports ----------------------------------------------------------- */

#ifdef HAVE_PORTS
static volatile LONG g_refused;
static HANDLE        g_userport = INVALID_HANDLE_VALUE;
static PVOID         g_veh;

/* A refused `in al,dx` or `out dx,al` is an exception: step over it (one byte)
 * and say so. It stays in place, as the driver can be stopped mid-game. */
static LONG CALLBACK refused(EXCEPTION_POINTERS *x)
{
    const unsigned char *at = (const unsigned char *)x->ContextRecord->Eip;

    if (x->ExceptionRecord->ExceptionCode != EXCEPTION_PRIV_INSTRUCTION ||
        (*at != 0xec && *at != 0xee))
        return EXCEPTION_CONTINUE_SEARCH;
    InterlockedExchange(&g_refused, 1);
    x->ContextRecord->Eip++;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#endif

static int port_in(int port)
{
    if (g_sim_in)
        return g_sim_in(port);
#ifdef HAVE_PORTS
    {
        unsigned char v = 0xff;

        __asm__ volatile("inb %w1, %b0" : "=a"(v) : "Nd"((unsigned short)port), "0"(v));
        return g_refused ? -1 : v;
    }
#else
    return -1;
#endif
}

static void port_out(int port, int value)
{
    if (g_sim_in) {
        if (g_sim_out)
            g_sim_out(port, value & 0xff);
        return;
    }
#ifdef HAVE_PORTS
    __asm__ volatile("outb %b0, %w1" : : "a"((unsigned char)value),
                     "Nd"((unsigned short)port));
#endif
}

static int read_all(unsigned char *v)
{
    int i, r;

    for (i = 0; i < P_COUNT; i++) {
        if ((r = port_in(kPort[i])) < 0)
            return 0;
        v[i] = (unsigned char)r;
    }
    return 1;
}

/* ---- the seam (platform.h) ----------------------------------------------- */

int ezCabinetPresent(void)
{
    return SDL_GetAtomicInt(&g_present);
}

int ezCabinetRead(int port)
{
    int v = ezCabinetPresent() ? port_in(port) : -1;

    return v < 0 ? 0xff : v;
}

void ezCabinetWrite(int port, int value)
{
    if (ezCabinetPresent())
        port_out(port, value);
}

/* ---- sampling ------------------------------------------------------------ */

void ez2_cabinet_sample(unsigned long long ns)
{
    unsigned char v[P_COUNT];
    int put = SDL_GetAtomicInt(&g_put);

    if (!ezCabinetPresent())
        return;
    if (!read_all(v)) {
        SDL_SetAtomicInt(&g_present, 0);        /* the driver was stopped */
        memcpy(v, g_last, sizeof v);
        memset(v, 0xff, 3);                     /* and nothing stays held */
    }
    if (memcmp(v, g_last, sizeof v) == 0 || put - SDL_GetAtomicInt(&g_got) >= RING)
        return;
    memcpy(g_last, v, sizeof v);
    g_ring[put % RING].ns = ns;
    memcpy(g_ring[put % RING].v, v, sizeof v);
    SDL_SetAtomicInt(&g_put, put + 1);
}

static int SDLCALL sampler(void *unused)
{
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    while (SDL_GetAtomicInt(&g_run) && ezCabinetPresent()) {
        ez2_cabinet_sample(SDL_GetTicksNS());
        SDL_Delay(1);
    }
    return 0;
}

/* The position and the count are bytes that go round: 255 to 0 is one on. */
static int turned(int now, int was)
{
    int d = (now - was) & 0xff;

    return d > 128 ? d - 256 : d;
}

void ez2_cabinet_frame(void)
{
    int got = SDL_GetAtomicInt(&g_got);

    for (; got != SDL_GetAtomicInt(&g_put); SDL_SetAtomicInt(&g_got, ++got)) {
        const sample *s = &g_ring[got % RING];
        unsigned int ms = (unsigned int)(s->ns / 1000000u);
        int i, b;

        if (memcmp(s->v, g_seen, 3) != 0) {
            for (i = 0; i < 3; i++)
                for (b = 0; b < 8; b++)
                    if (kButton[i][b] >= 0)
                        g_held[kButton[i][b]] = !(s->v[i] >> b & 1);
            ez2_input_stamp_ns(s->ns);
            ez2_input_device_changed(ms);
        }
        ez2_pad_turntable(EZ_TT_P1, turned(s->v[P_TT1], g_seen[P_TT1]));
        ez2_pad_turntable(EZ_TT_P2, turned(s->v[P_TT2], g_seen[P_TT2]));
        /* m40c760 @0x40c760: how many, since the last look */
        for (i = (s->v[P_COIN] - g_seen[P_COIN]) & 0xff; i > 0; i--) {
            ez2_input_channel(EZ_IN_COIN, 1, ms);
            ez2_input_channel(EZ_IN_COIN, 0, ms);
        }
        memcpy(g_seen, s->v, sizeof g_seen);
    }
}

int ez2_cabinet_down(int channel)
{
    return g_held[channel];
}

/* ---- there or not -------------------------------------------------------- */

void ez2_cabinet_simulate(int (*in)(int port), void (*out)(int port, int value))
{
    g_sim_in = in;
    g_sim_out = out;
}

/* EZ2_CABINET=0 leaves the ports alone; 1 takes the card for there whatever
 * it says, which still needs the driver. */
void ez2_cabinet_open(void)
{
    const char *want = getenv("EZ2_CABINET");
    unsigned char v[P_COUNT];
    int i, idle = 1;

    if (ezCabinetPresent() || (want && want[0] == '0'))
        return;
#ifdef HAVE_PORTS
    if (!g_sim_in) {
        if (!g_veh)
            g_veh = AddVectoredExceptionHandler(1, refused);
        if (g_userport == INVALID_HANDLE_VALUE)
            g_userport = CreateFileA("\\\\.\\UserPort", GENERIC_READ, 0, 0,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
        InterlockedExchange(&g_refused, 0);
    }
#else
    if (!g_sim_in)
        return;
#endif
    if (!read_all(v)) {
        ezLogf("cabinet: Windows refuses ports 100-106 (UserPort is not running, "
               "or 100-108 is not in its list): no I/O card\n");
        return;
    }
    /* Nobody on the bus reads as all ones. An idle card has its counters. */
    for (i = 0; i < P_COUNT; i++)
        idle &= v[i] == 0xff;
    ezLogf("cabinet: ports 101-106 read %02x %02x %02x %02x %02x %02x: %s\n",
           v[P_SYSTEM], v[P_P1], v[P_TT1], v[P_TT2], v[P_COIN], v[P_P2],
           idle && !want ? "no I/O card answers" : "the I/O card");
    if (idle && !want)
        return;
    /* What is held now is news; where the counters stand is not. */
    memcpy(g_last, v, sizeof g_last);
    memset(g_last, 0xff, 3);
    memcpy(g_seen, g_last, sizeof g_seen);
    memset(g_held, 0, sizeof g_held);
    SDL_SetAtomicInt(&g_put, 0);
    SDL_SetAtomicInt(&g_got, 0);
    SDL_SetAtomicInt(&g_present, 1);
    if (!g_sim_in) {
        SDL_SetAtomicInt(&g_run, 1);
        g_thread = SDL_CreateThread(sampler, "ez2cabinet", 0);
    }
}

void ez2_cabinet_close(void)
{
    int i;

    SDL_SetAtomicInt(&g_run, 0);
    if (g_thread)
        SDL_WaitThread(g_thread, 0);
    g_thread = 0;
    for (i = 0; i < 4; i++)
        ezCabinetWrite(0x100 + i, 0);           /* no lamp left on */
    SDL_SetAtomicInt(&g_present, 0);
    memset(g_held, 0, sizeof g_held);
#ifdef HAVE_PORTS
    if (g_userport != INVALID_HANDLE_VALUE)
        CloseHandle(g_userport);
    g_userport = INVALID_HANDLE_VALUE;
#endif
}
