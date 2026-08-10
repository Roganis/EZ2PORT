/* The one entry point a backend's event pump owes the shared input layer.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#ifndef EZ2_EZINPUT_H
#define EZ2_EZINPUT_H

#include <SDL3/SDL.h>

/* Call for every key event the pump sees, with the time it arrived. Judgement
 * needs the arrival time, not the frame's - see platform.h. */
void ez2_input_key(SDL_Scancode sc, int down, unsigned int time_ms);

#endif /* EZ2_EZINPUT_H */
