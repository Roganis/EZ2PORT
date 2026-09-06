/* The portable platform layer, on SDL3.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * SCOPE OF THIS FILE, honestly stated: it implements the frame loop, the two
 * fill primitives, the textured quad, blending and texture loading - enough to
 * prove the seam compiles and runs. Audio, input, the cabinet and the 3D
 * camera return failure or do nothing, and every one of those is marked TODO
 * with the address it owes.
 *
 * WHY SDL_Renderer AND WHY IT WILL NOT BE ENOUGH
 * SDL's 2D renderer covers the single-texture, one-blend-mode case exactly,
 * which is combiner modes 0..4 (KGraphics::m408130 @0x408130). Modes 5..15
 * program a SECOND texture stage with its own UV set and ops that have no
 * SDL_Renderer equivalent - MODULATE2X, ADDSIGNED, BLENDTEXTUREALPHA,
 * D3DTA_COMPLEMENT. Those need a programmable pipeline (SDL_GPU or GL) with
 * a fragment shader per recipe. ezSetCombiner therefore records the mode and
 * approximates 5..15 by their stage-0 half, and says so out loud once.
 */
#include "../platform.h"
#include "../common/ezanchor.h"
#include "../common/ezlate.h"
#include "../../ez2/abm.h"
#include "../../ez2/dds.h"
#include "../../ez2/textspec.h"
#include "../common/ezinput.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct EzTexture {
    SDL_Texture *tex;      /* owned unless `parent` is set */
    EzTexture   *parent;   /* non-null for an atlas sub-rect (loadTXG) */
    SDL_FRect    src;      /* region within tex */
    int          lw, lh;   /* the logical size, when the texels are an HD pack's */
};

/* The original's logical screen. 640x480 is hard-coded all over the game:
 * screenShot @0x40a7b0 builds a 640x480 DIB, setFade @0x40b080 covers the
 * screen with a (-5,-5)-(650,490) quad, drawRect flips about y = 479. */
#define EZ_SCREEN_W 640
#define EZ_SCREEN_H 480

static SDL_Window   *g_window;
static SDL_Renderer *g_renderer;
static int           g_flipY;

/* The canvas and the anchor transform live in ../common/ezanchor.c - one
 * copy for every backend; see ../platform.h and ../../WIDESCREEN.md. This
 * file reads them through ez_canvas_w/h and ez_xf_x/y/w/h, and hears about
 * changes in ezPlatformCanvasChanged. */
static int           g_combiner;
static int           g_warnedCombiner;
static EzTexture    *g_stage[4];
static SDL_BlendMode g_blend = SDL_BLENDMODE_BLEND;
/* True while the blend pair is the screen fade; see ezSetBlend. */
static int           g_fadeBlend;

void ezSetWindowSize(int w, int h)
{
    int cw = 0, ch = 0;

    if (g_window == 0 || w <= 0 || h <= 0)
        return;
    /* Already that size = nothing to ask the WM for. The settings page calls
     * this on every value step, most of which change no dimension. */
    SDL_GetWindowSize(g_window, &cw, &ch);
    if (cw == w && ch == h)
        return;
    SDL_SetWindowSize(g_window, w, h);
}

void ezSetFullscreen(int on)
{
    if (g_window == 0)
        return;
    if (!!(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) == !!on)
        return;
    SDL_SetWindowFullscreen(g_window, on ? true : false);
}

/* ezSetCanvas (../common/ezanchor.c) calls back here once the dimensions
 * have moved: the logical presentation is what letterboxes the canvas into
 * the window, so it has to follow the canvas. */
void ezPlatformCanvasChanged(void)
{
    if (g_renderer)
        SDL_SetRenderLogicalPresentation(g_renderer, ez_canvas_w(),
                                         ez_canvas_h(),
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX);
}

/* SDL's clip rect is in render (logical) coordinates, which under a logical
 * presentation is canvas space - the same units the caller passes. */
void ezSetClipRect(int x, int y, int w, int h)
{
    SDL_Rect r;

    if (g_renderer == 0)
        return;
    if (w <= 0 || h <= 0) {
        SDL_SetRenderClipRect(g_renderer, 0);
        return;
    }
    r.x = x; r.y = y; r.w = w; r.h = h;
    SDL_SetRenderClipRect(g_renderer, &r);
}

void ezClearClip(void)
{
    if (g_renderer)
        SDL_SetRenderClipRect(g_renderer, 0);
}

/* ---- lifecycle ---------------------------------------------------------- */

int ezPlatformInit(int width, int height, int fullscreen)
{
    if (width <= 0)  width  = ez_canvas_w();
    if (height <= 0) height = ez_canvas_h();

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("ezPlatformInit: SDL_Init: %s", SDL_GetError());
        return 0;
    }
    /* Controllers, opened here rather than left to whoever binds them: without
     * the joystick subsystem up, SDL sends no ADDED events either, so a pad
     * plugged in later would never be noticed. A machine with none is the
     * normal case and this quietly finds nothing. */
    ezPadRescan();
    if (!SDL_CreateWindowAndRenderer("EZ2AC", width, height,
                                     fullscreen ? SDL_WINDOW_FULLSCREEN : 0,
                                     &g_window, &g_renderer)) {
        SDL_Log("ezPlatformInit: CreateWindowAndRenderer: %s", SDL_GetError());
        SDL_Quit();
        return 0;
    }

    /* This is ezSetOutputRect's default and the modern answer to
     * KGraphics::m_destRect: the game draws in 640x480 and SDL letterboxes it
     * into whatever the window actually is. */
    SDL_SetRenderLogicalPresentation(g_renderer, ez_canvas_w(), ez_canvas_h(),
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    return 1;
}

void ezPlatformShutdown(void)
{
    if (g_renderer) { SDL_DestroyRenderer(g_renderer); g_renderer = 0; }
    if (g_window)   { SDL_DestroyWindow(g_window);     g_window = 0; }
    SDL_Quit();
}

int ezPlatformPump(void)
{
    SDL_Event e;
    int running = 1;

    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) {
            running = 0;
        } else if (e.type == SDL_EVENT_KEY_DOWN ||
                   e.type == SDL_EVENT_KEY_UP) {
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)
                running = 0;
            /* The event carries the time it ARRIVED, which is what judgement
             * needs - a level polled once a frame cannot resolve a 6 ms
             * window at 16.7 ms of granularity. SDL timestamps in ns. */
            ez2_input_key(e.key.scancode, e.type == SDL_EVENT_KEY_DOWN,
                          (unsigned int)(e.key.timestamp / 1000000u));
        } else if (e.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ||
                   e.type == SDL_EVENT_JOYSTICK_BUTTON_UP ||
                   e.type == SDL_EVENT_JOYSTICK_HAT_MOTION ||
                   e.type == SDL_EVENT_JOYSTICK_AXIS_MOTION ||
                   e.type == SDL_EVENT_JOYSTICK_ADDED ||
                   e.type == SDL_EVENT_JOYSTICK_REMOVED ||
                   e.type == SDL_EVENT_MOUSE_MOTION) {
            /* The device half, on the SAME timestamped path the keyboard
             * takes - a pad button must not be judged worse than a key just
             * because it arrived through a different queue. */
            ez2_pad_event(&e);
        }
    }
    /* After the queue is drained: the virtual turntable steps, and a
     * synthesised scratch hold that has run out is released. */
    ez2_pad_frame((unsigned int)SDL_GetTicks());
    return running;
}

/* ---- time --------------------------------------------------------------- */

unsigned int ezTimeMs(void)       { return (unsigned int)SDL_GetTicks(); }
double       ezTimeMsF(void)    { return (double)SDL_GetTicksNS() / 1e6; }
void ezSleepMs(unsigned int ms)   { SDL_Delay(ms); }

static int g_vsync = -1;
void ezSetVsync(int on)
{
    const char *vs = getenv("EZ2_VSYNC");
    if (vs && vs[0])
        on = atoi(vs) != 0;
    if (g_renderer && SDL_SetRenderVSync(g_renderer, on ? 1 : 0))
        g_vsync = on ? 1 : 0;
}
int ezVsyncActive(void) { return g_vsync > 0; }

/* ---- frame -------------------------------------------------------------- */

void ezBeginFrame(void)
{
    /* The original's m405e10 @0x405e10 pumps messages here, immediately before
     * BeginScene. Keeping that order matters: the game relies on input having
     * been serviced by the time the frame's logic runs. */
    ezPlatformPump();
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
}

void ezEndFrame(void)
{
    /* EndScene has no SDL equivalent; the present is the next call. */
}

void ezPresent(void)
{
    /* The late present (ezlate.h), the same gate the GL backend keeps. */
    if (!ez2_late_gate(SDL_GetTicksNS()))
        return;
    SDL_RenderPresent(g_renderer);
    ez2_late_returned(SDL_GetTicksNS());
}

void ezSetOutputRect(const int *ltrb)
{
    if (ltrb == 0) {
        SDL_SetRenderLogicalPresentation(g_renderer, ez_canvas_w(), ez_canvas_h(),
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX);
        return;
    }
    /* An explicit destination rectangle - the original's m_destRect path. SDL
     * expresses it as a viewport plus a stretch, which is what
     * SDL_LOGICAL_PRESENTATION_STRETCH does once the viewport is set. */
    {
        SDL_Rect r;
        r.x = ltrb[0];
        r.y = ltrb[1];
        r.w = ltrb[2] - ltrb[0];
        r.h = ltrb[3] - ltrb[1];
        SDL_SetRenderLogicalPresentation(g_renderer, ez_canvas_w(), ez_canvas_h(),
                                         SDL_LOGICAL_PRESENTATION_STRETCH);
        SDL_SetRenderViewport(g_renderer, &r);
    }
}

void ezSetFlipY(int on) { g_flipY = on; }

/* ---- colour ------------------------------------------------------------- */

static void split_argb(unsigned int argb, Uint8 *r, Uint8 *g, Uint8 *b, Uint8 *a)
{
    *a = (Uint8)((argb >> 24) & 0xff);
    *r = (Uint8)((argb >> 16) & 0xff);
    *g = (Uint8)((argb >>  8) & 0xff);
    *b = (Uint8)( argb        & 0xff);

    /* Under the fade blend the only channel that carries meaning is alpha
     * (setFade @0x40b080 passes `level << 24`, so RGB is zero). MOD multiplies
     * by RGB, so put the level there. */
    if (g_fadeBlend) {
        *r = *g = *b = *a;
        *a = 255;
    }
}

/* ---- textures ----------------------------------------------------------- */

static EzTexture *texture_from_hd_pack(const char *resolved);
static int read_abm_file(const char *path, ez2_image *img);
static EzTexture *texture_over_base(const char *resolved, const char *rel);

/* An RGBA buffer as a texture, with the LOGICAL size the draws see kept
 * apart from the texel count - the native-text path (ez2/textspec.h) and the
 * HD pack both hand over more texels than the 640-space art they stand in
 * for. `smooth` picks linear filtering for them; the game's own art keeps
 * nearest. The GL backend's `texture_from_rgba_ex` is the same contract; this
 * backend was missing it, so the native-text commit left it uncompilable. */
static EzTexture *texture_from_rgba_ex(const unsigned char *rgba, int w, int h,
                                       int lw, int lh, int smooth)
{
    SDL_Surface *surf;
    EzTexture *t;

    if (rgba == 0 || w <= 0 || h <= 0)
        return 0;
    surf = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32,
                                 (void *)rgba, w * 4);
    if (surf == 0)
        return 0;
    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (t == 0) {
        SDL_DestroySurface(surf);
        return 0;
    }
    t->tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    t->src.x = 0;
    t->src.y = 0;
    t->src.w = (float)w;
    t->src.h = (float)h;
    t->lw = lw > 0 ? lw : w;
    t->lh = lh > 0 ? lh : h;
    SDL_DestroySurface(surf);
    if (t->tex == 0) {
        SDL_free(t);
        return 0;
    }
    /* linear for the game's own art too - the cabinet's device filters
     * LINEAR (@0x405f80), see the GL backend */
    (void)smooth;
    SDL_SetTextureScaleMode(t->tex, SDL_SCALEMODE_LINEAR);
    return t;
}

EzTexture *ezTextureLoad(const char *path)
{
    char resolved[1024];
    unsigned char *bytes;
    ez2_image img;
    SDL_Surface *surf;
    EzTexture *t;
    FILE *f;
    long sz;
    size_t n;

    if (ezPathResolve(path, resolved, (int)sizeof resolved) == 0)
        SDL_strlcpy(resolved, path, sizeof resolved);

    f = fopen(resolved, "rb");
    if (f == 0) {
        /* A path not under the asset root falls through as a literal, and the
         * .bmp -> .abm rule has to apply there too. */
        char swapped[1024];

        if (ezPathBmpToAbm(resolved, swapped, (int)sizeof swapped)) {
            SDL_strlcpy(resolved, swapped, sizeof resolved);
            f = fopen(resolved, "rb");
        }
    }
    if (f == 0) {
        /* A PLATE THE MANIFEST NAMES NEEDS NO FILE. The port's own labels -
         * the CUSTOM bank on the category strip, the CUSTOM SONG badge -
         * have no game file to stand in for, and were rendered once as
         * 640-space bitmaps: blurry where every other label is native
         * (the owner, 2026-09-05). Such an entry renders here as any
         * other; the game's file only ever decided the texture EXISTS, and
         * the manifest can say that too. */
        if (ez2_textspec_count()) {
            char rel[1024];
            /* the requested name itself when the path is not under the
             * root - which it is not, when no file resolved it there */
            if (!(ezPathAssetRel(resolved, rel, (int)sizeof rel) && ez2_textspec_has(rel)))
                SDL_strlcpy(rel, path, sizeof rel);
            if (ez2_textspec_has(rel)) {
                int scale = 1, tw, th, lw, lh;
                unsigned char *rgba;
                {
                    int ww = 0, wh = 0;
                    if (g_window)
                        SDL_GetWindowSizeInPixels(g_window, &ww, &wh);
                    if (ww > 0)
                        scale = (ww + ez_canvas_w() - 1) / ez_canvas_w();
                }
                if (scale < 1) scale = 1;
                if (scale > 4) scale = 4;
                rgba = ez2_textspec_render(rel, scale, &tw, &th, &lw, &lh);
                if (getenv("EZ2_TRACE_TEXTURES"))
                    fprintf(stderr, "texture: %s\n  text: %s (no file behind it)\n",
                            rel, rgba ? "rendered" : "entry but no face");
                if (rgba) {
                    t = texture_from_rgba_ex(rgba, tw, th, lw, lh, 1);
                    free(rgba);
                    if (t) return t;
                }
            }
        }
        SDL_Log("ezTextureLoad: %s: cannot open", resolved);
        return 0;
    }
    /* native text first, then the HD pack (see the GL backend) */
    if (ez2_textspec_count()) {
        char rel[1024];
        if (ezPathAssetRel(resolved, rel, (int)sizeof rel) && ez2_textspec_has(rel)) {
            int scale = 1, tw, th, lw, lh, ww = 0, wh = 0;
            unsigned char *rgba;
            if (ez2_textspec_over_base(rel)) {
                t = texture_over_base(resolved, rel);
                if (t) { fclose(f); return t; }
                goto no_native;         /* the game's bitmap, never the words alone */
            }
            if (g_window)
                SDL_GetWindowSizeInPixels(g_window, &ww, &wh);
            if (ww > 0)
                scale = (ww + ez_canvas_w() - 1) / ez_canvas_w();
            if (scale < 1) scale = 1;
            if (scale > 4) scale = 4;
            rgba = ez2_textspec_render(rel, scale, &tw, &th, &lw, &lh);
            if (rgba) {
                t = texture_from_rgba_ex(rgba, tw, th, lw, lh, 1);
                free(rgba);
                if (t) { fclose(f); return t; }
            }
        }
    }
no_native:
    if (ezHdPack()) {
        t = texture_from_hd_pack(resolved);
        if (t) { fclose(f); return t; }
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)SDL_malloc((size_t)sz);
    if (bytes == 0) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);

    /* THE GAME'S TEXTURES ARE .abm, NOT .bmp - there is not one .bmp in the
     * asset tree (docs/PORTING.md section 8). This backend used SDL_LoadBMP
     * until the cross-backend check drew a black frame and said otherwise; it
     * had never loaded a game texture at all. */
    if (ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) {
        SDL_Log("ezTextureLoad: %s is not an .abm", resolved);
        SDL_free(bytes);
        return 0;
    }
    SDL_free(bytes);
    /* BLACK ONLY, because that is all the engine keys. KGraphics::loadTexture
     * @0x408d00 (../../../src/loadtexture.cpp, matched) sets the key on every
     * texture it loads and sets it to ZERO:
     *
     *     (a quoted block of the reconstruction is left out of this copy)
     *
     * There is no white key in the original, and the white heuristic here was
     * punching bright art out of its own texture: the title corridor's lit
     * floor panels are near-white, so on the frames whose border happened to
     * sample white the panels went transparent and the screen flickered
     * black. 807 of the 34,210 shipped system textures key on white and
     * nothing else - every one of them was being cut against a colour the
     * game never cuts on. */
    ez2_image_punch_key(&img, 0);

    surf = SDL_CreateSurfaceFrom(img.width, img.height,
                                 SDL_PIXELFORMAT_ABGR8888,
                                 img.rgba, img.width * 4);
    if (surf == 0) { ez2_image_free(&img); return 0; }

    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (t == 0) {
        SDL_DestroySurface(surf);
        ez2_image_free(&img);
        return 0;
    }
    t->tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    t->src.x = 0;
    t->src.y = 0;
    t->src.w = (float)img.width;
    t->src.h = (float)img.height;
    SDL_DestroySurface(surf);
    ez2_image_free(&img);

    if (t->tex == 0) {
        SDL_Log("ezTextureLoad: %s: %s", resolved, SDL_GetError());
        SDL_free(t);
        return 0;
    }
    return t;
}

EzTexture *ezTextureSub(EzTexture *atlas, int x, int y, int w, int h)
{
    EzTexture *t;

    if (atlas == 0)
        return 0;
    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (t == 0)
        return 0;

    t->tex    = atlas->tex;
    t->parent = atlas->parent ? atlas->parent : atlas;
    t->src.x  = atlas->src.x + (float)x;
    t->src.y  = atlas->src.y + (float)y;
    t->src.w  = (float)w;
    t->src.h  = (float)h;
    return t;
}

void ezTextureFree(EzTexture *t)
{
    if (t == 0)
        return;
    if (t->parent == 0 && t->tex)   /* sub-textures do not own their pixels */
        SDL_DestroyTexture(t->tex);
    SDL_free(t);
}

/* The HD pack's texture for a resolved game path (platform.h), linear
 * filtered, at the original's logical size; NULL when the pack has none. */
/* A LIFTED PLATE (the GL backend's texture_over_base, same contract): the
 * words rendered over the pack's cleaned copy, or over the game's own file
 * keyed when the pack has none. */
static int path_is_dds(const char *p)
{
    size_t n = strlen(p);
    return n > 4 && (strcmp(p + n - 4, ".dds") == 0 || strcmp(p + n - 4, ".DDS") == 0);
}

static int read_abm_file(const char *path, ez2_image *img)
{
    FILE *f;
    unsigned char *bytes;
    long sz;
    size_t n;
    int ok;

    if (path_is_dds(path)) {
        /* the pack's compressed form (ez2/dds.h), decoded here since this
         * backend has no GPU decode; its alpha is real */
        memset(img, 0, sizeof *img);
        if (!ez2_dds_read_rgba(path, &img->rgba, &img->width, &img->height))
            return 0;
        img->has_alpha = 1;
        img->bpp = 32;
        return 1;
    }
    f = fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    ok = ez2_abm_decode(bytes, n, img) == EZ2_ABM_OK;
    free(bytes);
    return ok;
}

static EzTexture *texture_over_base(const char *resolved, const char *rel)
{
    char hd[1024], head[0x36];
    ez2_image img;
    int lw = 0, lh = 0, bpp, ver, have = 0;
    unsigned char *rgba;
    EzTexture *t = 0;
    FILE *f;

    f = fopen(resolved, "rb");
    if (f) {
        size_t n = fread(head, 1, sizeof head, f);
        fclose(f);
        if (n == sizeof head && ez2_abm_probe((unsigned char *)head, n, &lw, &lh, &bpp, &ver) != EZ2_ABM_OK)
            lw = lh = 0;
        if (lh < 0) lh = -lh;
    }
    if (ezHdPack() && ezPathHdResolve(resolved, hd, (int)sizeof hd) && read_abm_file(hd, &img)) {
        if (!img.has_alpha && img.bpp < 32)
            ez2_image_punch_key(&img, 0);
        have = 1;
    }
    if (!have) {
        int ww = 0, wh = 0, k;
        unsigned char *big;
        if (!read_abm_file(resolved, &img))
            return 0;
        if (!img.has_alpha)
            ez2_image_punch_key(&img, 0);
        lw = img.width; lh = img.height;
        /* the game's own words are still in it: clean the manifest's boxes,
         * then scale it up so the words render sharp at the window */
        ez2_textspec_clean(rel, img.rgba, img.width, img.height, lw, lh);
        if (g_window)
            SDL_GetWindowSizeInPixels(g_window, &ww, &wh);
        k = ww > 0 ? (ww + ez_canvas_w() - 1) / ez_canvas_w() : 1;
        if (k < 1) k = 1;
        if (k > 4) k = 4;
        if (k > 1 && (big = ez2_textspec_upscale(img.rgba, img.width, img.height, k)) != 0) {
            free(img.rgba);
            img.rgba = big; img.width *= k; img.height *= k;
        }
    }
    if (lw <= 0) { lw = img.width; lh = img.height; }
    /* a pack copy upscaled with the words in it: clean them here */
    if (have && ez2_textspec_clean_pack(rel))
        ez2_textspec_clean(rel, img.rgba, img.width, img.height, lw, lh);
    rgba = ez2_textspec_render_over(rel, img.rgba, img.width, img.height, lw, lh);
    if (rgba) {
        t = texture_from_rgba_ex(rgba, img.width, img.height, lw, lh, 1);
        free(rgba);
    }
    ez2_image_free(&img);
    return t;
}

static EzTexture *texture_from_hd_pack(const char *resolved)
{
    char hd[1024];
    unsigned char *bytes, head[0x36];
    size_t n;
    long sz;
    FILE *f;
    ez2_image img;
    SDL_Surface *surf;
    EzTexture *t;
    int lw = 0, lh = 0, bpp, ver;

    if (!ezPathHdResolve(resolved, hd, (int)sizeof hd))
        return 0;
    f = fopen(resolved, "rb");
    if (f) {
        n = fread(head, 1, sizeof head, f);
        fclose(f);
        if (n == sizeof head && ez2_abm_probe(head, n, &lw, &lh, &bpp, &ver) != EZ2_ABM_OK)
            lw = lh = 0;
        if (lh < 0) lh = -lh;
    }
    if (path_is_dds(hd)) {
        if (!read_abm_file(hd, &img))
            return 0;
    } else {
    f = fopen(hd, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    bytes = (unsigned char *)SDL_malloc((size_t)sz);
    if (!bytes) { fclose(f); return 0; }
    n = fread(bytes, 1, (size_t)sz, f);
    fclose(f);
    if (ez2_abm_decode(bytes, n, &img) != EZ2_ABM_OK) {
        SDL_free(bytes);
        return 0;
    }
    SDL_free(bytes);
    }
    /* A PACK FILE'S ALPHA IS THE WHOLE STORY. hdpack.py writes 32-bit with
     * the alpha it means - a cutout's edge, or 255 everywhere for art that
     * had no key - and the upscaler drives dark texels to exact zero where
     * the game's own art never has one (its masks are (8,8,8) on white).
     * Punching the game's key into such a file cut holes in every mask of
     * the pack once the key stopped depending on the border (the owner,
     * 2026-09-05). So the key is punched only into a 24-bit file in the
     * pack, which is hand-dropped game-style art, never into the tool's. */
    if (!img.has_alpha && img.bpp < 32)
        ez2_image_punch_key(&img, 0);
    surf = SDL_CreateSurfaceFrom(img.width, img.height, SDL_PIXELFORMAT_RGBA32,
                                 img.rgba, img.width * 4);
    if (!surf) { ez2_image_free(&img); return 0; }
    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (!t) { SDL_DestroySurface(surf); ez2_image_free(&img); return 0; }
    t->tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    t->src.x = 0; t->src.y = 0;
    t->src.w = (float)img.width; t->src.h = (float)img.height;
    t->lw = lw; t->lh = lh;
    SDL_DestroySurface(surf);
    ez2_image_free(&img);
    if (!t->tex) { SDL_free(t); return 0; }
    SDL_SetTextureScaleMode(t->tex, SDL_SCALEMODE_LINEAR);
    return t;
}

void ezTextureSize(EzTexture *t, int *w, int *h)
{
    if (w) *w = t ? (t->lw > 0 ? t->lw : (int)t->src.w) : 0;
    if (h) *h = t ? (t->lh > 0 ? t->lh : (int)t->src.h) : 0;
}

/* ---- render state ------------------------------------------------------- */

/* D3DBLEND, from the values setBlend @0x40a490 is called with. */
enum {
    D3DBLEND_ZERO = 1, D3DBLEND_ONE, D3DBLEND_SRCCOLOR, D3DBLEND_INVSRCCOLOR,
    D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, D3DBLEND_DESTALPHA,
    D3DBLEND_INVDESTALPHA, D3DBLEND_DESTCOLOR, D3DBLEND_INVDESTCOLOR,
    D3DBLEND_SRCALPHASAT
};

static SDL_BlendFactor d3d_factor(int f)
{
    switch (f) {
    case D3DBLEND_ZERO:          return SDL_BLENDFACTOR_ZERO;
    case D3DBLEND_ONE:           return SDL_BLENDFACTOR_ONE;
    case D3DBLEND_SRCCOLOR:      return SDL_BLENDFACTOR_SRC_COLOR;
    case D3DBLEND_INVSRCCOLOR:   return SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
    case D3DBLEND_SRCALPHA:      return SDL_BLENDFACTOR_SRC_ALPHA;
    case D3DBLEND_INVSRCALPHA:   return SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    case D3DBLEND_DESTALPHA:     return SDL_BLENDFACTOR_DST_ALPHA;
    case D3DBLEND_INVDESTALPHA:  return SDL_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
    case D3DBLEND_DESTCOLOR:     return SDL_BLENDFACTOR_DST_COLOR;
    case D3DBLEND_INVDESTCOLOR:  return SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR;
    /* SRCALPHASAT has no SDL equivalent. It is not known to be used; if a
     * frame ever needs it this whole path is going to a shader anyway. */
    default:                     return SDL_BLENDFACTOR_ONE;
    }
}

void ezSetBlend(int srcFactor, int dstFactor)
{
    SDL_BlendMode m;

    /* ZERO/SRCALPHA is the screen fade - KGraphics::setFade @0x40b080 sets
     * exactly this pair and then covers the screen with a quad whose only
     * meaningful channel is alpha, so the framebuffer is scaled by it:
     *
     *     dst = 0 * src + srcAlpha * dst
     *
     * That is SDL_BLENDMODE_MOD (dst = src * dst) with the alpha replicated
     * into RGB, which every renderer supports. Special-casing it is worth a
     * branch: it is used on every screen transition, and the generic fallback
     * below gets it exactly BACKWARDS (alpha 255 means "no fade" here and
     * "fully opaque black" under normal alpha blending, so the screen goes
     * black precisely when the fade is off). */
    g_fadeBlend = (srcFactor == D3DBLEND_ZERO && dstFactor == D3DBLEND_SRCALPHA);
    if (g_fadeBlend) {
        g_blend = SDL_BLENDMODE_MOD;
        SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
        return;
    }

    m = SDL_ComposeCustomBlendMode(
        d3d_factor(srcFactor), d3d_factor(dstFactor), SDL_BLENDOPERATION_ADD,
        d3d_factor(srcFactor), d3d_factor(dstFactor), SDL_BLENDOPERATION_ADD);

    /* A composed mode is not necessarily SUPPORTED - the software renderer
     * refuses most of them, including plain SRCALPHA/INVSRCALPHA. Find out
     * here, once, rather than at every draw: SDL_SetRenderDrawBlendMode
     * failing leaves the PREVIOUS mode in place, which is worse than a
     * documented fallback. */
    if (!SDL_SetRenderDrawBlendMode(g_renderer, m)) {
        static int warned;
        if (!warned) {
            warned = 1;
            SDL_Log("ezSetBlend: this renderer rejects composed blend modes "
                    "(first was D3DBLEND %d/%d: %s); using the nearest stock "
                    "mode. One more reason the final renderer wants a shader.",
                    srcFactor, dstFactor, SDL_GetError());
        }
        /* Nearest stock equivalents for the pairs the engine actually uses. */
        if (srcFactor == D3DBLEND_ONE && dstFactor == D3DBLEND_ONE)
            m = SDL_BLENDMODE_ADD;
        else if (dstFactor == D3DBLEND_ZERO)
            m = SDL_BLENDMODE_NONE;
        else
            m = SDL_BLENDMODE_BLEND;
        SDL_SetRenderDrawBlendMode(g_renderer, m);
    }
    g_blend = m;
}

void ezBindTexture(int stage, EzTexture *t)
{
    if (stage >= 0 && stage < 4)
        g_stage[stage] = t;
}

void ezSetCombiner(int mode)
{
    g_combiner = mode;
    if (mode >= 5 && !g_warnedCombiner) {
        g_warnedCombiner = 1;
        SDL_Log("ezSetCombiner: mode %d needs a second texture stage; "
                "SDL_Renderer approximates it with stage 0 only. "
                "See KGraphics::m408130 @0x408130.", mode);
    }
}

/* ---- drawing ------------------------------------------------------------ */

/* drawRect @0x40a4c0 mirrors about y = 479 (the last scanline of 480). */
static void flip_edges_f(float *top, float *bottom)
{
    if (g_flipY) {
        float t = 479.0f - *bottom;
        float b = 479.0f - *top;
        *top = t;
        *bottom = b;
    }
}

void ezDrawRect(float left, float top, float right, float bottom,
                unsigned int argb)
{
    SDL_FRect r;
    Uint8 cr, cg, cb, ca;

    flip_edges_f(&top, &bottom);
    split_argb(argb, &cr, &cg, &cb, &ca);

    /* The original writes every coordinate one pixel low. */
    r.x = ez_xf_x(left - 1.0f);
    r.y = ez_xf_y(top - 1.0f);
    r.w = ez_xf_w(right - left);
    r.h = ez_xf_h(bottom - top);

    SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderFillRect(g_renderer, &r);
}

void ezDrawRectV(float left, float top, float right, float bottom,
                 unsigned int top_argb, unsigned int bottom_argb)
{
    /* SDL_Renderer has no per-vertex colour on a plain fill; eight bands
     * lerped between the two colours stand in for the ramp. */
    int i;
    const int bands = 8;

    for (i = 0; i < bands; i++) {
        float t0 = (float)i / bands, t1 = (float)(i + 1) / bands;
        float tm = (t0 + t1) * 0.5f;
        unsigned int c = 0;
        int sh;
        for (sh = 0; sh < 32; sh += 8) {
            unsigned a = (top_argb >> sh) & 255, b = (bottom_argb >> sh) & 255;
            unsigned m = (unsigned)(a + (b - (float)a) * tm + 0.5f);
            c |= (m & 255) << sh;
        }
        ezDrawRect(left, top + (bottom - top) * t0, right,
                   top + (bottom - top) * t1, c);
    }
}

void ezDrawTex(EzTexture *t, float x, float y, float w, float h,
               unsigned int argb)
{
    SDL_FRect dst;
    Uint8 cr, cg, cb, ca;
    float top, bottom;

    if (t == 0 || t->tex == 0)
        return;

    /* A zero width or height means the texture's own size. */
    if (w == 0.0f) w = t->lw > 0 ? (float)t->lw : t->src.w;
    if (h == 0.0f) h = t->lh > 0 ? (float)t->lh : t->src.h;

    top = y;
    bottom = y + h;
    flip_edges_f(&top, &bottom);

    dst.x = ez_xf_x(x - 1.0f);
    dst.y = ez_xf_y(top - 1.0f);
    dst.w = ez_xf_w(w);
    dst.h = ez_xf_h(h);

    split_argb(argb, &cr, &cg, &cb, &ca);
    SDL_SetTextureBlendMode(t->tex, g_blend);
    SDL_SetTextureColorMod(t->tex, cr, cg, cb);
    SDL_SetTextureAlphaMod(t->tex, ca);
    SDL_RenderTexture(g_renderer, t->tex, &t->src, &dst);
}

void ezFillRect(int x, int y, int w, int h, unsigned int argb)
{
    SDL_FRect r;
    Uint8 cr, cg, cb, ca;

    /* A zero width or height means the whole screen - KGraphics::m_width and
     * m_height at +0x10/+0x14, always 640x480 - or the whole CANVAS under
     * EZ_ANCHOR_CANVAS. Resolved in ezanchor.c so both backends agree. */
    ez_fill_default_size(&w, &h);

    /* m40a6a0 mirrors about y = 480, one line off from drawRect's 479. That
     * asymmetry is in the original (wip/kgraphics-colorfill.cpp) and it also
     * produces a rectangle whose bottom is ABOVE its top, which DirectDraw
     * treats as empty. Reproduced, because a screen that goes blank when the
     * flip is on is a real behaviour the port should not silently "fix". */
    if (g_flipY) {
        int top    = 480 - y;
        int bottom = (480 - y) - h;
        r.y = (float)(bottom < top ? bottom : top);
        r.h = (float)(bottom < top ? top - bottom : bottom - top);
        if (bottom == top)
            return;
    } else {
        r.y = (float)y;
        r.h = (float)h;
    }
    r.x = (float)x;
    r.w = (float)w;

    /* The anchor, last - r.y/r.h are already settled above. */
    r.x = ez_xf_x(r.x);
    r.w = ez_xf_w(r.w);
    r.y = ez_xf_y(r.y);
    r.h = ez_xf_h(r.h);

    split_argb(argb, &cr, &cg, &cb, &ca);
    /* A COLORFILL blit does not blend - it writes the colour. */
    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderFillRect(g_renderer, &r);
    SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
}

static int g_text_scale = 2;

/* The built-in font's cell multiplier. An application font is drawn at its own
 * size times this, exactly as the GL backend does it. */
void ezSetTextScale(int scale) { g_text_scale = scale > 0 ? scale : 1; }

static EzTextDecode g_text_decode;
static void        *g_text_ctx;

void ezSetTextFont(EzTextDecode fn, void *ctx)
{
    g_text_decode = fn;
    g_text_ctx    = ctx;
}

/* A textured quad from four corners. SDL_Renderer has no such primitive, so
 * this is two triangles through SDL_RenderGeometry - which is exactly what the
 * GL backend's strip is, written the other way round.
 *
 * The corners arrive going ROUND the quad (TL, TR, BR, BL); a triangle list
 * wants 0-1-2 and 0-2-3, so no permutation is needed here, unlike the strip. */
void ezDrawQuad(const float *xy8, const float *uv4, unsigned int argb)
{
    SDL_Vertex v[4];
    const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    Uint8 cr, cg, cb, ca;
    float u0, v0, u1, v1;
    const float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    const float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    int i;

    if (xy8 == 0 || uv4 == 0 || g_stage[0] == 0)
        return;

    u0 = uv4[0];
    v0 = uv4[1];
    u1 = uv4[0] + uv4[2];        /* the rect is an offset and a SIZE */
    v1 = uv4[1] + uv4[3];

    split_argb(argb, &cr, &cg, &cb, &ca);
    for (i = 0; i < 4; i++) {
        float y = xy8[i * 2 + 1];

        if (g_flipY)
            y = 479.0f - y;
        v[i].position.x = ez_xf_x(xy8[i * 2] - 1.0f);
        v[i].position.y = ez_xf_y(y - 1.0f);
        v[i].tex_coord.x = us[i] ? u1 : u0;
        v[i].tex_coord.y = vs[i] ? v1 : v0;
        v[i].color.r = cr / 255.0f;
        v[i].color.g = cg / 255.0f;
        v[i].color.b = cb / 255.0f;
        v[i].color.a = ca / 255.0f;
    }

    SDL_SetTextureBlendMode(g_stage[0]->tex, g_blend);
    SDL_RenderGeometry(g_renderer, g_stage[0]->tex, v, 4, idx, 6);
}

/* A texture from pixels the application already has, and a way to replace them
 * every frame - what a decoded video frame needs, since nothing on disk
 * corresponds to it. STREAMING rather than STATIC because ezTextureUpdate is
 * the per-frame call. */
EzTexture *ezTextureFromPixels(const void *rgba, int w, int h)
{
    EzTexture *t;

    if (rgba == 0 || w <= 0 || h <= 0 || g_renderer == 0)
        return 0;
    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (t == 0)
        return 0;
    t->tex = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ABGR8888,
                               SDL_TEXTUREACCESS_STREAMING, w, h);
    if (t->tex == 0) {
        SDL_free(t);
        return 0;
    }
    t->src.x = t->src.y = 0.0f;
    t->src.w = (float)w;
    t->src.h = (float)h;
    SDL_UpdateTexture(t->tex, 0, rgba, w * 4);
    return t;
}

void ezTextureUpdate(EzTexture *t, const void *rgba)
{
    if (t == 0 || t->tex == 0 || rgba == 0)
        return;
    SDL_UpdateTexture(t->tex, 0, rgba, (int)t->src.w * 4);
}

void ezDrawText(int x, int y, const char *utf8, unsigned int argb)
{
    Uint8 cr, cg, cb, ca;

    /* The game's own font when the application has one - see platform.h. */
    if (g_text_decode) {
        const char *q = utf8;
        EzTextGlyph gl;
        int px = x;

        split_argb(argb, &cr, &cg, &cb, &ca);
        SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
        while (g_text_decode(g_text_ctx, &q, &gl)) {
            int row, col;

            for (row = 0; gl.bits && row < gl.h; row++)
                for (col = 0; col < gl.w; col++)
                    if (gl.bits[row * gl.stride + (col >> 3)] &
                        (unsigned char)(1u << (col & 7))) {
                        SDL_FRect r;
                        r.x = (float)(px + col * g_text_scale);
                        r.y = (float)(y + row * g_text_scale);
                        r.w = r.h = (float)g_text_scale;
                        SDL_RenderFillRect(g_renderer, &r);
                    }
            px += gl.advance * g_text_scale;
        }
        return;
    }

    /* No application font installed: SDL's debug font, which is ASCII-only and
     * 8x8. Not a TODO any more - ez2/font.c reads the game's own and the
     * branch above draws it; this is what is left for a caller that has not
     * supplied one, and for a tree with no fontEn.dat in it. */
    split_argb(argb, &cr, &cg, &cb, &ca);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderDebugText(g_renderer, (float)x, (float)y, utf8);
}

/* The GL backend's twin. SDL_RenderReadPixels picks its own format, so the
 * surface is converted before it is read rather than assumed. */
int ezFrameLuma(void)
{
    SDL_Surface *s = SDL_RenderReadPixels(g_renderer, 0);
    SDL_Surface *c;
    unsigned long long sum = 0;
    unsigned long count = 0;
    int y, x;

    if (s == 0)
        return -1;
    c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(s);
    if (c == 0)
        return -1;
    for (y = 0; y < c->h; y++) {
        const unsigned char *row = (const unsigned char *)c->pixels + y * c->pitch;

        for (x = 0; x < c->w; x += 4) {
            const unsigned char *p = row + x * 4;

            sum += (299u * p[0] + 587u * p[1] + 114u * p[2]) / 1000u;
            count++;
        }
    }
    SDL_DestroySurface(c);
    return count ? (int)(sum / count) : -1;
}

int ezScreenShot(const char *path)
{
    SDL_Surface *s = SDL_RenderReadPixels(g_renderer, 0);
    int ok;

    if (s == 0)
        return 0;
    ok = SDL_SaveBMP(s, path);
    SDL_DestroySurface(s);
    return ok;
}

/* ---- 3D ----------------------------------------------------------------- */
/* TODO. SDL_Renderer has no camera. The 2D path is pre-transformed (FVF
 * XYZRHW, wip/drawrect.cpp) so nothing drawn so far needs these; they matter
 * for the background meshes - createFlag @0x406620 - and are why the renderer
 * will eventually be SDL_GPU or GL rather than SDL_Renderer. */
void ezSetCamera(const float *eye3, const float *at3, const float *up3)
{
    (void)eye3; (void)at3; (void)up3;
}

void ezSetProjection(float nearZ, float farZ, float fovRadians)
{
    (void)nearZ; (void)farZ; (void)fovRadians;
}

/* ---- audio -------------------------------------------------------------- */
/* Audio is platform/common/ezaudio.c now - one implementation, both backends.
 * This backend had seven stubs returning nothing, which is the other half of
 * why ez2play was GL-only. */

/* ---- input -------------------------------------------------------------- */
/* Input is platform/common/ezinput.c now - one implementation, both backends.
 * This backend had none at all, which is why ez2play was GL-only. */


/* ---- cabinet I/O -------------------------------------------------------- */
/* Reporting "no board" is a complete and CORRECT implementation for a port:
 * the original already gates all 24 port instructions on the flag at 0x4200f4,
 * so the no-I/O-board path is the game's own. 2EZConfig V2's ez2dj-io is the
 * reference if real board emulation is ever wanted (port/ATTRIBUTION.md). */
int  ezCabinetPresent(void)               { return 0; }
int  ezCabinetRead(int port)              { (void)port; return 0xff; }
void ezCabinetWrite(int port, int value)  { (void)port; (void)value; }

/* ---- files -------------------------------------------------------------- */
/* ezPathResolve and ezSetAssetRoot live in platform/common/ezpath.c - every
   backend needs the same thing. */
