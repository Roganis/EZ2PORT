/* Keyboard input, shared by every backend.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * Two views of the same keys, because the engine and the judge need different
 * things:
 *
 *   ezInputDown   - a LEVEL, polled. What the original's Obj40C180 gives the
 *                   rest of the engine, and enough for menus and holds.
 *   ezInputEvents - timestamped press/release EVENTS. What judgement needs,
 *                   because a level polled once a frame cannot resolve a 6 ms
 *                   window at 16.7 ms of granularity. See platform.h.
 *
 * The events are filled by the same SDL event pump that drives ezPlatformPump,
 * so a key pressed and released inside one frame is still seen - which a
 * level-only reading loses entirely.
 *
 * THIS IS BACKEND-INDEPENDENT AND LIVES HERE FOR THAT REASON. It was
 * gl_input.c, and the SDL_Renderer backend simply had no input at all - so
 * ez2play could only ever run on one of the two, and the fallback could not be
 * compared against the real thing on anything a person plays. Nothing in it is
 * about a renderer: both backends sit on SDL3, and a scancode is a scancode.
 */
#include "../platform.h"
#include "ezinput.h"

#include <SDL3/SDL.h>

#define EVENT_QUEUE 64

/* The default map. The cabinet's five keys sit under the left hand, the
 * scratch is a two-direction control (up/down), and the pedal is the space
 * bar. Nothing here claims to be the arcade layout - it is a keyboard, and
 * ezBindKeys replaces any of it (see ez2/keyconf.h for the file that does).
 *
 * ALTERNATES ARE PER CHANNEL, not per key: several physical keys may raise one
 * channel. That is not the same thing as the turntable's two directions, which
 * are two CHANNELS the mode's .gds happens to route to one lane. */
#define MAX_ALTS 4

static SDL_Scancode g_bind[EZ_IN_COUNT][MAX_ALTS] = {
    { SDL_SCANCODE_S },         /* KEY1 */
    { SDL_SCANCODE_D },         /* KEY2 */
    { SDL_SCANCODE_F },         /* KEY3 */
    { SDL_SCANCODE_J },         /* KEY4 */
    { SDL_SCANCODE_K },         /* KEY5 */
    { SDL_SCANCODE_L },         /* KEY6 - 7-key layouts */
    { SDL_SCANCODE_SEMICOLON }, /* KEY7 */
    { SDL_SCANCODE_A },         /* SCRATCH_UP */
    { SDL_SCANCODE_Q },         /* SCRATCH_DOWN */
    { SDL_SCANCODE_SPACE },     /* PEDAL */
    { SDL_SCANCODE_RETURN }     /* START */
};
/* One binding per channel by default. THE INITIALISER USED TO CARRY ELEVEN
 * ENTRIES for what is now EZ_IN_COUNT (26) channels, so everything from the
 * effector row onwards defaulted to ZERO bindings - dead until something
 * called ezBindKeys. ez2play does call it for all 26 unconditionally, which
 * is why nothing showed; a caller that did not would silently lose FX1..FX4
 * and the whole of player 2. Filled programmatically so it cannot drift
 * again when a channel is added. */
static int g_nbind[EZ_IN_COUNT];
static int g_nbind_ready;

static void bind_defaults(void)
{
    int i;

    if (g_nbind_ready)
        return;
    g_nbind_ready = 1;
    for (i = 0; i < EZ_IN_COUNT; i++)
        if (g_nbind[i] == 0 && g_bind[i][0] != SDL_SCANCODE_UNKNOWN)
            g_nbind[i] = 1;
}

int ezKeyNameValid(const char *name)
{
    return name && SDL_GetScancodeFromName(name) != SDL_SCANCODE_UNKNOWN;
}

int ezBindKeys(int channel, const char *const *names, int count)
{
    int i, n = 0;

    bind_defaults();
    if (channel < 0 || channel >= EZ_IN_COUNT)
        return 0;
    if (count > MAX_ALTS)
        count = MAX_ALTS;

    for (i = 0; i < count; i++) {
        SDL_Scancode sc = names && names[i] ? SDL_GetScancodeFromName(names[i])
                                            : SDL_SCANCODE_UNKNOWN;
        if (sc != SDL_SCANCODE_UNKNOWN)
            g_bind[channel][n++] = sc;
    }
    g_nbind[channel] = n;
    return n;
}

static int          g_down[EZ_IN_COUNT];
static EzInputEvent g_queue[EVENT_QUEUE];
static int          g_queue_head, g_queue_count;

/* Called from the backend's event pump for every key event it sees. */
/* The rebind page's capture. Armed by the page, cleared by every read, and
 * recorded BEFORE the channel scan so a key bound to nothing is still seen -
 * which is most of what a rebind page has to hear. */
static SDL_Scancode g_capture = SDL_SCANCODE_UNKNOWN;
static int          g_capture_armed;

void ezKeyCaptureArm(void)
{
    g_capture_armed = 1;
    g_capture = SDL_SCANCODE_UNKNOWN;
}

int ezKeyCapture(char *out, int n)
{
    const char *name;

    if (!g_capture_armed || g_capture == SDL_SCANCODE_UNKNOWN)
        return 0;
    name = SDL_GetScancodeName(g_capture);
    g_capture = SDL_SCANCODE_UNKNOWN;
    g_capture_armed = 0;
    if (!name || !name[0] || !out || n <= 0)
        return 0;
    SDL_strlcpy(out, name, (size_t)n);
    return 1;
}

void ez2_input_key(SDL_Scancode sc, int down, unsigned int time_ms)
{
    int ch;

    bind_defaults();
    if (down && g_capture_armed && g_capture == SDL_SCANCODE_UNKNOWN)
        g_capture = sc;
    for (ch = 0; ch < EZ_IN_COUNT; ch++) {
        int a, hit = 0;

        for (a = 0; a < g_nbind[ch]; a++)
            if (g_bind[ch][a] == sc) { hit = 1; break; }
        if (!hit)
            continue;
        if (g_down[ch] == down)
            return;                 /* a key repeat is not a new press */
        g_down[ch] = down;

        if (g_queue_count < EVENT_QUEUE) {
            int slot = (g_queue_head + g_queue_count) % EVENT_QUEUE;
            g_queue[slot].channel = ch;
            g_queue[slot].down    = down;
            g_queue[slot].time_ms = time_ms;
            g_queue_count++;
        }
        return;
    }
}

void ezInputPoll(void)
{
    /* The events arrive through the platform pump, so there is nothing to do
     * here. Kept because the engine's shape expects a poll. */
}

int ezInputDown(int channel)
{
    bind_defaults();
    if (channel < 0 || channel >= EZ_IN_COUNT)
        return 0;
    return g_down[channel];
}

int ezInputEvents(EzInputEvent *out, int max)
{
    int n = 0;

    while (n < max && g_queue_count > 0) {
        out[n++] = g_queue[g_queue_head];
        g_queue_head = (g_queue_head + 1) % EVENT_QUEUE;
        g_queue_count--;
    }
    return n;
}
