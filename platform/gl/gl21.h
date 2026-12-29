/* The combiner on OpenGL 2.1, for cards that have no 3.3 (a GeForce 7600 GS,
 * which is what EZ2AC's own computers carry).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * gl_platform.c's shader takes the stage state as uniforms and decides per
 * pixel. GLSL 1.20 has no integer `&` to do that with, and a card of that age
 * would pay for every `if` on every pixel. So here the state becomes a program
 * of its own, written from the same state block: the recipes are still data
 * (combiner.h), nothing is transcribed by hand.
 */
#ifndef EZ2_GL21_H
#define EZ2_GL21_H

#include "glfuncs.h"

typedef struct {
    int color_op[2], color_arg1[2], color_arg2[2];
    int alpha_op[2], alpha_arg1[2], alpha_arg2[2];
    int premul;
} Gl21Stages;

/* Binds the program for `st`, built if it is new, with these values in it.
 * `clamp` is the two stages' uv rects, eight floats. 0 = it would not build. */
int  gl21_use(const Gl21Stages *st, float screen_w, float screen_h,
              float ysign, const float *clamp);
/* Another renderer has bound its own program. */
void gl21_forget(void);
/* Programs built so far. */
int  gl21_count(void);

#endif /* EZ2_GL21_H */
