/* Keyboard input for the OpenGL backend.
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
 */
#include "../platform.h"

#include <SDL3/SDL.h>

#define EVENT_QUEUE 64

/* The default map. The cabinet's five keys sit under the left hand, the
 * scratch is a two-direction control (up/down), and the pedal is the space
 * bar. Nothing here claims to be the arcade layout - it is a keyboard. */
static const SDL_Scancode kBindings[EZ_IN_COUNT] = {
    SDL_SCANCODE_S,       /* KEY1 */
    SDL_SCANCODE_D,       /* KEY2 */
    SDL_SCANCODE_F,       /* KEY3 */
    SDL_SCANCODE_J,       /* KEY4 */
    SDL_SCANCODE_K,       /* KEY5 */
    SDL_SCANCODE_L,       /* KEY6 - 7-key layouts */
    SDL_SCANCODE_SEMICOLON,/* KEY7 */
    SDL_SCANCODE_A,       /* SCRATCH_UP */
    SDL_SCANCODE_Q,       /* SCRATCH_DOWN */
    SDL_SCANCODE_SPACE,   /* PEDAL */
    SDL_SCANCODE_RETURN   /* START */
};

static int          g_down[EZ_IN_COUNT];
static EzInputEvent g_queue[EVENT_QUEUE];
static int          g_queue_head, g_queue_count;

/* Called from the backend's event pump for every key event it sees. */
void ez2_input_key(SDL_Scancode sc, int down, unsigned int time_ms)
{
    int ch;

    for (ch = 0; ch < EZ_IN_COUNT; ch++) {
        if (kBindings[ch] != sc)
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
