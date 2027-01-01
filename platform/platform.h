#ifndef EZ2_PLATFORM_H
#define EZ2_PLATFORM_H

/* The porting seam.
 *
 * Everything the game needs from the machine, expressed without Win32, COM or
 * DirectX. One implementation exists, platform/gl/ (OpenGL 3.3 core on an
 * SDL3 window), with the machine-facing halves shared in platform/common/.
 * An SDL_Renderer backend proved the seam first and was retired on
 * 2026-09-06; a platform/win32/ reference (DDraw7 + DSound + DInput, what the
 * original does) was planned and never needed.
 *
 * The engine classes that sit on top of this are KGraphics, EzSubsystem and
 * Obj40C180's input half; see docs/PORTING.md section 3 for why those are the
 * right seams and nothing below them leaks into game code.
 *
 * ---------------------------------------------------------------------------
 * REVISION 2 - amended after reading the MATCHED KGraphics (include/ez2acapp.h,
 * src/kgraphics.cpp, src/kgraphics2.cpp) and the decoded draw primitives
 * (wip/drawrect.cpp, wip/kgraphics-colorfill.cpp).
 *
 * Revision 1 modelled KGraphics as a 2D sprite blitter. It is not. It is a
 * fixed-function MULTITEXTURE Direct3D7 device, and three things revision 1
 * could not express turned out to be load-bearing:
 *
 *   1. Two texture stages with independent UV sets. KGraphics::m408130
 *      @0x408130 is a table of sixteen combiner recipes; eleven of them
 *      program stage 1 with D3DTSS_TEXCOORDINDEX = 1 and ops like
 *      MODULATE2X, ADDSIGNED, BLENDTEXTUREALPHA and D3DTA_COMPLEMENT. A
 *      one-texture ezDrawQuad cannot express any of them.
 *   2. Two different fill primitives with different semantics. drawRect
 *      @0x40a4c0 is a 3D screen-space quad taking absolute EDGES; m40a6a0
 *      @0x40a6a0 is a DirectDraw COLORFILL blit straight to the back surface
 *      taking an integer origin and size. They are not interchangeable.
 *   3. A global vertical flip (@0xd36cb0) that both of them honour, and a
 *      present path that either flips the chain or STRETCHES the back buffer
 *      into a destination rectangle (KGraphics::m405d80 @0x405d80).
 *
 * Each declaration below now carries the address it is answerable to. Where a
 * call has no address it is marked NEW and says what it is for.
 * ---------------------------------------------------------------------------
 */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EzTexture EzTexture;
typedef struct EzSound   EzSound;

/* ---- lifecycle ---------------------------------------------------------- */
int  ezPlatformInit(int width, int height, int fullscreen);
/* `fullscreen` for a machine nobody has set up yet: a 4:3 or 5:4 screen is a
 * cabinet's and gets 2 (a mode of the window's size), any other is somebody's
 * PC and gets 1 (the desktop's own mode). ezFullscreenAuto says which, once
 * the platform is up. */
#define EZ_FULLSCREEN_AUTO 3
int  ezFullscreenAuto(void);
/* The swap interval: 1 waits for the screen's refresh (one whole frame per
 * refresh, no tearing - the cabinet's CRT wants exactly that), 0 does not.
 * ezVsyncActive says what is in force, which the frame pacer reads: under
 * vsync the swap paces the frame and the pacer's sleep must stand down, or
 * a sleep that ends just after a vblank costs the whole next refresh. */
void ezSetVsync(int on);
/* Hard GPU sync: a glFinish after each presented swap under the late
 * present (HardSync in settings.ini). On unless set off; EZ2_GL_HARD_SYNC=0|1
 * overrides either way. */
void ezSetHardSync(int on);
int  ezVsyncActive(void);
/* The display's refresh in Hz as the display mode reports it (SDL), 0 if
 * unknown. The frame pacer's fallback period on a driver whose swap does
 * not block on the refresh (platform/common/ezlate.c). */
double ezDisplayRefreshHz(void);
void ezPlatformShutdown(void);
/* Pump the OS event queue. Returns 0 when the app has been asked to quit -
 * this replaces KEngineApp::pumpMessages @0x4011a0, which KGraphics::m405e10
 * @0x405e10 calls once per frame immediately before BeginScene.
 * A close (the window's, or SIGTERM) is 0 from then on; ESC is 0 once, so it
 * leaves the screen it was pressed on. */
int  ezPlatformPump(void);
/* Sticky: 1 once any pump has seen the quit (window closed, ESC, SIGTERM).
 * A caller that re-enters a screen after it returned - ez2play --start -
 * asks this, since the pump that saw the quit has already consumed it. */
int  ezPlatformQuitRequested(void);
/* NEW - THE OPERATOR'S QUICK RESTART: both STARTs with FX1 and FX4, held three
 * seconds on any screen, put the cabinet back at its title. The original has
 * nothing like it. While it is enabled the pump watches for the four together
 * - the buttons themselves, whoever's credit it is - and then reads as a close
 * does, 0 every time, so whatever is running unwinds; the arcade loop takes
 * the request and goes round instead of ending. The four have to come up
 * before they count again.
 *
 * AND THE TEST MENU, for a cabinet whose TEST button is behind its door: the
 * STARTs with FX2 and FX3, held as long, unwind the same way, and the loop
 * opens the menu before the title. */
#define EZ_RESTART_HOLD_MS 3000
enum { EZ_RESTART_NONE = 0, EZ_RESTART_TITLE, EZ_RESTART_TESTMENU };
void ezPlatformRestartEnable(int on);
int  ezPlatformRestarting(void);    /* asked for and not taken yet */
int  ezPlatformRestartTake(void);   /* which of the two (EZ_RESTART_*), and clears it */
void ezPlatformInTestMenu(int on);  /* its four buttons do nothing in the menu itself */
/* NEW - the editor's view of the pump (EZ2EDIT-ROADMAP.md P1). The hook
 * sees EVERY event the pump takes, first, as a `const SDL_Event *`, and
 * returns 1 to consume it - the editor's UI wanted that key or click - or
 * 0 to let the pump handle it as it always has. The quit and the window's
 * own events are never consumed: the hook sees them and the pump still
 * acts on them. Unset (the default, and always in ez2play) nothing changes. */
typedef int (*EzEventHook)(const void *sdl_event, void *ctx);
void ezPlatformSetEventHook(EzEventHook fn, void *ctx);
/* NEW. Whether Escape quits and F12 toggles the inspector - both 1 by
 * default. An editor turns both off: its Escape closes a popup. */
void ezPlatformSetQuitKeys(int escape_quits, int f12_inspects);
/* NEW. The SDL_Window and SDL_GLContext ezPlatformInit made, for an
 * editor's UI to draw into the same window and context; 0 before init. */
void *ezPlatformWindow(void);
void *ezPlatformGLContext(void);
/* NEW. For a renderer that draws on the port's GL context (scene/ez2embed.h):
 * the context's entry points by name (SDL_GL_GetProcAddress), and after
 * that renderer has run, every piece of GL state the port's drawing relies
 * on put back - framebuffer (the open canvas target's or the window's),
 * viewport, program, blend, clip, VAO, texture stages and samplers, pixel
 * store, and the capabilities a 3D renderer turns on (depth, cull, sRGB
 * writes...). The context must be current. */
void *ezPlatformGLGetProc(const char *name);
void  ezPlatformGLStateReset(void);

/* NEW. How long the GPU spent on the GL work issued between Begin and End,
 * without ever waiting for it: a few queries are kept in flight and
 * ezGpuTimerMs gives the newest one that has finished (-1 before any). A
 * Begin while every query is still in flight measures nothing that frame.
 * One timer open at a time (GL cannot nest them). */
typedef struct EzGpuTimer EzGpuTimer;
EzGpuTimer *ezGpuTimerNew(void);
void        ezGpuTimerFree(EzGpuTimer *t);
void        ezGpuTimerBegin(EzGpuTimer *t);
void        ezGpuTimerEnd(EzGpuTimer *t);
double      ezGpuTimerMs(EzGpuTimer *t);
/* THE DRAW LIST, for the theme editor's hit boxes (ez2play --shot-draws):
 * while enabled, every textured quad of the pass in progress is kept with
 * its texture's game path, the clip that drew it (ezDrawListTag, set by the
 * clip player around a clip's draw; 0 or "" for none) and its four corners
 * in canvas pixels. Write writes the pass as JSON lines
 * {"tex","clip","xy":[8]} - call it after the pass, before the next begins. */
void ezDrawListEnable(int on);
void ezDrawListTag(const char *game_path);
int  ezDrawListWrite(const char *path);
/* NEW - the same pass in memory, for the editor (EZ2EDIT-ROADMAP.md P6):
 * the count of textured quads kept, and `*out` pointed at them - valid
 * until the next draw, clear or frame. `xy` is the four corners in canvas
 * pixels as the draw was given them, whatever the output (a window, or an
 * offscreen target either way round). Clear starts a new pass without
 * ezBeginFrame, so an editor drawing several targets in one frame can read
 * each one's boxes on its own. */
typedef struct EzDrawNote {
    char  tex[160];     /* the texture's game path */
    char  clip[160];    /* the clip that drew it (ezDrawListTag), or "" */
    float xy[8];
} EzDrawNote;
int  ezDrawListGet(const EzDrawNote **out);
void ezDrawListClear(void);

/* ---- time --------------------------------------------------------------- */
/* Milliseconds since start. Replaces timeGetTime, which the original calls
 * both through the IAT and through a 5-byte thunk (see CLAUDE.md). */
unsigned int ezTimeMs(void);
double       ezTimeMsF(void);     /* the same, with the fraction */
void         ezSleepMs(unsigned int ms);
/* To the fraction of a millisecond: sleeps, then spins the last of it. */
void         ezSleepPreciseMs(double ms);
/* EZ2_TRACE_FRAMES: the time a shown frame was drawn for (the play screen's
 * song clock), so the trace says how evenly the picture moved; negative
 * forgets the last one (a new song). */
void         ezTraceClock(double ms);

/* THE HISTORIES the test menu's benchmark tools read (BENCHMARK-ROADMAP.md
 * P1, P2), kept always: the last EZ_FRAME_HISTORY PRESENTS - per present the
 * interval since the previous one's return, the swap's own time and the work
 * before it, in ms - and the last steps of ezTraceClock's clock. Each copies
 * the newest `max` (or fewer) into the arrays, OLDEST FIRST, and returns how
 * many; a null array is skipped. ez2/framestats.h summarises them. The reset
 * starts a fresh window (a tool that toggled vsync). Game thread only. */
#define EZ_FRAME_HISTORY 1024
/* THE MACHINE, for the benchmark page's SYSTEM INFO: the OS, the CPU's
 * logical cores, RAM, the GL driver's own strings, the display the window is
 * on and its mode as reported, the window's size in pixels and how it is
 * fullscreen (0 a window, 1 desktop fullscreen, 2 a display mode of its own).
 * Fields it cannot learn are empty or 0. */
typedef struct EzSystemInfo {
    char   os[48];
    int    cpu_cores, ram_mb;
    char   gpu_vendor[96], gpu_renderer[128], gl_version[96];
    char   display[96];
    int    mode_w, mode_h;
    double mode_hz;
    int    window_w, window_h, fullscreen;
} EzSystemInfo;
void         ezSystemInfo(EzSystemInfo *out);

int          ezFrameHistory(double *interval_ms, double *swap_ms,
                            double *work_ms, int max);
int          ezClockHistory(double *step_ms, int max);
void         ezFrameHistoryReset(void);
/* How many presents have been added since the start (or the reset): a tool
 * that records longer than the history holds reads the new ones since its
 * last look - min(seq - last, EZ_FRAME_HISTORY) of them. */
unsigned long long ezFrameHistorySeq(void);
/* The same for the clock's steps: it moves only while a song feeds it. */
unsigned long long ezClockHistorySeq(void);

/* THE PERFORMANCE OVERLAY (platform/common/ezperf.c): 0 off, 1 the frame
 * rate, 2 everything - drawn by ezEndFrame on every screen. The caller
 * keeps it off in faithful mode; the oracle's recordings never carry it. */
void         ezPerfOverlay(int level);
void         ezPerfDraw(void);
/* Drawn last on every frame, over the screen and under the figures above. */
void         ezOverlayHook(void (*draw)(void));
/* The stand-in for a card on the reader (ez2play --fake-card): once armed, F9
 * is a tap; ezCardKeyTake is 1 once for each. */
void         ezCardKeyArm(int on);
int          ezCardKeyTake(void);

/* ---- frame ---------------------------------------------------------------
 * The original has FOUR distinct steps, not three, and they are split across
 * two functions each of which the game calls separately:
 *
 *   KGraphics::beginFrame  @0x40a770  frame counter / FPS only, no device call
 *   KGraphics::m405e10     @0x405e10  pumpMessages() then device->BeginScene()
 *   KGraphics::endFrame    @0x405e30  device->EndScene() then tail-jumps ...
 *   KGraphics::m405d80     @0x405d80  ... the present
 */
void ezBeginFrame(void);   /* 0x405e10 - begin the scene */
void ezEndFrame(void);     /* 0x405e30 - end the scene */
void ezPresent(void);      /* 0x405d80 - put it on screen */
/* NEW. Under vsync, let ezPresent SKIP a swap that would block for longer
 * than a few milliseconds, so the caller's loop keeps pumping input and
 * sounding keys until just before the refresh (platform/common/ezlate.h).
 * Only a loop that redraws every pass and needs no particular frame shown
 * may turn this on - the play loop does; the paced menus must not. */
void ezSetLatePresent(int on);
/* Under the late present: how far ahead, in ms, the frame drawn NOW will be
 * shown - the time to the predicted refresh, less a fixed trim (the margin).
 * Drawing the field at now + this steps it one refresh per frame, whatever
 * the wake-up jitter. A frame begun late gets a negative one. 0 when not
 * gating. */
double ezPresentEtaMs(void);
/* The screen in force, for the song's line in the log: how the window is
 * shown, the refresh reported and measured, and how many swaps waited. */
void   ezPresentNote(char *buf, int cap);
/* The play loop's question at the top of a pass, under the late present
 * (common/ezlate.h): 1 = draw this pass, the next ezPresent shows it; 0 =
 * no frame this pass. 1 whenever nothing gates. */
int    ezPresentDue(void);

/* NEW. m405d80 presents one of two ways: Flip() the surface chain, or Blt()
 * the back buffer into KGraphics::m_destRect (+0x18). The rectangle is the
 * scaling seam - it is how a 640x480 back buffer reaches a display that is
 * not 640x480 - so the portable layer needs it explicitly rather than
 * inheriting whatever the window happens to be.
 *
 * Pass 0 to letterbox the logical size into the window (the sane default). */
void ezSetOutputRect(const int *leftTopRightBottom);

/* NEW - an OFFSCREEN CANVAS (EZ2EDIT-ROADMAP.md P2). Between Begin and End
 * every draw lands in a texture of w x h pixels instead of the window: the
 * whole canvas mapped onto the whole target (no letterbox - the caller
 * picks the aspect), under the same transform, anchors, combiners, blends
 * and clip as the window, so the picture is the game's. Begin clears to
 * black and clears the clip; End restores the window's output rect, clip
 * and framebuffer, and makes the target opaque (the swap chain ignores
 * framebuffer alpha, so the window shows the same pixels opaque - a UI
 * that blends the texture must not see the draws' leftover alpha).
 * ezScreenShot and ezFrameLuma inside a pass read the target. Passes do
 * not nest; Begin while one is open returns 0. The texture is kept while
 * the size stays, so a preview redrawn every frame allocates nothing.
 * ezCanvasTargetGL is its GL texture name (an ImGui image), 0 before the
 * first Begin. */
typedef struct EzCanvasTarget EzCanvasTarget;
EzCanvasTarget *ezCanvasTargetNew(void);
void            ezCanvasTargetFree(EzCanvasTarget *t);
int             ezCanvasTargetBegin(EzCanvasTarget *t, int w, int h);
void            ezCanvasTargetEnd(void);
unsigned int    ezCanvasTargetGL(const EzCanvasTarget *t);
/* 1 when a target's first texture row is the canvas's TOP (an ImGui image
 * shows it with uv (0,0)-(1,1)), 0 when it is GL's usual bottom-up (uv
 * (0,1)-(1,0)). A target renders whichever way round makes its pixels the
 * window's - drivers differ on which that is, so ezPlatformInit measures
 * it once. ezScreenShot inside a pass gives a top-down picture either way. */
int             ezCanvasTargetTopDown(void);
/* NEW. How the target's texture is SHOWN when scaled (it is drawn exactly
 * either way): 0 nearest (the default - the pixels as they are), 1 linear.
 * Kept across Begin/End and resizes. */
void            ezCanvasTargetFilter(EzCanvasTarget *t, int linear);
/* NEW (7b). What a target holds, read back outside a pass: top-down RGBA,
 * *w by *h, free() it; 0 before its first pass. */
unsigned char  *ezCanvasTargetPixels(const EzCanvasTarget *t, int *w, int *h);
/* NEW (the way between screens). What the pass in progress shows so far -
 * the window's output rect, or the open target - copied on the GPU into
 * `t`'s texture at the output's size, its FIRST ROW THE CANVAS'S TOP
 * whichever way the source runs (a scene's picture slot reads it so), and
 * its size in *w, *h. Not
 * a pass: nothing changes for the draws that follow. 0 when it cannot
 * (no context, `t` is the open target). */
int             ezCanvasGrab(EzCanvasTarget *t, int *w, int *h);

/* ---- the canvas, and anchors --------------------------------------------
 * NEW, and the port's answer to the `Wide` key the original never used. See
 * ../WIDESCREEN.md.
 *
 * DESIGN SPACE IS 640x480 AND STAYS THAT WAY. Every coordinate the game
 * computes - the .pvi's, the .gds's, the .str's, the judge line, the catch
 * paddle's pitch - is in it, and nothing here is allowed to change that.
 *
 * The CANVAS is only how wide the presented frame is: 640x480, or 854x480 for
 * 16:9. The difference, `gutter = canvas_w - 640`, is handed out by the
 * ANCHOR in force when a draw happens - a scope, not a per-call argument, so
 * no caller's coordinates need editing:
 *
 *   LEFT    x' = x                a panel that hugs the left edge
 *   CENTER  x' = x + gutter/2     the default - design space, centred
 *   RIGHT   x' = x + gutter       a panel that hugs the right edge
 *   CANVAS  x' = x, and a zero width/height in ezFillRect means the CANVAS
 *   COVER   scaled about the centre until it fills the canvas (the background)
 *
 * At canvas 640x480 the gutter is zero and every preset is the identity, so
 * the 4:3 output is this path with a zero in it rather than a second path. */
enum {
    EZ_ANCHOR_LEFT = 0,
    EZ_ANCHOR_CENTER,
    EZ_ANCHOR_RIGHT,
    EZ_ANCHOR_CANVAS,
    EZ_ANCHOR_COVER
};

void ezSetCanvas(int w, int h);            /* default 640x480 */
/* Ask the window to become this size. The canvas is what the frame is drawn
 * in; this is how big it is shown. Separate calls because they are separate
 * decisions - a 640x480 canvas in a 1440x1080 window is the original's own
 * `Wide = 2`. A no-op in fullscreen and where the platform has no window. */
void ezSetWindowSize(int w, int h);
/* Whole display, or a window. Separate from ezPlatformInit's flag so the
 * setting can be changed without restarting - the canvas and the letterbox
 * do not care which one they are being shown in. */
void ezSetFullscreen(int on);
void ezGetCanvas(int *w, int *h);
/* How many pixels tall the canvas is shown - what a movie need not exceed. */
int  ezOutputHeight(void);
void ezPushAnchor(int anchor);             /* nests up to 8 deep */
/* A group of draws at a size and a place of its own: canvas x' = x*scale + dx,
 * y' = y*scale + dy. For a screen that lays its parts out again on a wide
 * canvas. Popped with ezPopAnchor, and in the same eight. */
void ezPushPlace(float scale, float dx, float dy);
/* What is current, moved down by `dy` of its own pixels (up where the vertical
 * axis is mirrored). Popped with ezPopAnchor. */
void ezPushShiftY(float dy);
/* What is drawn between the two, seen through: `back` (0..1) of what was there
 * before shows again over it, whatever blends the draws used. End only after a
 * Begin that gave 1; the pairs do not nest. */
int  ezSeeThroughBegin(void);
void ezSeeThroughEnd(float back);
void ezPopAnchor(void);
/* The bottom of the stack - what an unpushed draw gets. EZ_ANCHOR_CENTER
 * unless a screen says otherwise, which is what keeps untouched code
 * pillarboxed rather than mislaid. */
void ezSetBaseAnchor(int anchor);

/* A scissor in CANVAS coordinates - draws outside it do not land. It exists
 * for one job and says so: painting a scaled copy of the background into the
 * 16:9 gutters WITHOUT it showing through the middle. A background is not
 * opaque - the .str layers are alpha and additive - so a full-canvas backdrop
 * with the native picture over it ghosts, which is what the first attempt
 * did. Clip the backdrop to the gutters and the double image is gone.
 * ezClearClip() restores drawing to the whole canvas. */
void ezSetClipRect(int x, int y, int w, int h);
void ezClearClip(void);

/* NEW, but it is the original's: a global at 0xd36cb0 mirrors the vertical
 * axis, honoured by BOTH drawRect @0x40a4c0 (about y = 479, the last scanline)
 * and m40a6a0 @0x40a6a0 (about y = 480). The two differ by one line; that is
 * the original's inconsistency, not a transcription error, and it is preserved
 * on purpose - see the implementation. */
void ezSetFlipY(int on);

/* ---- textures ------------------------------------------------------------
 * NOTE ON OWNERSHIP: texture *caching* is not a platform concern. The engine
 * keeps its own registry - KGraphics::loadTexture @0x408d00 (wip/loadtexture.cpp)
 * looks a name up in the KProfile at +0x11c and only loads on a miss, tracking
 * a byte total and a count at +0x120/+0x124. The platform layer just loads and
 * frees; do not add a cache here or there will be two. */
EzTexture *ezTextureLoad(const char *path);
/* THE PREFETCH: textures read, decoded and - the native text plates - rendered
 * on a thread of their own, so that ezTextureLoad has only the upload left. It
 * is no cache of textures (the note above): pixels wait here for the screen
 * that asked, within EZ_PREFETCH_BYTES.
 *
 * ezTexturePrefetchOn starts the thread or stops it; off, the rest does
 * nothing. ezTexturePrefetch replaces the list of what is wanted, first
 * wanted first, by the names ezTextureLoad will be given; what is ready and no
 * longer named stays while there is room. (0, 0) lets the thread idle.
 * ezTexturePrefetchKeep names what is to stay from then on, whatever the lists
 * ask: made after them, from the next ezTexturePrefetch on, outside their limit
 * and within EZ_PREFETCH_KEEP_BYTES; what a change of language, theme or window
 * size threw away is made again with the list after it.
 * ezTextureReady: 1 = ready (or known to be missing), 0 = coming, -1 = nobody
 * is preparing it, load it yourself. ezTextureLoad never waits for it. */
#define EZ_PREFETCH_BYTES (96u << 20)
#define EZ_PREFETCH_KEEP_BYTES (256u << 20)
void       ezTexturePrefetchOn(int on);
void       ezTexturePrefetch(const char *const *paths, int n);
void       ezTexturePrefetchKeep(const char *const *paths, int n);
int        ezTextureReady(const char *path);
void       ezTextureFree(EzTexture *t);
void       ezTextureSize(EzTexture *t, int *w, int *h);

/* NEW. KGraphics::loadTXG @0x408f70 (wip/loadtxg.cpp) reads an atlas: ONE
 * image plus a list of named sub-rectangles, each registered as its own
 * KTextureNode sharing the atlas surface. A sub-texture must therefore be a
 * first-class handle that does not own its pixels. */
EzTexture *ezTextureSub(EzTexture *atlas, int x, int y, int w, int h);

/* A texture from pixels the application already has, and a way to replace them
 * every frame. This is what a video layer needs: a `.spv` decodes to RGBA8 on
 * the CPU (see media/video.h) and nothing on disk corresponds to it.
 *
 * `rgba` is width*height*4 bytes, top-down. ezTextureUpdate replaces the whole
 * image and is the per-frame call, so it must not reallocate. */
EzTexture *ezTextureFromPixels(const void *rgba, int w, int h);
/* A standing offset a theme gives this texture's every draw (the draw helpers
 * in tools/ez2play/core.c add it): a role's position for a screen that
 * stays in C (ez2/screenspec.h). 0,0 until set; dies with the texture. */
void       ezTextureSetOffset(EzTexture *t, float x, float y);
/* A theme's widescreen anchor for the texture (decision 9): EZ_ANCHOR_* + 1,
 * 0 for the anchor the drawing screen pushed. Every textured draw of the
 * handle is made under it. */
void       ezTextureSetAnchor(EzTexture *t, int anchor_plus_one);
/* Re-read the texture under the SAME handle from another game path - a
 * manifest re-pointed a role while the screen was up (tools/ez2play/
 * screens.c). The offset stays; 1 on success, the old contents on failure. */
int        ezTextureReloadFrom(EzTexture *t, const char *name);
void       ezTextureOffset(const EzTexture *t, float *x, float *y);
/* THE UV RECT A HANDLE ACTUALLY COVERS, in 0..1 of the texture that was
 * uploaded. For a whole texture that is (0,0,1,1); for an ezTextureSub handle
 * it is the sub-rectangle's place in the PARENT atlas - the handle shares the
 * parent's GL object and carries no pixels of its own, so a caller that wants
 * to name the region itself (ezDrawQuad does, where ezDrawTex does not) has to
 * ask for it. Passing (0,0,1,1) for a sub-texture draws the WHOLE ATLAS in the
 * sprite's rectangle. */
void       ezTextureUV(const EzTexture *t, float *u0, float *v0,
                       float *u1, float *v1);
const char *ezTextureName(const EzTexture *t);   /* the game path it was loaded as */
/* NEW - the GL texture name, for an editor's thumbnail (an atlas piece
 * gives its sheet's; ezTextureUV says which part). 0 for none. */
unsigned int ezTextureGL(const EzTexture *t);
/* NEW - the pixels a texture holds as the port uploaded them (colour key
 * punched, an HD pack's resolution, native text rendered): top-down RGBA8,
 * *w x *h, malloc'd by the call; an atlas piece gives just the piece. 0 on
 * failure. The skin importer's (SKIN-EDITOR-ROADMAP.md C): a skin carries
 * exactly the art the port would draw. */
unsigned char *ezTexturePixels(const EzTexture *t, int *w, int *h);
/* NEW - a native-text plate's pixels (ez2/textspec.h) with REAL alpha, at
 * the size ezTexturePixels gives: the halo and the letters' edges fade out
 * instead of into the black the game's keyed plates carry. For a scene,
 * which draws the plate over its own art. 0 when `t` is not a native-text
 * plate (a plate over its base art is not one) - ezTexturePixels then. */
unsigned char *ezTextureTextPixels(const EzTexture *t, int *w, int *h);
/* NEW - the size of the GL texture ezTextureGL names, in pixels (an HD
 * pack's is more than the logical ezTextureSize; an atlas piece gives its
 * sheet's). */
void ezTextureGLSize(const EzTexture *t, int *w, int *h);
void       ezTextureUpdate(EzTexture *t, const void *rgba);

/* ---- drawing -------------------------------------------------------------
 * Colours are D3D-style 0xAARRGGBB throughout (setFade @0x40b080 builds
 * `level << 24`, so alpha really is the top byte).
 */

/* Bind one of the four texture stages; null clears it.
 * KGraphics::m4080c0 @0x4080c0 - MATCHED, src/kgraphics2.cpp. It skips a
 * redundant bind, so the platform layer need not. Only stages 0..3 exist
 * (m408c80 @0x408c80 unbinds exactly four). */
void ezBindTexture(int stage, EzTexture *t);

/* Select one of sixteen fixed-function combiner recipes.
 * KGraphics::m408130 @0x408130 - MATCHED, src/kgraphics2.cpp, 190
 * SetTextureStageState calls. Modes 0..4 are single-stage; 5..15 use two
 * stages and the second UV set. THIS IS THE HARD PART OF THE PORT: see
 * docs/PORTING.md section 7. */
void ezSetCombiner(int mode);

/* The framebuffer blend, as a D3DBLEND source/destination pair.
 * KGraphics::setBlend @0x40a490 - MATCHED. D3DBLEND_ZERO = 1 ... = 11. */
void ezSetBlend(int srcFactor, int dstFactor);
/* The pair in force - for a draw that must put it back (an overlay). */
void ezGetBlend(int *srcFactor, int *dstFactor);

/* An untextured screen-space quad given ABSOLUTE EDGES, not an origin and a
 * size. KGraphics::drawRect @0x40a4c0 - fully decoded in wip/drawrect.cpp,
 * which pins the vertex format: D3DPT_TRIANGLESTRIP of 4 vertices, FVF
 * 0x1c4 = XYZRHW|DIFFUSE|SPECULAR|TEX1, stride 0x20. XYZRHW means these are
 * PRE-TRANSFORMED - the 2D path ignores the camera entirely.
 *
 * Every coordinate is written one pixel low (`- 1.0f`). That is a real half-
 * pixel-style offset in the original's output, not an artefact; keep it. */
void ezDrawRect(float left, float top, float right, float bottom,
                unsigned int argb);

/* The same rectangle with a VERTICAL colour ramp - `top_argb` along the top
 * edge, `bottom_argb` along the bottom, interpolated between. What the
 * skin's lane fills are (a .pvi track's BkColor1 over BkColor2 - the
 * original gives its lane quad two vertex colours). A backend without
 * per-vertex colour draws it in bands. */
void ezDrawRectV(float left, float top, float right, float bottom,
                 unsigned int top_argb, unsigned int bottom_argb);

/* A textured screen-space quad at an origin with a size.
 * KGraphics::drawTex @0x403f80 (STUB). A zero width or height means the
 * texture's own size - EZ2AC::v2's three calls @0x415cb0 pass (0,0,0,0,-1)
 * and (-2,-2,0,0,-1), which only makes sense that way. */
void ezDrawTex(EzTexture *t, float x, float y, float w, float h,
               unsigned int argb);

/* A textured quad given its FOUR CORNERS, and a UV rect given as an offset and
 * a SIZE.
 *
 * This exists because that is the shape `.str` layer animation keyframes are
 * in (`ez2/str.h`): each carries `quad[8]` - all four x, then all four y - a
 * rotation, and a `[u, v, w, h]` rect. An axis-aligned blit cannot express a
 * rotated layer, and rotation is not decoration in this format; it is how
 * whole clips move.
 *
 * `xy8` is x0,y0, x1,y1, x2,y2, x3,y3 going ROUND the quad - top-left,
 * top-right, bottom-right, bottom-left. A loop, not a triangle strip, because
 * that is the order `.str` stores its corners in and there is no reason to
 * make every caller shuffle them.
 * `uv4` is u, v, width, height in 0..1. */
void ezDrawQuad(const float *xy8, const float *uv4, unsigned int argb);

/* The same quad with a colour PER CORNER (TL, TR, BR, BL, the xy8 order).
 * The song select's name rail is drawn this way in the original: the left
 * corners white and the right ones the row's band, a gradient across the
 * plate (m438d30 @0x438d30 via drawOne; measured, tools/oracle 2026-09-08). */
void ezDrawQuadColors(const float *xy8, const float *uv4,
                      const unsigned int *argb4);

/* A one-pixel LINE, untextured, `c0` at its first end and `c1` at its
 * second - KGraphics::m40ac80 @0x40ac80's width-1.0 path, a two-vertex
 * D3DPT_LINELIST. The play field's note beams are these: Panel::m427bd0
 * @0x427bd0 draws a rectangle's two vertical edges with it, and the tap and
 * hold drawers run one such rectangle above and below every note. The
 * same one-pixel-low bias as the quads; the caller passes the source's
 * coordinates. */
void ezDrawLine(float x0, float y0, float x1, float y1,
                unsigned int c0, unsigned int c1);

/* A solid fill straight into the back buffer, bypassing the 3D pipeline.
 * KGraphics::m40a6a0 @0x40a6a0 - decoded in wip/kgraphics-colorfill.cpp: a
 * DDBLT_COLORFILL Blt on the surface at +0x38. INTEGER coordinates, and a
 * zero width or height means the whole screen (KGraphics::m_width/m_height).
 * This is the operator test pages' caption bar. */
void ezFillRect(int x, int y, int w, int h, unsigned int argb);

/* Debug and operator-menu text. `drawTextf(KGraphics*, x, y, fmt, ...)` is a
 * free function in the original (STUB, src/stubs.cpp:942) used by every test
 * page - src/testinput.cpp, src/systemmenu.cpp. The strings are CP949 Korean
 * as well as ASCII, so the portable layer owes it a real font, not a bitmap
 * strip. Formatting stays engine-side; the platform draws a finished string. */
void ezDrawText(int x, int y, const char *utf8, unsigned int argb);
/* THE SAME TEXT AS ONE TEXTURE: the string drawn once, white on clear at the
 * current text scale, for a caller that shows the same words many frames
 * running and draws them with ezDrawTex - one quad, tinted by its colour,
 * under an alpha blend. ezDrawText is a quad PER LIT PIXEL (a line of text is
 * a couple of thousand), which a page redrawn every frame cannot afford on the
 * cabinet (BENCHMARK-ROADMAP.md: the pacing tool measured its own text). Size
 * in `w`/`h`; free it with ezTextureFree. Null for an empty string. */
EzTexture *ezTextTexture(const char *utf8, int *w, int *h);

/* ---- a real font, supplied by the application ---------------------------
 *
 * The backend's own font is a 3x5 HUD fallback: digits, upper case, a few
 * symbols. The game's real font is two files of game DATA, and reading game
 * data is not the platform's job - so the seam takes a decoder instead of a
 * path, and `ez2/font.c` supplies one.
 *
 * `bits` is `h` rows of `stride` bytes, and the column order is LSB FIRST
 * (bit 0 is leftmost), which is what the original's mask table says. A null
 * `bits` is a glyph with no picture that still moves the pen. */
typedef struct EzTextGlyph {
    const unsigned char *bits;
    int stride, w, h, advance;
} EzTextGlyph;

/* Decode the next character at `*s`, advance `*s`, fill `g`. Return 0 at the
 * terminator. */
typedef int (*EzTextDecode)(void *ctx, const char **s, EzTextGlyph *g);

/* Install it, or pass a null `fn` to go back to the built-in 3x5. The scale
 * from ezSetTextScale still multiplies, so an application wanting the game
 * font at its native 16px asks for scale 1. */
void ezSetTextFont(EzTextDecode fn, void *ctx);
/* The integer scale ezDrawText multiplies every glyph by; 1 is the font's own size. */
void ezSetTextScale(int scale);
int  ezGetTextScale(void);

/* Save the back buffer. KGraphics::screenShot @0x40a7b0 - MATCHED. The
 * original writes a 24-bit BMP to ScreenShot\shot%04d.bmp via GetDC/BitBlt,
 * which is pure Win32; the port owes only the pixels. */
int ezScreenShot(const char *path);
/* NEW (EZ2EDIT-ROADMAP.md 7b). EMBEDDED: a host that already owns the
 * window and the GL context (the editor) runs a whole game session inside
 * its own frame - ez2play_main on a fiber. While a target is set:
 * ezPlatformInit / ezPlatformShutdown / ezSetVsync do nothing (the host's);
 * ezBeginFrame begins `target` at the canvas size instead of pumping and
 * clearing the window (the inspector's watcher and the draw list still run
 * - a manifest edit re-lays the screen, and the host reads where things
 * were drawn); ezEndFrame ends it; ezPresent calls `yield` - the host's
 * switch back to its own frame loop - instead of swapping. The session
 * sees no events: ezPlatformPump returns "running" and
 * ezPlatformQuitRequested says what ezPlatformEmbedQuit set, which is how
 * the host stops it (the screens leave as if the window had closed).
 * NULL restores the window. */
typedef void (*EzEmbedYield)(void *ctx);
void ezPlatformEmbed(EzCanvasTarget *target, EzEmbedYield yield, void *ctx);
int  ezPlatformEmbedded(void);
void ezPlatformEmbedQuit(int on);

/* NEW. The same pixels in memory: top-down RGBA, opaque, *w by *h - the
 * window's output rect, or inside a canvas-target pass the target (the
 * editor's thumbnails, EZ2EDIT-ROADMAP.md step 5). free() it; 0 on failure. */
unsigned char *ezScreenPixels(int *w, int *h);

/* THE SCREEN ORACLE (common/ezoracle.h): a screen names itself here as it
 * is entered - the port's names, title mode select play result ranking ...
 * - and the recorder keys its frames by it while a script keys its input.
 * A no-op unless EZ2_ORACLE_OUT is set. */
void ezOracleScreen(const char *name);
/* The recording's screen mark WITHOUT starting the script's clock for it -
 * see the note in platform/common/ezoracle.c. Only the chart needs this. */
void ezOracleMark(const char *name);
/* And the other half - the script's clock without a second S line. */
void ezOracleScriptScreen(const char *name);

/* Mean luminance of the frame just drawn, 0..255, or -1 where the backend
 * cannot read the framebuffer back. Call it where ezScreenShot is called -
 * after ezEndFrame, before ezPresent.
 *
 * THIS EXISTS FOR TESTS. A screen that should be animating and is not, and a
 * screen whose art is being keyed away, are both invisible to every assertion
 * the suite can otherwise make: the binary exits 0, the clips report their
 * textures loaded, and the frame is wrong. Three such defects shipped in the
 * attract screen and all three were found by looking at pixels. This is the
 * cheapest way to let a test look. */
int ezFrameLuma(void);

/* ---- 3D ------------------------------------------------------------------
 * The 2D path is pre-transformed, but the engine does set up a real camera:
 * ModeSelectDirector's constructor @0x44b8f0 calls both of these, and its
 * destructor restores 1.0f / 10000.0f / PI/4 (src/modeselectctor.cpp:222).
 * The 3D content is the background meshes - createFlag @0x406620 builds a
 * waving-banner vertex buffer, freeBuffers @0x409420 releases the three
 * buffers a mesh owns. */
void ezSetCamera(const float *eye3, const float *at3, const float *up3);
void ezSetProjection(float nearZ, float farZ, float fovRadians);

/* ---- audio -------------------------------------------------------------- */
EzSound *ezSoundLoad(const char *path);
/* ezSoundLoad IN TWO HALVES, for a sound too long to read between two frames:
 * ezSoundRead is the file and its parse, on any thread (`stop`, may be 0, is
 * asked as it goes and ends it: 0 then), ezSoundFromData the rest, on the main
 * one. It takes `d` whatever comes of it; 0 for a `d` of 0. */
typedef struct EzSoundData EzSoundData;
EzSoundData *ezSoundRead(const char *path, int (*stop)(void *), void *arg);
EzSound *ezSoundFromData(EzSoundData *d);
/* The first half without a file: 16-bit stereo at the mixer's 44.1 kHz, copied. */
EzSoundData *ezSoundFromPcm(const short *lr, unsigned frames);
/* Nor this one: `n` bytes of a sound file, malloc'd and taken whatever comes of
 * it. `name` is for a message. Any thread. */
EzSoundData *ezSoundFromImage(unsigned char *bytes, size_t n, const char *name);
void     ezSoundDataFree(EzSoundData *d);
void     ezSoundFree(EzSound *s);
void     ezSoundPlay(EzSound *s, int loop);
/* Re-read the sound under the SAME handle from another game path - a
 * manifest re-pointed its role while the screen was up (tools/ez2play/
 * screens.c). 1 on success, the old data on failure. */
int      ezSoundReloadFrom(EzSound *s, const char *path);
void     ezSoundStop(EzSound *s);
/* The original works in DirectSound units: volume is hundredths of a dB in
 * [-10000, 0] and pan the same range. Keep that so game code is unchanged. */
void     ezSoundVolume(EzSound *s, int dsVolume);
void     ezSoundPan(EzSound *s, int dsPan);
/* A LEVEL TRIM, in dB, under every level the game sets: the loudness
 * levelling's gain (ez2/loudness.h) on a song's keysound voices and its
 * preview, and on nothing else - the menus' own sounds keep theirs. Not a
 * DirectSound unit and not capped at 0 dB: a quiet imported song is RAISED,
 * which no DirectSound volume can do, and the output knee rounds what that
 * takes past full scale. It stays through ezSoundVolume / ezSoundPan /
 * ezSoundTrigger; 0 dB (the default) is the sound as it was. */
void     ezSoundTrim(EzSound *s, double db);
/* An output that stopped mid-song (unplugged, an exclusive endpoint gone, an
 * ASIO reset) leaves the clock on the wall clock; this reopens it - the
 * chosen path, else the shared one. 1 if it reopened. Cheap when nothing
 * stopped: a play stage calls it before it starts. */
int      ezAudioRecover(void);
/* ezSoundVolume + ezSoundPan + ezSoundStop + ezSoundPlay, under one lock:
 * a keysound's whole start. */
void     ezSoundTrigger(EzSound *s, int dsVolume, int dsPan, int loop);
int      ezSoundPlaying(EzSound *s);
/* A SCREEN'S SOUND WAITS FOR ITS PICTURE. From ezSoundHold(1) a sound that is
 * started counts as playing and stays at its first sample; the next frame
 * shown (ezPresent) lets them all go. A screen that opens raises it
 * (trace_screen): its voices start before its art has loaded, and were heard
 * that much ahead of the transition they belong to. What already sounds goes
 * on. */
void     ezSoundHold(int on);

/* ---- CHANNELS: a voice is a LANE, not a sample --------------------------
 *
 * The engine's unit of playback is a CHANNEL, one per lane, and a sample is
 * BOUND into it: `KEZPlayer::m40fbf0` @0x40fbf0 is "rebind a channel to the
 * sample for id `w`: a no-op when it is already bound to it; otherwise look
 * the sample up... and if it exists swap it in", and setVolume @0x40f4a0 /
 * setPan @0x40f550 then write that CHANNEL's level and pan.
 *
 * WHY THIS MATTERS, with a case from the shipped data. 11stargazer's
 * StreetMix chart puts two long notes on the same tick, on lanes 4 and 6,
 * BOTH referencing sample 152 - one at pan 10 and one at pan 117. The
 * composer splits one sample across the stereo field so holding both gives
 * the whole image. With one voice per SAMPLE the two lanes fight over it and
 * whichever was pressed last owns the pan, so the note is heard hard on one
 * side; with one voice per CHANNEL they are two voices that sum to centre,
 * which is what the cabinet does.
 *
 * A channel owns no PCM. It borrows the loaded sound's, so the sound must
 * outlive it. Everything else - play, stop, volume, pan - is the same API. */
EzSound *ezSoundChannel(void);
/* Bind `src`'s sample into the channel. Stops it if the sample changes;
 * binding what is already there leaves the cursor alone. `src` NULL unbinds.
 * Returns 1 when the channel ends up bound.
 *
 * That stop is this PRIMITIVE's, not the engine's rule. @0x40fbf0 does not
 * stop a lane's old sample when it binds a new one - it lets it ring, on a
 * buffer of its own (two per sample, round robin) - so the game never
 * rebinds a channel: ez2/kezvoice.h keeps the engine's bookkeeping and
 * tools/ez2play binds one channel per (sample, buffer) for good. */
int      ezSoundChannelBind(EzSound *ch, const EzSound *src);

/* ---- which sound card the exclusive path takes --------------------------- */
/* The exclusive path takes an ALSA device outright, and to take one you have
 * to NAME one. `hw:0,0` - the default - is card zero, device zero, and card
 * zero is whatever the kernel enumerated first: on a machine with a USB DAC
 * plugged in it is the DAC, the HDMI outputs are card 1, and the motherboard
 * jack everybody means is card 2. Guessing wrong is not loud - exclusive falls
 * back to shared and the latency work simply does nothing - so the list has to
 * be offerable rather than discovered by trial.
 *
 * ez2/alsadev.h parses /proc/asound; this reads the files and calls it. On a
 * machine with no ALSA it reports none, which is the honest answer. */
typedef struct EzAudioDevice {
    char id[16];     /* what the exclusive path wants: "hw:2,0" */
    char name[96];   /* what a person recognises it by */
} EzAudioDevice;

int ezAudioDevices(EzAudioDevice *out, int max);

/* ---- which audio path -----------------------------------------------------
 * Mirrors ez2/portcfg.h's EZ2_AUDIO_* exactly, and the two are checked against
 * each other by tests/test_layout.c the way the anchor enums are - a seam that
 * silently disagreed with the settings file would put the game on a different
 * backend from the one the operator chose. */
enum {
    EZ_AUDIO_SHARED = 0,     /* the system mixer, like any other application */
    EZ_AUDIO_EXCLUSIVE,      /* the device outright: ALSA hw:, or WASAPI      */
    EZ_AUDIO_ASIO            /* an ASIO driver. Windows only                  */
};

/* ---- starting and stopping the audio path -------------------------------- */
/* Here rather than in the player because there are now TWO implementations of
 * the exclusive path and the contract has to be written once.
 *
 * `ezAudioExclusiveDevice` names a device to take OUTRIGHT, before
 * `ezAudioInit`. Empty or unset keeps the shared device, which is the default;
 * the port has never taken a card without being asked. What the name looks
 * like is the platform's business and only the SPELLING differs:
 *
 *     Linux    an ALSA device - "hw:1,0". SDL's ALSA backend is pointed at
 *              the raw device, so SDL still owns the stream.
 *     Windows  an INDEX ("1") or a case-insensitive substring of the
 *              endpoint's friendly name ("Analog"). SDL has no exclusive mode
 *              on Windows at all, so this is a separate output path with its
 *              own IAudioClient and render thread - platform/common/ezwasapi.h.
 *     ASIO     an INDEX ("0") or a substring of the DRIVER's name
 *              ("Focusrite"), Windows only - platform/common/ezasio.h.
 *
 * Either way the effect is the same and it is the point: the system mixer and
 * its resampler leave the chain, the hardware runs at the port's own 44.1 kHz,
 * and the period is the device's minimum rather than the mixer's. Worth
 * roughly 2-3 ms, measured on Linux (../LATENCY.md).
 *
 * The device is genuinely taken - nothing else can play while the game holds
 * it - so if something already has it the open FAILS, and both backends then
 * fall back to the shared device rather than refusing to start, saying so and
 * listing what the machine has. `ezAudioAcquiredExclusive` reports which of
 * the two actually happened. */
void         ezAudioBackend(int backend, const char *device);

/* THE MASTER GAIN, 0..100 percent, over the summed mix (ez2/portcfg.h's
 * Volume). Set any time; takes effect on the next buffer. */
void         ezAudioMasterVolume(int percent);
int          ezAudioMasterVolumeGet(void);

/* THE EFFECTOR'S TONE SHELVES (ez2/tone.h): FX1's bass boost and FX2's treble
 * boost, which the original left to the sound card's mixer. Where the shelves
 * should stand, in dB - 0, 0 is flat and takes them out of the chain. Set any
 * time; the mix glides there over ~20 ms. `steep` picks the 12 dB/oct shelf
 * over the 6 dB/oct one. */
void         ezAudioTone(double bass_db, double treble_db);
void         ezAudioToneSteep(int steep);

/* THE MASTER CHAIN (ez2/master.h): the compressor and the rest of what the whole
 * mix goes through, as portcfg's `Compressor`, `Warmth`, `Air`, `Width` and
 * `Limiter`. Nothing in it looks ahead, so it adds no latency. Set any time; the
 * mix goes over to it in 20 ms. Its meters run between ezAudioMasterMeter(1) and
 * (0); each read gives what there was since the last. */
struct ez2_master_set;
struct ez2_master_meters;
void         ezAudioMaster(const struct ez2_master_set *set);
void         ezAudioMasterMeter(int on);
void         ezAudioMasterRead(struct ez2_master_meters *out);

/* Which backend is actually LIVE, which is not always the one asked for: every
 * path falls back to shared rather than refusing to start. EZ_AUDIO_* again,
 * and it is what the settings page reports. */
int          ezAudioActiveBackend(void);

/* Kept because the test menu and the CLI both speak in terms of "take the
 * card": exactly ezAudioBackend(EZ_AUDIO_EXCLUSIVE, device), or
 * EZ_AUDIO_SHARED when `device` is null or empty. */
void         ezAudioExclusiveDevice(const char *device);
int          ezAudioAcquiredExclusive(void);

/* The devices a given backend offers - EZ_AUDIO_EXCLUSIVE for the sound cards
 * or WASAPI endpoints, EZ_AUDIO_ASIO for the registered ASIO drivers. Takes
 * the backend explicitly because `--audio-devices` shows every list a machine
 * has, and because enumerating must never depend on what has been selected. */
int          ezAudioDevicesFor(int backend, EzAudioDevice *out, int max);

int          ezAudioInit(void);
void         ezAudioShutdown(void);

/* The audio clock in milliseconds: frames the DEVICE has consumed, not frames
 * handed to it. Judgement reads this, so a stall in the render loop moves the
 * picture and never the music. */
unsigned int ezAudioTimeMs(void);

/* THE AUDIO PATH AS IT RUNS (BENCHMARK-ROADMAP.md P5): the backend in force,
 * the period the device asks for, how evenly the mix calls come (mean,
 * spread, worst interval, in ms) and how many came more than two periods
 * late, over the last 512 calls; and the device clock's drift against the
 * wall clock in parts per million since the stats were reset (0 until five
 * seconds of it). The reset starts a fresh window. */
typedef struct EzAudioStats {
    int    backend;         /* EZ_AUDIO_*, in force */
    int    exclusive;       /* the device was taken */
    int    rate;            /* the mixer's sample rate */
    int    period_frames;   /* the last mix call's size */
    double period_ms;
    int    calls;           /* mix calls since the reset */
    double call_mean_ms, call_spread_ms, call_worst_ms;
    int    late_calls;      /* more than two periods after the last */
    double drift_ppm;
    double window_s;        /* the drift's window */
} EzAudioStats;
void         ezAudioStats(EzAudioStats *out);
void         ezAudioStatsReset(void);
/* The same clock with the fraction, smoothed across the device's steps
 * (platform/common/ezaudio.c) - what the play loop draws by. */
double       ezAudioTimeMsF(void);

/* ---- input -------------------------------------------------------------- */
/* The engine polls; it does not take events. Obj40C180 keeps a 128-entry table
 * and a four-state press tracker per entry (see include/bigbase.h). */
void ezInputPoll(void);
int  ezInputDown(int channel);
/* THE OPERATOR'S COMBOS PLAY NOTHING (ezPlatformRestartEnable). With both
 * STARTs down the effector row is let go for whoever reads it, here and in the
 * events, until each button has really come up: held three seconds in a song,
 * FX4 took the speed to its end and the card kept it (the owner, 2026-12-29).
 * What went down BEFORE the STARTs was heard, so a song asks here: 0 none of
 * those buttons is down, 1 some are, 2 a whole combo. Always 0 where there are
 * no combos, and in the test menu, whose input page shows every button. */
int  ezInputCombo(void);

/* NEW, and a deliberate divergence worth stating plainly.
 *
 * Polling a level once a frame quantises every press to the frame interval -
 * 16.7 ms at 60 Hz. The KOOL window on a real chart is 6 ms, and on some
 * charts 4. A frame-quantised port cannot award a judgement it is not able to
 * measure, so timing would be decided by where a press happened to land
 * relative to a vsync rather than by the player.
 *
 * So the portable layer also exposes press/release EVENTS carrying the time
 * they actually arrived. The engine's polled view above is unchanged and still
 * drives everything that is not judgement.
 *
 * This makes the port MORE precise than the original rather than equal to it,
 * which is a divergence inside the "must be exact" column and is recorded as
 * such in docs/PORTING.md section 15. */
typedef struct EzInputEvent {
    int          channel;
    int          down;        /* 1 = pressed, 0 = released */
    unsigned int time_ms;     /* when it arrived, on ezTimeMs's clock */
    /* The same, to the nanosecond, where the device said (SDL's key and pad
     * events do; a frame's settle and a script stamp the moment they ran) -
     * the input check's intervals (BENCHMARK-ROADMAP.md P4). Same clock as
     * ezTimeMsF * 1e6. */
    unsigned long long time_ns;
} EzInputEvent;

/* Drain up to `max` events; returns how many were written. */
int ezInputEvents(EzInputEvent *out, int max);

/* Rebind a channel to one or more physical CONTROLS, by name. Replaces
 * whatever the channel had; a `count` of zero unbinds it. Returns how many
 * names resolved, so a caller can report the ones that did not.
 *
 * A name is anything ez2/bindspec.h spells: an SDL scancode name ("S",
 * "Space", "Left Shift"), a pad button (`0810:e501/b3`) or a hat direction
 * (`0810:e501/h0.up`). A channel may hold several, and it is DOWN when any of
 * them is - which is what lets a cabinet keep an operator's keyboard bound
 * alongside the panel.
 *
 * The backend owns scancodes and `ez2/keyconf.c` owns the file format, which
 * is why this takes names and not codes: the parser then needs no SDL and is
 * testable with no window.
 *
 * (This was ezBindKeys, and the name was a lie the moment a binding could be
 * a turntable axis.) */
int ezBindControls(int channel, const char *const *names, int count);

/* 1 if that control name is one the backend can resolve. For diagnostics:
 * without it a caller can see that a binding failed but not say which name was
 * wrong. A PAD binding is valid whether or not the device is plugged in right
 * now - refusing it would delete a player's bindings on the one launch they
 * forgot the controller. */
int ezControlNameValid(const char *name);

/* THE RAW CONTROL, for a binding page: the name of the last thing pressed,
 * whatever it is bound to or not, written to `out` and then forgotten. Returns
 * 1 when there was one.
 *
 * ezInputEvents cannot answer this - it reports CHANNELS, so a control bound to
 * nothing produces no event at all, and "press what you want" has to hear
 * exactly those. Capture is armed by ezInputCaptureArm() and only records while
 * armed, so ordinary play does not carry it. `want_axes` makes an AXIS count
 * as a control, which binding a turntable needs and binding a button must not
 * have - or resting a hand on a stick would claim the binding. */
void ezInputCaptureArm(int want_axes);
int  ezInputCapture(char *out, int n);

/* ---- input devices ------------------------------------------------------ */
/* Pads, sticks, turntables, panels. `key` is what a config file names -
 * `vid:pid`, with `#n` for the n-th board of that make, THE SAME KEY
 * lights.ini uses, so one vocabulary names both halves of the machine. */
typedef struct EzPadDevice {
    char key[32];
    char name[128];
    int  buttons, axes, hats;
} EzPadDevice;

/* Enumerate. `ezPadRescan` opens what is there and returns how many; it is
 * called for you on hot-plug, and once at startup by whoever binds. */
int  ezPadRescan(void);
/* How many devices arrived after the start (hot-plugged, or a board that
 * re-enumerated): the lamp layer reopens its HID handles when it moves. */
unsigned ezPadAddedCount(void);
int  ezPadDevices(EzPadDevice *out, int max);

/* ---- the turntables ----------------------------------------------------- */
/* The cabinet gives the game both a pair of digital scratch bits (slots
 * 0x0f/0x10, bindButtons @0x418c90) and a separate analog encoder position
 * (m40c4b0 @0x40c4b0, ports 0x103/0x104). A USB turntable has only the second,
 * so binding one here ALSO raises the two scratch channels as it turns - see
 * platform/common/ezpad.c, which marks that synthesis as the port invention it
 * is. */
enum { EZ_TT_P1 = 0, EZ_TT_P2, EZ_TT_COUNT };

/* `spec` is an ANALOG binding from ez2/bindspec.h - `0810:e501/a0`,
 * `0810:e501/a0:rev`, `mouse/x:8`, `vtt:4` - or null/empty to unbind. Returns
 * 1 when it was understood. */
int  ezBindAnalog(int tt, const char *spec);
int  ezAnalogBound(int tt);

/* 0..255, the encoder byte the cabinet's own port would carry. */
int  ezAnalogPos(int tt);
/* Signed movement since the last call, which this clears - the select wheel
 * wants deltas, not a position (ez2/selectwheel.h's accumulator). */
int  ezAnalogDelta(int tt);
/* The seat: 1 swaps the 1P and 2P banks (keys, scratch, pedal, START) in
 * everything this module reports, for a one-player credit opened from 2P's
 * START - the game keeps seeing 1P, the player sits at 2P. 0 restores. The
 * turntables swap with them: ezAnalog*(EZ_TT_P1) is the seated player's.
 * Returns the side it replaces. */
int  ezInputSeat(int side);
/* The empty seat: in a one-player credit the (logical, post-swap) 2P bank is
 * silenced - no events, ezInputDown 0, its turntable still. EZ_SOLO_JOIN
 * keeps that bank's START, for a screen where a second player may join.
 * Returns the mode it replaces. */
enum { EZ_SOLO_OFF = 0, EZ_SOLO_JOIN, EZ_SOLO_ALL };
int  ezInputSolo(int mode);
/* Microswitch debounce: a second edge on a channel within `ms` of the last
 * is ignored. The first edge is never delayed. 0 turns it off. */
void ezInputDebounce(int ms);
/* A press within `ms` of the same channel's last release is the switch
 * bouncing back (a pedal's spring), not a hit. 0 (the default) = off. */
void ezInputReleaseDebounce(int ms);
/* NEW (EZ2EDIT-ROADMAP.md 7b). A channel raised or dropped by a host - the
 * editor's buttons for a session running inside it (ezPlatformEmbed), which
 * hears no events of its own. The same path the turntable's synthesised
 * directions and the oracle's script take. */
void ezInputInject(int channel, int down);
/* 1 when the turntable is the VIRTUAL one driven by the scratch keys (vtt:)
 * - its movement is those keys, so a menu's accumulator must not step on it
 * a second time. */
int  ezAnalogVirtual(int tt);

/* Logical channels. The cabinet's own numbering is Obj40C180's 128-entry
 * table, which is not modelled yet; these are the port's, and the mapping to
 * real keys lives in the backend. */
enum {
    EZ_IN_KEY1 = 0, EZ_IN_KEY2, EZ_IN_KEY3, EZ_IN_KEY4, EZ_IN_KEY5,
    EZ_IN_KEY6, EZ_IN_KEY7,
    EZ_IN_SCRATCH_UP, EZ_IN_SCRATCH_DOWN,
    EZ_IN_PEDAL,
    EZ_IN_START,
    /* The cabinet's four EFFECTOR buttons above the keys - the in-game
     * speed/boost row (GFMainGameDirector::m45f640 @0x45f640 steps the
     * speed on its codes 9/0xa; the boosts ride the others). Appended so
     * existing channel indices hold. */
    EZ_IN_EFFECT1, EZ_IN_EFFECT2, EZ_IN_EFFECT3, EZ_IN_EFFECT4,
    /* PLAYER 2's bank. The shipped .gds descriptors route the second
     * side's hardware as cab codes 18..22 (keys 1-5), 8/9 (keys 6-7 in the
     * 14K layout), 23/24 (the scratch pair) and 25 (the pedal) - one slot
     * spans BOTH banks in ClubMix/SpaceMix, so binding these is what makes
     * the right half of a shared field reachable at all. Appended, as
     * always, so existing indices hold. */
    EZ_IN_P2_KEY1, EZ_IN_P2_KEY2, EZ_IN_P2_KEY3, EZ_IN_P2_KEY4,
    EZ_IN_P2_KEY5, EZ_IN_P2_KEY6, EZ_IN_P2_KEY7,
    EZ_IN_P2_SCRATCH_UP, EZ_IN_P2_SCRATCH_DOWN,
    EZ_IN_P2_PEDAL, EZ_IN_P2_START,
    /* THE CABINET'S OWN TWO OPERATOR BUTTONS, which this enum simply stopped
     * short of. The test menu's pages read them directly - every page's
     * update2 guards its body with `getState(1) != 2` (TEST leaves) and
     * TestVideo @0x4771a0 steps on `getState(2)` (SERVICE) beside the two
     * starts - so they are the game's, not the port's, and the menu needs no
     * play key. Appended, as always, so existing indices hold. */
    EZ_IN_TEST, EZ_IN_SERVICE,
    /* THE COIN INPUT - cabinet slot 3, which bindButtons @0x418c90 gives
     * the keyboard's F3 (bit 0x72) beside the mech. serviceCoins @0x418760
     * bumps the credit counter on it, and the counter is what the title's
     * START arm, the join rules and the press-start prompts read (see
     * ez2/credit.h). Appended, as always, so existing indices hold. */
    EZ_IN_COIN,
    EZ_IN_COUNT
};

/* ---- cabinet I/O -------------------------------------------------------- */
/* Ports 0x100..0x106, the original machine's ISA card: platform/common/
 * ezcabinet.c, on 32-bit Windows with a driver that opens them. No card
 * anywhere else, and then reads are 0xff and writes nothing. */
int  ezCabinetPresent(void);
int  ezCabinetRead(int port);
void ezCabinetWrite(int port, int value);

/* ---- lamps -------------------------------------------------------------- */
/* THE CABINET'S LAMPS, ON WHATEVER HARDWARE IS ACTUALLY HERE.
 *
 * The MODEL is ez2/lamps.h - the four output words the original pushes at
 * ports 0x100..0x103 once a tick, and the routing and screen rules that move
 * them. It needs no platform and is tested with nothing plugged in. This is
 * the other half: getting those bits onto a real lamp.
 *
 * The shape is 2EZConfig's, because the bindings are (ez2/lampcfg.h): a lamp
 * is bound to a DEVICE and an OUTPUT INDEX on it, the index being the flat
 * position over that device's HID output controls - buttons first, ranged
 * values after. ez2/hidout.c reproduces that numbering from the device's own
 * report descriptor, so an index worked out in 2EZConfig means the same thing
 * here.
 *
 * A machine with no lighting board is the normal case and is not an error:
 * ezLightsOpen returns 0 devices, every write is a no-op, and the model still
 * runs so the cabinet seam and any debug overlay see the right bits. */

/* Bring the light output up. Returns the number of output-capable devices
 * found, 0 if there are none, negative if the HID layer itself would not
 * start. Safe to call twice; the second call re-enumerates. */
int  ezLightsOpen(void);
void ezLightsClose(void);

/* One device the binding UI can offer. `key` is what a lights.ini names -
 * `vid:pid`, with a `#n` suffix when several identical boards are present. */
typedef struct EzLightDevice {
    char key[32];
    char name[128];
    int  outputs;        /* how many bindable outputs it has */
} EzLightDevice;

/* Fill up to `max` devices; returns how many were written. */
int  ezLightDevices(EzLightDevice *out, int max);

/* The label for one output on one device ("Button 3", "LED 0x4b"), for a
 * binding list. Returns 0 when there is no such device or output. */
int  ezLightOutputName(const char *key, int output, char *buf, int n);

/* One output's HID usage page and usage (0x08 is the LED page, and on the
 * cabinet's Arduino bridge the usage IS the lamp number 1..24), so a board
 * can be recognised by its descriptor rather than its name. Returns 0 when
 * there is no such device or output. */
int  ezLightOutputUsage(const char *key, int output, int *page, int *usage);

/* Set one bound output. `value` is 0..1; a one-bit output is on above 0.5,
 * which is setLight's own rule. Nothing is written to the device until
 * ezLightsFlush - a frame usually moves several lamps and they belong in one
 * report. */
void ezLightSet(const char *key, int output, float value);

/* Push every device whose state changed since the last flush. Cheap and
 * idempotent when nothing moved, so it can be called every frame. */
void ezLightsFlush(void);

/* ---- plugins ---------------------------------------------------------------
 * A plugin is a SEPARATE PROGRAM the port writes newline-delimited JSON to.
 * ../ez2/pluginmsg.h holds the protocol and the reasoning; the short version
 * is that out-of-process is what keeps a plugin from taking a cabinet down
 * mid-song, and what lets a plugin be written in any language under any
 * licence despite the port being GPL-3.
 *
 * Nothing here is required: with no plugin the game is unchanged, and a
 * `--plugin` naming a program that does not exist is a logged line rather
 * than a failure to start. */
int  ezPluginStart(const char *command);   /* 1 if it is running */
int  ezPluginStartArgs(const char *const *argv);   /* the same, already split; its place + 1; EZ_PLUGINS may run */
void ezPluginSend(const char *line);       /* one complete line, newline and all; to every one */
void ezPluginSendTo(int which, const char *line);  /* to the one ezPluginReadFrom named */
/* The next line one of them has printed that starts with `{`, without its end;
 * 0 when there is none yet. NEVER WAITS. Their other lines go to our stdout. */
int  ezPluginRead(char *line, int cap);
int  ezPluginReadFrom(int *which, char *line, int cap);   /* ...and whose it is, 0.. */
#define EZ_PLUGINS 4
int  ezPluginRunning(void);
int  ezPluginAlive(int which);                    /* that one has not ended */
void ezPluginStop(void);                   /* closes its input, then waits */

/* ---- what the port said, on disk ----------------------------------------- */
/* On a cabinet nobody is watching a terminal, and everything worth reading
 * when something is wrong - which folder it decided it was in, why the
 * exclusive audio open failed, how many lamps a board offered - goes past in a
 * console window that is gone by the time anybody asks.
 *
 * `ezLogOpen` starts a copy of it in a file, WITHOUT taking it off the console
 * (see platform/common/ezlog.c: it hooks SDL_Log and forwards, rather than
 * redirecting a stream). Appends, and truncates past a megabyte, so restarting
 * after a crash does not wipe the run that crashed. */
/* The format attribute is not decoration: these are the only printf-shaped
 * functions in the port the compiler was not checking, and an argument that
 * does not match its %s is a crash on a cabinet rather than a warning here. */
#if defined(__GNUC__) || defined(__clang__)
#define EZ_PRINTFLIKE(f, a) __attribute__((format(printf, f, a)))
#else
#define EZ_PRINTFLIKE(f, a)
#endif

int  ezLogOpen(const char *path);
void ezLogf(const char *fmt, ...) EZ_PRINTFLIKE(1, 2);     /* printf + file */
void ezLogErrf(const char *fmt, ...) EZ_PRINTFLIKE(1, 2);  /* stderr + file */
void ezLogClose(void);
/* The file ezLogOpen opened, "" when there is none (the benchmark report
 * copies its tail in). */
const char *ezLogPath(void);

/* ---- files -------------------------------------------------------------- */
/* The tree every path below resolves against. */
void ezSetAssetRoot(const char *root);

/* The executable's OWN directory, but only if it looks like a game data folder
 * - a `sound` and a `system` beside it, either spelling. Returns 1 and writes
 * the path, 0 and an empty string otherwise.
 *
 * THIS IS WHAT MAKES THE WINDOWS BUILD A DROP-IN: copy the folder onto a
 * cabinet, run it, and it finds its own assets with no arguments and nobody
 * there to type any. See ../WINDOWS.md. `--root` and `EZ2_ROOT` still win -
 * this is the default, not an override - and because it PROBES rather than
 * assumes, a developer running out of a build tree is unaffected. */
int  ezAssetRootHere(char *out, int outSize);

/* The executable's own directory, with no probe: what "beside the executable"
 * means for a file the port ships next to itself (the scene library). Forward
 * slashes, no trailing separator. Returns 1, or 0 and an empty string. */
int  ezExeDir(char *out, int outSize);

/* Case-insensitive, backslash-tolerant resolution over the asset tree: the
 * game hard-codes paths like "system\\TestMode\\Grid.bmp" - and mixes the case
 * of the very same directory between call sites ("System\\PatchNote\\..." and
 * "system\\modeselect\\..." are three lines apart in
 * src/modeselectctor.cpp), so this is required, not a nicety. */
int  ezPathResolve(const char *gamePath, char *out, int outSize);

/* `foo.bmp` -> `foo.abm`, 1 if it applied. THE GAME ASKS FOR .bmp AND THE TREE
 * SHIPS .abm - there is not one .bmp in it (docs/PORTING.md section 8) - so
 * this rule sits behind both the resolver and the literal-path fallback. */
int  ezPathBmpToAbm(const char *path, char *out, int outSize);

/* THE HD PACK (UPSCALING.md, route C): a folder mirroring the asset tree's
 * relative paths with upscaled 32-bit .abm, used automatically when it sits
 * beside the executable as `hd/`, or named with --hd. A texture the pack has
 * is drawn from the pack at the ORIGINAL's logical size; a texture it lacks
 * comes from the game tree as before. The pack never replaces the game's
 * files.
 *
 * SINCE 2026-09-15 THE PACK IS A THEME (ez2/theme.h, MODDING.md section 5):
 * ezHdPackSet appends it as the last entry of the theme list, and the two
 * lookups below walk EVERY theme in order, so a theme's own texture or movie
 * beats the pack's. ezHdPack answers whether any theme is registered. */
/* The inspector overlay (common/ezinspect.h): F12, or EZ2_INSPECT=1. The
 * level: off, the overlay (files watched only while it is up - a cabinet),
 * or everything watched all the time (a developer's run). */
enum { EZ_INSPECT_OFF, EZ_INSPECT_OVERLAY, EZ_INSPECT_WATCH };
void        ezInspectEnable(int level);
/* 1 when files are being watched now - the level, or the overlay up. */
int         ezInspectWatching(void);
void        ezInspectToggle(void);
void        ezHdPackSet(const char *dir);        /* appends; NULL / "" = nothing */
const char *ezHdPack(void);
/* The pack's file for a resolved game-tree path, case-insensitively, with
 * the .bmp -> .abm rule; 1 if the pack has it. */
/* `resolved` (an absolute path the resolver produced) relative to the asset
 * root - "system/disc/foo.abm" - or 0 when it is not under the root. The
 * text manifest (ez2/textspec.h) is keyed by this. */
int         ezPathAssetRel(const char *resolved, char *out, int outSize);
int         ezPathHdResolve(const char *resolvedGamePath, char *out, int outSize);
/* The pack's upscaled movie for a resolved `.spv`: the same relative path
 * with `.mp4`, 1 if the pack has one. See the comment in ezpath.c. */
int         ezPathHdVideo(const char *resolvedSpvPath, char *out, int outSize);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_PLATFORM_H */
