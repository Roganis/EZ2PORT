/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE. */
#include "glfuncs.h"

#include <SDL3/SDL.h>

#define X(name, ret, args) PFN_##name name;
GL_FUNCS
#undef X

int ez2_gl_load(void)
{
    int missing = 0;

#define X(name, ret, args)                                              \
    name = (PFN_##name)SDL_GL_GetProcAddress(#name);                    \
    if (name == 0) { SDL_Log("ez2gl: missing entry point %s", #name); missing++; }
    GL_FUNCS
#undef X

    return missing == 0;
}
