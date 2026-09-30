/* Scenes drawn by EZ2DEMOSCENE on the port's GL context - see scenehost.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE. */
#include "scenehost.h"

#include "../platform/platform.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#define LIB_NAME "ez2embed.dll"
static void *lib_open(const char *p)            { return (void *)LoadLibraryA(p); }
static void *lib_sym(void *h, const char *n)    { return (void *)GetProcAddress((HMODULE)h, n); }
#else
#include <dlfcn.h>
#define LIB_NAME "libez2embed.so"
static void *lib_open(const char *p)            { return dlopen(p, RTLD_NOW | RTLD_LOCAL); }
static void *lib_sym(void *h, const char *n)    { return dlsym(h, n); }
#endif

struct ez2_scene {
    EzsScene  *scene;
    EzTexture *tex;
    int        w, h;
    int        failed;
    double     last_ms, sum_ms, window_ms, window_start;
    unsigned   count, window_count;
    unsigned   window_hits[EZS_HIT_KINDS];  /* EZ2_SCENE_TIMES */
    float      last_combo, last_gauge;
};

/* One library and one host for the process: the port has one GL context. */
static const EzsApi *g_api;
static EzsHost      *g_host;
static int           g_tried;
static void        (*g_finish)(void);     /* EZ2_SCENE_TIMES=2 */

static const char *api_error(void)
{
    const char *e = g_api && g_api->last_error ? g_api->last_error(g_host) : 0;
    return e && e[0] ? e : "no reason given";
}

static int host_up(void)
{
    char path[1100];
    const char *env;
    void *lib;
    EzsApiFn fn;

    if (g_tried)
        return g_host != 0;
    g_tried = 1;

    env = getenv("EZ2_EMBED_LIB");
    if (env && env[0])
        snprintf(path, sizeof path, "%s", env);
    else {
        char dir[1024];
        if (!ezAssetRootHere(dir, sizeof dir))
            dir[0] = 0;
        snprintf(path, sizeof path, "%s%s" LIB_NAME, dir, dir[0] ? "/" : "");
    }
    lib = lib_open(path);
    if (!lib) {
        ezLogf("scene: no scene library at %s - scenes off\n", path);
        return 0;
    }
    fn = (EzsApiFn)lib_sym(lib, EZS_API_SYMBOL);
    g_api = fn ? fn() : 0;
    if (!g_api || g_api->abi != EZS_ABI ||
        g_api->size < (uint32_t)(offsetof(EzsApi, last_error) + sizeof g_api->last_error)) {
        ezLogf("scene: %s is not ABI %d (has %u) - scenes off\n", path, EZS_ABI,
               g_api ? g_api->abi : 0u);
        g_api = 0;
        return 0;
    }
    {
        double t0 = ezTimeMsF();
        g_host = g_api->host_new((EzsGetProc)ezPlatformGLGetProc);
        ezPlatformGLStateReset();
        if (!g_host) {
            ezLogf("scene: the library refused this GL context: %s - scenes off\n",
                   api_error());
            return 0;
        }
        ezLogf("scene: %s up in %.0f ms\n", path, ezTimeMsF() - t0);
    }
    return 1;
}

ez2_scene *ez2_scene_open(const char *spec, int w, int h)
{
    ez2_scene *s;
    EzsScene *sc;
    unsigned char *black;

    if (!spec || !spec[0] || w <= 0 || h <= 0 || !host_up())
        return 0;
    sc = g_api->scene_open(g_host, spec);
    ezPlatformGLStateReset();
    if (!sc) {
        ezLogf("scene: %s did not open: %s\n", spec, api_error());
        return 0;
    }
    /* The picture lands in a texture the port owns and draws like any
     * other; the library only ever writes into it. */
    black = (unsigned char *)calloc((size_t)w * (size_t)h, 4);
    s = (ez2_scene *)calloc(1, sizeof *s);
    if (!black || !s) {
        free(black);
        free(s);
        g_api->scene_free(sc);
        return 0;
    }
    s->tex = ezTextureFromPixels(black, w, h);
    free(black);
    if (!s->tex) {
        g_api->scene_free(sc);
        free(s);
        return 0;
    }
    s->scene = sc;
    s->w = w;
    s->h = h;
    ezLogf("scene: %s at %dx%d\n", spec, w, h);
    return s;
}

void ez2_scene_close(ez2_scene *s)
{
    if (!s)
        return;
    if (s->count)
        ezLogf("scene: %u frames, mean %.2f ms in the library\n",
               s->count, s->sum_ms / s->count);
    if (s->scene && g_api) {
        g_api->scene_free(s->scene);
        ezPlatformGLStateReset();
    }
    ezTextureFree(s->tex);
    free(s);
}

int ez2_scene_draw(ez2_scene *s, const EzsClock *clock,
                   float x, float y, float w, float h)
{
    static int times = -1;
    double t0, t1;
    int rc;

    if (!s || s->failed)
        return 0;
    if (times < 0) {
        const char *e = getenv("EZ2_SCENE_TIMES");
        times = e ? atoi(e) : 0;
        /* 2 = wait for the GPU on both sides, so the figure is the scene's
         * whole cost and not just the commands it queued */
        if (times >= 2)
            g_finish = (void (*)(void))ezPlatformGLGetProc("glFinish");
    }
    if (g_finish)
        g_finish();
    t0 = ezTimeMsF();
    g_api->set_clock(s->scene, clock);
    rc = g_api->render(s->scene, ezTextureGL(s->tex), s->w, s->h);
    if (g_finish)
        g_finish();
    ezPlatformGLStateReset();
    t1 = ezTimeMsF();
    if (rc != 0) {
        ezLogf("scene: render failed (%d): %s - drawing without it\n", rc, api_error());
        s->failed = 1;
        return 0;
    }
    s->last_ms = t1 - t0;
    s->sum_ms += s->last_ms;
    s->count++;

    if (times) {
        if (!s->window_count)
            s->window_start = t0;
        s->window_ms += s->last_ms;
        s->window_count++;
        if (t1 - s->window_start >= 2000.0) {
            const unsigned *h = s->window_hits;

            ezLogf("scene: %u renders, mean %.2f ms%s - beat %.2f at %.1f bpm"
                   " - hits K%u C%u G%u M%u F%u, combo %.0f, gauge %.2f\n",
                   s->window_count, s->window_ms / s->window_count,
                   g_finish ? " with the GPU" : "", clock->beat, clock->bpm,
                   h[EZS_HIT_KOOL], h[EZS_HIT_COOL], h[EZS_HIT_GOOD],
                   h[EZS_HIT_MISS], h[EZS_HIT_FAIL], s->last_combo, s->last_gauge);
            s->window_ms = 0;
            s->window_count = 0;
            memset(s->window_hits, 0, sizeof s->window_hits);
        }
    }

    /* A plain textured quad, set up the way every such draw is (the D3D
     * shape: the caller binds and picks the combiner), opaque. */
    ezSetCombiner(0);
    ezBindTexture(0, s->tex);
    ezSetBlend(2, 1);                   /* ONE / ZERO: the picture is opaque */
    ezDrawTex(s->tex, x, y, w, h, 0xffffffffu);
    ezSetBlend(5, 6);
    ezBindTexture(0, 0);
    return 1;
}

void ez2_scene_signal(ez2_scene *s, unsigned id, float value)
{
    if (!s || s->failed)
        return;
    if (id == EZS_SIG_COMBO_COUNT)
        s->last_combo = value;
    else if (id == EZS_SIG_GAUGE)
        s->last_gauge = value;
    g_api->set_signal(s->scene, id, value);
}

void ez2_scene_hit(ez2_scene *s, unsigned kind, int lane, double song_ms)
{
    if (!s || s->failed)
        return;
    if (kind < EZS_HIT_KINDS)
        s->window_hits[kind]++;
    g_api->hit(s->scene, kind, lane, song_ms);
}

int ez2_scene_field(ez2_scene *s, const EzsNote *notes, int n,
                    const EzsLane *lanes, int lanes_n)
{
    if (!s || s->failed ||
        g_api->size < (uint32_t)(offsetof(EzsApi, set_field) + sizeof g_api->set_field))
        return 0;
    g_api->set_field(s->scene, notes, n, lanes, lanes_n);
    return 1;
}

double ez2_scene_last_ms(const ez2_scene *s)
{
    return s ? s->last_ms : 0.0;
}
