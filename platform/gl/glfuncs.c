/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE. */
#include "glfuncs.h"

#include <SDL3/SDL.h>
#include <string.h>

#define X(name, ret, args) PFN_##name name;
GL_FUNCS
#undef X

static int one_of(const char *name, const char *const *list)
{
    for (; *list; list++)
        if (strcmp(name, *list) == 0)
            return 1;
    return 0;
}

/* `ext` whole in the driver's list, not as the start of a longer name. */
static int has_extension(const char *ext)
{
    const char *all = (const char *)glGetString(GL_EXTENSIONS), *p = all;
    const size_t n = strlen(ext);

    while (p && (p = strstr(p, ext)) != 0) {
        if ((p == all || p[-1] == ' ') && (p[n] == ' ' || p[n] == 0))
            return 1;
        p += n;
    }
    return 0;
}

/* What 2.1 does without, and what it has under the EXT name. Asked of the
 * driver's list and not of GetProcAddress, which on Windows may answer for a
 * function the card cannot do. */
static const char *const kNot21[] = {
    "glGenVertexArrays", "glBindVertexArray", "glMapBufferRange", "glBindSampler",
    "glGenQueries", "glDeleteQueries", "glBeginQuery", "glEndQuery",
    "glGetQueryObjectiv", "glGetQueryObjectui64v", 0
};
static const char *const kFramebuffer[] = {
    "glGenFramebuffers", "glDeleteFramebuffers", "glBindFramebuffer",
    "glFramebufferTexture2D", "glCheckFramebufferStatus", "glGenerateMipmap", 0
};

static void *find21(const char *name, int arb_fbo, int ext_blit, int *optional)
{
    const char *const blit[] = { "glBlitFramebuffer", 0 };
    char ext[64];

    *optional = 1;
    if (one_of(name, kNot21))
        return 0;
    if (!arb_fbo && one_of(name, blit)) {
        if (!ext_blit)
            return 0;
    } else {
        *optional = 0;
        if (arb_fbo || !one_of(name, kFramebuffer))
            return (void *)SDL_GL_GetProcAddress(name);
    }
    SDL_snprintf(ext, sizeof ext, "%sEXT", name);
    return (void *)SDL_GL_GetProcAddress(ext);
}

int ez2_gl_load(int gl21)
{
    int missing = 0, optional = 0, arb_fbo = 0, ext_blit = 0;

    if (gl21) {
        glGetString = (PFN_glGetString)SDL_GL_GetProcAddress("glGetString");
        if (!glGetString)
            return 0;
        arb_fbo = has_extension("GL_ARB_framebuffer_object");
        ext_blit = has_extension("GL_EXT_framebuffer_blit");
        if (!arb_fbo && !has_extension("GL_EXT_framebuffer_object")) {
            SDL_Log("ez2gl: this driver has no framebuffer objects");
            return 0;
        }
    }
#define X(name, ret, args)                                              \
    name = (PFN_##name)(gl21 ? find21(#name, arb_fbo, ext_blit, &optional) \
                             : (void *)SDL_GL_GetProcAddress(#name));   \
    if (name == 0 && !optional) { SDL_Log("ez2gl: missing entry point %s", #name); missing++; }
    GL_FUNCS
#undef X

    return missing == 0;
}
