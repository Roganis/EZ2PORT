/* The ABI of ez2embed, EZ2DEMOSCENE as a library (SCENE-RENDERER.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * The library is built by the EZ2DEMOSCENE workspace (crates/ez_embed,
 * `libez2embed.so` / `ez2embed.dll`) and loaded at run time by
 * scene/scenehost.c; nothing links against it. Its one exported symbol
 * returns a versioned table. Within one EZS_ABI entries are only appended,
 * and `size` says how much of the table the library has, so a newer port
 * reads an older library's table safely.
 *
 * Every call is made with the port's GL context current, on the thread
 * that owns it. The library runs wgpu's GL backend ON that context and
 * leaves GL state changed behind it: the caller runs
 * ezPlatformGLStateReset after `render`.
 *
 * Mirrors crates/ez_embed/src/lib.rs (`Api`, `Clock`) field for field. */
#ifndef EZ2_SCENE_EZ2EMBED_H
#define EZ2_SCENE_EZ2EMBED_H

#include <stdint.h>

#define EZS_ABI 1

typedef struct EzsHost  EzsHost;    /* one per GL context */
typedef struct EzsScene EzsScene;   /* one loaded project */
typedef void *(*EzsGetProc)(const char *name);

typedef struct EzsClock {
    double song_ms;     /* the audio clock, what the player hears; <0 = no song */
    double beat;        /* beats since the chart's origin, fractional */
    float  bpm;         /* the tempo now; <= 1 = the scene's own */
    float  dt_ms;       /* since the last frame, for a free-running scene */
} EzsClock;

typedef struct EzsApi {
    uint32_t abi, size;
    EzsHost  *(*host_new)(EzsGetProc get_proc);
    void      (*host_free)(EzsHost *);
    /* a project file (.ez2.json), else a built-in preset by name */
    EzsScene *(*scene_open)(EzsHost *, const char *path_utf8);
    void      (*scene_free)(EzsScene *);
    void      (*set_clock)(EzsScene *, const EzsClock *);
    void      (*set_signal)(EzsScene *, uint32_t id, float value);        /* step 2 */
    void      (*hit)(EzsScene *, uint32_t kind, int32_t lane, double song_ms); /* step 2 */
    /* draw into a GL_RGBA8 2D texture of w x h; 0 = drawn */
    int       (*render)(EzsScene *, uint32_t gl_texture, int w, int h);
    /* why the last call failed; host 0 = why host_new failed */
    const char *(*last_error)(EzsHost *);
} EzsApi;

typedef const EzsApi *(*EzsApiFn)(void);
#define EZS_API_SYMBOL "ez2embed_api"

#endif
