/* The editor's two seams in the platform: the event hook and the offscreen
 * canvas (EZ2EDIT-ROADMAP.md P1 and P2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * THE TARGET MUST BE THE GAME'S PICTURE. The editor shows its previews from
 * an offscreen canvas, so a target that drew even one pixel differently
 * from the window would make the editor lie about the game - the fault the
 * browser editor's JPEG path was built to avoid. This draws the same pass
 * (fills, a textured quad under two combiners and three blends, a clip, a
 * line, text, a bar whose edges sit on pixel centres) into the window and into a target of the same size, shoots
 * both through ezScreenShot, and wants them identical; then again at twice
 * the size, where the scissor and viewport scaling are what is tested. And
 * once more into the window after the target, which must equal the first
 * window shot: a pass that leaked its viewport or clip would show there.
 *
 * Headless: SDL_VIDEODRIVER=offscreen. A machine where no GL 3.3 context can
 * be made skips (77).
 */
#include "../platform/platform.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

static EzTexture *g_tex;

/* one pass of everything a clip or a screen draws with */
static void scene(void)
{
    static const float uv[4] = { 0, 0, 1, 1 };
    float xy[8] = { 300, 60, 560, 90, 540, 300, 320, 280 };  /* TL TR BR BL */

    ezFillRect(20, 20, 200, 100, 0xff3060a0);
    ezSetBlend(5, 6);                         /* SRCALPHA / INVSRCALPHA */
    ezSetCombiner(0);
    ezDrawTex(g_tex, 40, 140, 128, 128, 0xffffffff);
    ezSetBlend(5, 2);                         /* additive */
    ezDrawQuad(xy, uv, 0xc0ff8040);
    ezSetCombiner(4);
    ezSetBlend(2, 2);
    ezDrawTex(g_tex, 200, 200, 64, 256, 0x80ffffff);
    ezSetCombiner(0);
    ezSetBlend(5, 6);
    ezSetClipRect(100, 320, 300, 100);
    ezDrawRect(0, 0, 640, 480, 0x8000ff00);   /* only the clip shows */
    ezClearClip();
    ezDrawLine(10, 470, 630, 300, 0xffffffff, 0xffff0000);
    ezDrawText(420, 420, "EZ2 P2", 0xffffff00);
    /* EDGES ON PIXEL CENTRES: GL's tie rule picks the rows, and the window
     * and a plain framebuffer object break the tie opposite ways on Mesa -
     * bg/Complex/b3.str's 3-pixel bar (231.5 .. 234.5) landed a row apart
     * until the target learned to render the window's way round */
    {
        float bar[8] = { 440.5f, 231.5f, 470.5f, 231.5f, 470.5f, 234.5f, 440.5f, 234.5f };
        ezSetBlend(2, 1);                     /* ONE / ZERO */
        ezDrawQuad(bar, uv, 0xffffffff);
        ezSetBlend(5, 6);
    }
}

static SDL_Surface *shoot(const char *dir, const char *name)
{
    char path[1024];
    SDL_Surface *s, *c;

    snprintf(path, sizeof path, "%s/%s.bmp", dir, name);
    if (!ezScreenShot(path))
        return 0;
    s = SDL_LoadBMP(path);
    if (!s)
        return 0;
    c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(s);
    return c;
}

/* 1 when the two are the same size and every pixel matches */
static int same(SDL_Surface *a, SDL_Surface *b, const char *what)
{
    int y, diff = 0;

    if (!a || !b) {
        printf("      %s: a shot is missing\n", what);
        return 0;
    }
    if (a->w != b->w || a->h != b->h) {
        printf("      %s: %dx%d against %dx%d\n", what, a->w, a->h, b->w, b->h);
        return 0;
    }
    for (y = 0; y < a->h; y++) {
        const Uint32 *pa = (const Uint32 *)((const Uint8 *)a->pixels + (size_t)y * a->pitch);
        const Uint32 *pb = (const Uint32 *)((const Uint8 *)b->pixels + (size_t)y * b->pitch);
        int x;
        for (x = 0; x < a->w; x++)
            if (pa[x] != pb[x])
                diff++;
    }
    if (diff)
        printf("      %s: %d pixels differ\n", what, diff);
    return diff == 0;
}

/* a picture with some of everything: nonzero on every channel */
static void lit(SDL_Surface *s, const char *what)
{
    long sum = 0;
    int y;

    if (!s)
        return;
    for (y = 0; y < s->h; y += 7) {
        const Uint8 *p = (const Uint8 *)s->pixels + (size_t)y * s->pitch;
        int x;
        for (x = 0; x < s->w; x += 7)
            sum += p[x * 4] + p[x * 4 + 1] + p[x * 4 + 2];
    }
    check(sum > 0, what);
}

/* ---- P1 ----------------------------------------------------------------- */

static int g_seen, g_consume;

static int hook(const void *sdl_event, void *ctx)
{
    const SDL_Event *e = (const SDL_Event *)sdl_event;

    (void)ctx;
    if (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_QUIT)
        g_seen++;
    return g_consume;
}

static void push_escape(void)
{
    SDL_Event e;

    memset(&e, 0, sizeof e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.key = SDLK_ESCAPE;
    e.key.scancode = SDL_SCANCODE_ESCAPE;
    e.key.down = true;
    e.key.windowID = SDL_GetWindowID((SDL_Window *)ezPlatformWindow());
    SDL_PushEvent(&e);
}

static void test_hook(void)
{
    SDL_Event q;

    check(ezPlatformWindow() != 0 && ezPlatformGLContext() != 0,
          "the window and the context are handed out");

    ezPlatformSetEventHook(hook, 0);
    g_seen = 0; g_consume = 1;
    push_escape();
    check(ezPlatformPump() == 1 && g_seen == 1,
          "a consumed Escape reaches the hook and does not quit");

    g_seen = 0; g_consume = 0;
    ezPlatformSetQuitKeys(0, 0);
    push_escape();
    check(ezPlatformPump() == 1 && g_seen == 1,
          "with the quit keys off, an unconsumed Escape does not quit");
    check(!ezPlatformQuitRequested(), "nothing so far asked to quit");

    ezPlatformSetQuitKeys(1, 0);
    push_escape();
    check(ezPlatformPump() == 0, "Escape ends the screen it was pressed on");
    check(ezPlatformPump() == 1, "and that one only");

    /* the quit is never the hook's to swallow - and it is sticky, so last */
    g_seen = 0; g_consume = 1;
    memset(&q, 0, sizeof q);
    q.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&q);
    check(ezPlatformPump() == 0 && g_seen == 1,
          "the hook sees the quit and the pump still quits");
    check(ezPlatformPump() == 0, "and the next screen's pump does too");
    ezPlatformSetEventHook(0, 0);
    ezPlatformSetQuitKeys(1, 1);
}

/* ---- the grab (the way between screens, tools/ez2play/transition.c) ---- */

static void window_pass(void);

/* `got` (RGBA rows from ezCanvasTargetPixels) as the grab's own rows: that
 * reader turns a bottom-up target over, and a grab is always top-down */
static int grab_matches(const unsigned char *got, int gw, int gh, SDL_Surface *shot,
                        const char *what)
{
    int y, x, diff = 0;

    if (!got || !shot || gw != shot->w || gh != shot->h) {
        printf("      %s: %dx%d against %dx%d\n", what, gw, gh, shot ? shot->w : 0,
               shot ? shot->h : 0);
        return 0;
    }
    for (y = 0; y < gh; y++) {
        int row = ezCanvasTargetTopDown() ? y : gh - 1 - y;
        const unsigned char *g = got + (size_t)row * (size_t)gw * 4;
        const unsigned char *p = (const unsigned char *)shot->pixels + (size_t)y * shot->pitch;
        for (x = 0; x < gw; x++)
            if (g[x * 4] != p[x * 4] || g[x * 4 + 1] != p[x * 4 + 1] || g[x * 4 + 2] != p[x * 4 + 2])
                diff++;
    }
    if (diff)
        printf("      %s: %d pixels differ\n", what, diff);
    return diff == 0;
}

static void test_grab(const char *dir)
{
    EzCanvasTarget *g = ezCanvasTargetNew(), *t = ezCanvasTargetNew();
    SDL_Surface *shot;
    unsigned char *got;
    int gw = 0, gh = 0;

    /* the window: a red band along the top, a blue one along the bottom */
    window_pass();
    ezFillRect(0, 0, 640, 12, 0xffff0000);
    ezFillRect(0, 468, 640, 12, 0xff0000ff);
    check(ezCanvasGrab(g, &gw, &gh) && gw == 640 && gh == 480,
          "the grab copies the window's 640x480 so far");
    shot = shoot(dir, "grab_win");
    got = ezCanvasTargetPixels(g, &gw, &gh);
    check(grab_matches(got, gw, gh, shot, "window grab"),
          "the grab is the window's picture, its first row the top");
    free(got);
    SDL_DestroySurface(shot);
    /* drawing on after the grab draws on the window, as before it */
    ezFillRect(0, 200, 640, 20, 0xff00ff00);
    shot = shoot(dir, "grab_after");
    check(shot && ((const unsigned char *)shot->pixels + (size_t)210 * shot->pitch)[1] == 0xff,
          "the window still takes the draws after a grab");
    SDL_DestroySurface(shot);

    /* inside a target pass (the editor's live screen): the target's picture */
    check(ezCanvasTargetBegin(t, 640, 480), "a target opens for the grab");
    scene();
    ezFillRect(0, 0, 640, 12, 0xffff0000);
    check(ezCanvasGrab(g, &gw, &gh), "the grab copies an open target");
    check(!ezCanvasGrab(t, 0, 0), "a target never grabs into itself");
    shot = shoot(dir, "grab_tgt");
    ezCanvasTargetEnd();
    got = ezCanvasTargetPixels(g, &gw, &gh);
    check(grab_matches(got, gw, gh, shot, "target grab"),
          "the grab of a target is its picture, its first row the top");
    free(got);
    SDL_DestroySurface(shot);
    ezCanvasTargetFree(g);
    ezCanvasTargetFree(t);
}

/* ---- P2 ----------------------------------------------------------------- */

static void window_pass(void)
{
    ezSetOutputRect(0);
    ezFillRect(0, 0, 0, 0, 0xff000000);       /* black, as Begin clears */
    scene();
}

int main(void)
{
    char dir[1024];
    const char *tmp = getenv("TMPDIR");
    unsigned char px[16 * 16 * 4];
    EzCanvasTarget *t;
    SDL_Surface *win1, *tgt1, *win2, *win2x, *tgt2x;
    int i, w = 0, h = 0;

    if (!ezPlatformInit(640, 480, 0)) {
        printf("SKIP: no GL 3.3 context here\n");
        return 77;
    }
    snprintf(dir, sizeof dir, "%s/ez2_canvastarget_%d", tmp && tmp[0] ? tmp : "/tmp",
             (int)SDL_GetTicks());
    SDL_CreateDirectory(dir);

    for (i = 0; i < 16 * 16; i++) {           /* a gradient with varying alpha */
        px[i * 4 + 0] = (unsigned char)(i * 13);
        px[i * 4 + 1] = (unsigned char)((i % 16) * 16);
        px[i * 4 + 2] = (unsigned char)((i / 16) * 16);
        px[i * 4 + 3] = (unsigned char)(64 + (i % 3) * 64);
    }
    g_tex = ezTextureFromPixels(px, 16, 16);
    check(g_tex != 0, "the test texture uploads");

    /* the window first, 640x480 */
    window_pass();
    win1 = shoot(dir, "win1");
    lit(win1, "the window pass drew something");

    /* the same pass into a target of the window's size */
    t = ezCanvasTargetNew();
    check(ezCanvasTargetBegin(t, 640, 480), "a 640x480 target opens");
    check(!ezCanvasTargetBegin(t, 640, 480), "a second Begin inside a pass is refused");
    scene();
    tgt1 = shoot(dir, "tgt1");
    ezCanvasTargetEnd();
    check(ezCanvasTargetGL(t) != 0, "the target has a GL texture");
    printf("      this driver's targets render %s\n",
           ezCanvasTargetTopDown() ? "top-down (flipped)" : "bottom-up");
    check(same(win1, tgt1, "640 window vs target"),
          "the target at 640x480 is the window's picture, pixel for pixel");

    /* the window again: the pass must have put everything back */
    window_pass();
    win2 = shoot(dir, "win2");
    check(same(win1, win2, "window before vs after a target"),
          "a target pass leaks no viewport, clip or framebuffer");

    test_grab(dir);

    /* Twice the size: the scissor and the viewport scale with the target.
     * The reference is a window CREATED at 1280x960 - SDL's offscreen driver
     * reports a resized window's new size but keeps its GL surface at the
     * old one, so a resized window is not a reference (it came out clipped
     * to its first 640x480 the first time this ran). */
    ezCanvasTargetFree(t);
    ezTextureFree(g_tex);
    ezPlatformShutdown();
    if (!ezPlatformInit(1280, 960, 0)) {
        check(0, "the platform comes back at 1280x960");
        return 1;
    }
    g_tex = ezTextureFromPixels(px, 16, 16);
    t = ezCanvasTargetNew();
    SDL_GetWindowSizeInPixels((SDL_Window *)ezPlatformWindow(), &w, &h);
    if (w == 1280 && h == 960) {
        window_pass();
        win2x = shoot(dir, "win2x");
        check(ezCanvasTargetBegin(t, 1280, 960), "a 1280x960 target opens");
        scene();
        tgt2x = shoot(dir, "tgt2x");
        ezCanvasTargetEnd();
        check(same(win2x, tgt2x, "1280 window vs target"),
              "the target at 1280x960 is the window's picture, pixel for pixel");
        SDL_DestroySurface(win2x);
        SDL_DestroySurface(tgt2x);
    } else {
        printf("note: the window came up %dx%d, so the 2x comparison is skipped\n", w, h);
    }

    test_hook();

    ezCanvasTargetFree(t);
    ezTextureFree(g_tex);
    SDL_DestroySurface(win1);
    SDL_DestroySurface(tgt1);
    SDL_DestroySurface(win2);
    ezPlatformShutdown();
    {
        static const char *const shots[] = { "win1", "tgt1", "win2", "win2x", "tgt2x",
                                             "grab_win", "grab_after", "grab_tgt" };
        char path[1100];
        for (i = 0; i < 8; i++) {
            snprintf(path, sizeof path, "%s/%s.bmp", dir, shots[i]);
            SDL_RemovePath(path);
        }
        SDL_RemovePath(dir);
    }
    printf(failures ? "\nFAILED (%d)\n" : "\nPASSED\n", failures);
    return failures ? 1 : 0;
}
