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

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>

struct EzTexture {
    SDL_Texture *tex;      /* owned unless `parent` is set */
    EzTexture   *parent;   /* non-null for an atlas sub-rect (loadTXG) */
    SDL_FRect    src;      /* region within tex */
};

/* The original's logical screen. 640x480 is hard-coded all over the game:
 * screenShot @0x40a7b0 builds a 640x480 DIB, setFade @0x40b080 covers the
 * screen with a (-5,-5)-(650,490) quad, drawRect flips about y = 479. */
#define EZ_SCREEN_W 640
#define EZ_SCREEN_H 480

static SDL_Window   *g_window;
static SDL_Renderer *g_renderer;
static int           g_flipY;
static int           g_combiner;
static int           g_warnedCombiner;
static EzTexture    *g_stage[4];
static SDL_BlendMode g_blend = SDL_BLENDMODE_BLEND;
/* True while the blend pair is the screen fade; see ezSetBlend. */
static int           g_fadeBlend;

/* ---- lifecycle ---------------------------------------------------------- */

int ezPlatformInit(int width, int height, int fullscreen)
{
    if (width <= 0)  width  = EZ_SCREEN_W;
    if (height <= 0) height = EZ_SCREEN_H;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("ezPlatformInit: SDL_Init: %s", SDL_GetError());
        return 0;
    }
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
    SDL_SetRenderLogicalPresentation(g_renderer, EZ_SCREEN_W, EZ_SCREEN_H,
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
        if (e.type == SDL_EVENT_QUIT)
            running = 0;
        else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)
            running = 0;
    }
    return running;
}

/* ---- time --------------------------------------------------------------- */

unsigned int ezTimeMs(void)       { return (unsigned int)SDL_GetTicks(); }
void ezSleepMs(unsigned int ms)   { SDL_Delay(ms); }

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
    SDL_RenderPresent(g_renderer);
}

void ezSetOutputRect(const int *ltrb)
{
    if (ltrb == 0) {
        SDL_SetRenderLogicalPresentation(g_renderer, EZ_SCREEN_W, EZ_SCREEN_H,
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
        SDL_SetRenderLogicalPresentation(g_renderer, EZ_SCREEN_W, EZ_SCREEN_H,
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

EzTexture *ezTextureLoad(const char *path)
{
    char resolved[1024];
    SDL_Surface *surf;
    EzTexture *t;

    if (ezPathResolve(path, resolved, (int)sizeof resolved) == 0)
        SDL_strlcpy(resolved, path, sizeof resolved);

    /* The game's textures are .bmp (src/showcredit.cpp loads "Freeplay.bmp",
     * "Credits.bmp", ...), which SDL reads without SDL_image. Other formats
     * will need one. */
    surf = SDL_LoadBMP(resolved);
    if (surf == 0) {
        SDL_Log("ezTextureLoad: %s: %s", resolved, SDL_GetError());
        return 0;
    }

    t = (EzTexture *)SDL_calloc(1, sizeof *t);
    if (t == 0) { SDL_DestroySurface(surf); return 0; }

    t->tex = SDL_CreateTextureFromSurface(g_renderer, surf);
    t->src.x = 0;
    t->src.y = 0;
    t->src.w = (float)surf->w;
    t->src.h = (float)surf->h;
    SDL_DestroySurface(surf);

    if (t->tex == 0) {
        SDL_Log("ezTextureLoad: %s: %s", resolved, SDL_GetError());
        SDL_free(t);
        return 0;
    }
    /* Nearest, not linear: the original is a fixed 640x480 arcade target and
     * the art is authored per-pixel. */
    SDL_SetTextureScaleMode(t->tex, SDL_SCALEMODE_NEAREST);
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

void ezTextureSize(EzTexture *t, int *w, int *h)
{
    if (w) *w = t ? (int)t->src.w : 0;
    if (h) *h = t ? (int)t->src.h : 0;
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
    r.x = left - 1.0f;
    r.y = top - 1.0f;
    r.w = right - left;
    r.h = bottom - top;

    SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderFillRect(g_renderer, &r);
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
    if (w == 0.0f) w = t->src.w;
    if (h == 0.0f) h = t->src.h;

    top = y;
    bottom = y + h;
    flip_edges_f(&top, &bottom);

    dst.x = x - 1.0f;
    dst.y = top - 1.0f;
    dst.w = w;
    dst.h = h;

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
     * m_height at +0x10/+0x14, which for this game are always 640x480. */
    if (w == 0) w = EZ_SCREEN_W;
    if (h == 0) h = EZ_SCREEN_H;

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

    split_argb(argb, &cr, &cg, &cb, &ca);
    /* A COLORFILL blit does not blend - it writes the colour. */
    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderFillRect(g_renderer, &r);
    SDL_SetRenderDrawBlendMode(g_renderer, g_blend);
}

void ezDrawText(int x, int y, const char *utf8, unsigned int argb)
{
    Uint8 cr, cg, cb, ca;

    /* SDL's built-in debug font is ASCII-only and 8x8. drawTextf's strings are
     * CP949 Korean as well (src/testinput.cpp), so this is a placeholder that
     * makes the operator pages legible, not the final text path.
     * TODO: a real font. drawTextf @ src/stubs.cpp:942 (STUB). */
    split_argb(argb, &cr, &cg, &cb, &ca);
    SDL_SetRenderDrawColor(g_renderer, cr, cg, cb, ca);
    SDL_RenderDebugText(g_renderer, (float)x, (float)y, utf8);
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
/* TODO. EzSubsystem's DirectSound half; the mixer is at +0x54 and the game is
 * 44.1 kHz (docs/PORTING.md section 5). Nothing here yet. */
EzSound *ezSoundLoad(const char *path)          { (void)path; return 0; }
void     ezSoundFree(EzSound *s)                { (void)s; }
void     ezSoundPlay(EzSound *s, int loop)      { (void)s; (void)loop; }
void     ezSoundStop(EzSound *s)                { (void)s; }
void     ezSoundVolume(EzSound *s, int v)       { (void)s; (void)v; }
void     ezSoundPan(EzSound *s, int p)          { (void)s; (void)p; }
int      ezSoundPlaying(EzSound *s)             { (void)s; return 0; }

/* ---- input -------------------------------------------------------------- */
/* TODO. Obj40C180's polled DirectInput half - 128 channels, four-state press
 * tracker (include/bigbase.h). The keyboard state below is a placeholder so
 * the seam is callable; it maps nothing yet. */
void ezInputPoll(void) { }

int ezInputDown(int channel)
{
    (void)channel;
    return 0;
}

/* ---- cabinet I/O -------------------------------------------------------- */
/* Reporting "no board" is a complete and CORRECT implementation for a port:
 * the original already gates all 24 port instructions on the flag at 0x4200f4,
 * so the no-I/O-board path is the game's own. 2EZConfig V2's ez2dj-io is the
 * reference if real board emulation is ever wanted (port/ATTRIBUTION.md). */
int  ezCabinetPresent(void)               { return 0; }
int  ezCabinetRead(int port)              { (void)port; return 0xff; }
void ezCabinetWrite(int port, int value)  { (void)port; (void)value; }

/* ---- files -------------------------------------------------------------- */

static const char *g_assetRoot = ".";

void ezSetAssetRoot(const char *root)   /* not in the seam; bring-up helper */
{
    g_assetRoot = root ? root : ".";
}

/* The case-insensitive directory scan, one component at a time.
 *
 * NOT SDL_GlobDirectory: that recurses. Pointed at the game's asset root it
 * returns 292,799 entries, and it would do that once per path component of
 * every texture load. SDL_EnumerateDirectory reads one level. */
typedef struct {
    const char *want;
    char        found[256];
    int         hit;
} FindCase;

static SDL_EnumerationResult SDLCALL find_case(void *userdata, const char *dir,
                                               const char *fname)
{
    FindCase *fc = (FindCase *)userdata;
    (void)dir;

    if (SDL_strcasecmp(fname, fc->want) == 0) {
        SDL_strlcpy(fc->found, fname, sizeof fc->found);
        fc->hit = 1;
        return SDL_ENUM_SUCCESS;   /* stop */
    }
    return SDL_ENUM_CONTINUE;
}

/* Resolve a game path - backslashes, and whatever case the call site felt like
 * - against the asset tree.
 *
 * This is not optional politeness. src/modeselectctor.cpp asks for
 * "System\PatchNote\..." and "system\modeselect\..." three lines apart, and
 * the prior RE records asset folders that differ only in case between songs
 * (EZ2REWRITE reverse-engineering/bga-engine.md). A Windows filesystem hid all
 * of it; ours does not.
 *
 * TODO: cache the per-directory listings. Every miss costs a readdir, and a
 * screen constructor loads dozens of textures (ModeSelectDirector's ctor
 * @0x44b8f0 alone does ~20 loadTexture and ~10 loadStr calls). */
int ezPathResolve(const char *gamePath, char *out, int outSize)
{
    char want[256];
    char cur[1024];
    const char *p = gamePath;
    size_t curlen;

    if (gamePath == 0 || out == 0 || outSize <= 0)
        return 0;

    SDL_strlcpy(cur, g_assetRoot, sizeof cur);
    curlen = SDL_strlen(cur);

    while (*p) {
        size_t n = 0;
        SDL_PathInfo info;

        while (*p == '/' || *p == '\\')
            p++;
        while (*p && *p != '/' && *p != '\\' && n + 1 < sizeof want)
            want[n++] = *p++;
        want[n] = 0;
        if (n == 0)
            break;

        if (curlen + 1 + n + 1 > sizeof cur)
            return 0;

        /* Fast path: the name is already spelled the way the disk has it. */
        cur[curlen] = '/';
        SDL_memcpy(cur + curlen + 1, want, n + 1);

        if (!SDL_GetPathInfo(cur, &info)) {
            FindCase fc;
            size_t en;

            fc.want = want;
            fc.hit = 0;
            fc.found[0] = 0;

            cur[curlen] = 0;                      /* back to the parent */
            SDL_EnumerateDirectory(cur, find_case, &fc);
            if (!fc.hit)
                return 0;

            en = SDL_strlen(fc.found);
            if (curlen + 1 + en + 1 > sizeof cur)
                return 0;
            cur[curlen] = '/';
            SDL_memcpy(cur + curlen + 1, fc.found, en + 1);
        }
        curlen = SDL_strlen(cur);
    }

    if ((int)curlen + 1 > outSize)
        return 0;
    SDL_memcpy(out, cur, curlen + 1);
    return 1;
}
