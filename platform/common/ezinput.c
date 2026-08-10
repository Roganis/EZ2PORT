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
static int g_nbind[EZ_IN_COUNT] = { 1,1,1,1,1,1,1,1,1,1,1 };

int ezKeyNameValid(const char *name)
{
    return name && SDL_GetScancodeFromName(name) != SDL_SCANCODE_UNKNOWN;
}

int ezBindKeys(int channel, const char *const *names, int count)
{
    int i, n = 0;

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
void ez2_input_key(SDL_Scancode sc, int down, unsigned int time_ms)
{
    int ch;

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
