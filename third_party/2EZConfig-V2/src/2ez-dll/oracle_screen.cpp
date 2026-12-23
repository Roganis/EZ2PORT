/**
 * Screen oracle - the recorder and script driver inside the running
 * original. See oracle_screen.h for the settings and the design doc.
 *
 * What is hooked, all by RVA in EZ2AC FINAL EX (image base 0x400000), all
 * matched at 100% in the decomp so the layouts below are known:
 *
 *   0x405d80  KGraphics::m405d80()                 the present. Before it
 *             runs, the back buffer (+0x38) is locked and dumped, and the
 *             frame record written; after it, the script delivers the
 *             actions due for the frame that just ended.
 *   0x408d00  KGraphics::loadTexture(name, out, key)   every file texture
 *   0x409200  KGraphics::findOrCreateTexture(name, out, key, flag)  the
 *             video player's surfaces
 *             Both are post-hooked to label the surface at (*out)->surface,
 *             which is what DrawPrimitive's stage-0 texture then names.
 *   0x408130  KGraphics::m408130(mode)   the texture-stage recipe, so a draw
 *             carries the combiner mode the port's ezSetCombiner takes.
 *
 * The DrawPrimitive hook itself belongs to ddraw/ddraw7_fix.cpp and calls
 * onDrawPrimitive; the screen hook belongs to screen_trace.cpp and calls the
 * observer. Input goes through ez2dj_io_input.cpp's scripted port state.
 *
 * Output (all in oracle_screen_out):
 *   frames.txt    one line per present: F frame screen_seq vft frame_in_screen
 *                 ms draw_first draw_count pixel_index; S lines at screen
 *                 entry/exit; # header lines with the pixel format
 *   draws.bin     116-byte records, little-endian, see writeDraw()
 *   textures.txt  id name key, one per labelled surface
 *   pixels.raw    back-buffer frames, tightly packed, format per the header
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "oracle_screen.h"

#include <windows.h>
#include <mmsystem.h>
#include <d3d.h>
#include <ddraw.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>

#include "hooks.h"
#include "logger.h"
#include "settings.h"
#include "screen_trace.h"
#include "ez2dj-io/ez2dj_io_input.h"
#include "game_defs.h"

extern "C" {
#include "oscript.h"   /* port/ez2/oscript.h - the shared script */
}

namespace {

const uint32_t RVA_PRESENT      = 0x5d80;
const uint32_t RVA_LOADTEXTURE  = 0x8d00;
const uint32_t RVA_FINDORCREATE = 0x9200;
const uint32_t RVA_STAGEMODE    = 0x8130;
const uint32_t RVA_SONGSTART    = 0x14630;   // KSongPlayerBase::start - the chart's zero
const uint32_t OFF_BACK         = 0x38;    // KGraphics::m_back

typedef int  (__attribute__((thiscall)) *PFN_Present)(void* self);
typedef int  (__attribute__((thiscall)) *PFN_LoadTexture)(void* self, char* name, void** out, char* key);
typedef int  (__attribute__((thiscall)) *PFN_FindOrCreate)(void* self, char* name, void** out, char* key, int flag);
typedef void (__attribute__((thiscall)) *PFN_StageMode)(void* self, int mode);
typedef void (__attribute__((thiscall)) *PFN_SongStart)(void* self);
typedef HRESULT (STDMETHODCALLTYPE *PFN_Blt)(IDirectDrawSurface7* self, LPRECT dst, IDirectDrawSurface7* src, LPRECT srcRect, DWORD flags, LPDDBLTFX fx);
typedef HRESULT (STDMETHODCALLTYPE *PFN_BltFast)(IDirectDrawSurface7* self, DWORD x, DWORD y, IDirectDrawSurface7* src, LPRECT srcRect, DWORD trans);

PFN_Present      g_origPresent      = nullptr;
PFN_LoadTexture  g_origLoadTexture  = nullptr;
PFN_FindOrCreate g_origFindOrCreate = nullptr;
PFN_StageMode    g_origStageMode    = nullptr;
PFN_SongStart    g_origSongStart    = nullptr;
bool             g_chartRaised      = false;   // one "chart" per play screen
PFN_Blt          g_origBlt          = nullptr;
PFN_BltFast      g_origBltFast      = nullptr;
IDirectDrawSurface7* g_back         = nullptr;   // the back buffer, once seen

uintptr_t g_base = 0;
CRITICAL_SECTION g_lock;
bool g_armed = false;

FILE* g_frames   = nullptr;
FILE* g_draws    = nullptr;
FILE* g_textures = nullptr;
FILE* g_pixels   = nullptr;
char  g_framesBuf[1 << 20];
char  g_drawsBuf[4 << 20];
char  g_pixelsBuf[8 << 20];

unsigned long g_frame       = 0;     // presents so far
unsigned long g_screenSeq   = 0;     // screen entries so far
unsigned long g_frameInScr  = 0;
unsigned long g_drawCount   = 0;     // draws written so far (record index)
unsigned long g_drawFirst   = 0;     // first draw of the current frame
long          g_pixelIndex  = 0;     // frames dumped so far
int           g_pixelsEvery = 1;
unsigned long g_maxFrames   = 36000;
int           g_mode        = -1;    // last m408130 mode
bool          g_pixelHeader = false;
DWORD         g_t0          = 0;

osc*  g_script = nullptr;
bool  g_quitting = false;

// THE PLAY SCREEN IS KEYED ON TIME, not on frames: its notes fall on the
// clock whatever the frame rate does, and under a loaded GPU the game held
// 53 fps against the pacer's 60. So while the play screen runs the script
// is advanced by ELAPSED TIME - as many frames as 60 Hz would have shown
// since the screen was entered - and a press lands on the note whatever
// the present count says. Every other screen steps per frame, as its
// logic does.
bool  g_timeKeyed = false;
DWORD g_screenEnterMs = 0;
unsigned long g_scriptFrames = 0;   // frames delivered on this screen

// THE PACER. Full screen the game's loop is paced by the present alone (its
// own 17/17/16 ms sleep pacer is windowed-only), so under vsync it runs at
// the monitor's rate - 234 fps on a 240 Hz desktop - and the play screen,
// which keys on time, sees four frames per cabinet frame. DXVK's limiter did
// not take through the ddraw wrapper (142 fps), so the present hook holds
// the cabinet's rate itself: after the original present, wait out the rest
// of the frame's budget on the QPC clock, sleeping to within a millisecond
// and spinning the last stretch.
int      g_fps = 60;
LONGLONG g_qpcFreq = 0;
LONGLONG g_nextFrameQpc = 0;

void paceFrame() {
    if (g_fps <= 0 || !g_qpcFreq) return;
    const LONGLONG budget = g_qpcFreq / g_fps;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (g_nextFrameQpc == 0 || now.QuadPart > g_nextFrameQpc + budget * 4)
        g_nextFrameQpc = now.QuadPart;   // first frame, or we fell far behind: resync
    g_nextFrameQpc += budget;
    for (;;) {
        QueryPerformanceCounter(&now);
        const LONGLONG left = g_nextFrameQpc - now.QuadPart;
        if (left <= 0) break;
        if (left > g_qpcFreq / 500) Sleep(1);   // more than 2 ms to go
        else YieldProcessor();
    }
}

std::map<void*, uint32_t> g_texIds;
uint32_t g_nextTexId = 1;
struct SurfSize { DWORD w, h; };
std::map<void*, SurfSize> g_surfSizes;   // source surface sizes, for a blit's uv

// ---- the screens, canonically named for the script -------------------------

const char* canonicalName(unsigned vft) {
    switch (vft) {
        case 0x0048D2F4: return "play";
        case 0x0048D310: return "test";
        case 0x0048D32C: return "gameover";
        case 0x0048D348: return "title";      // the title/attract loop, 2ez calls it Round
        case 0x0048D364: return "ending";
        case 0x0048D380: return "result";
        case 0x0048D39C: return "mode";
        case 0x0048D3B8: return "select";
        case 0x0048D3D4: return "attract";
        case 0x0048D3F0: return "ranking";
        case 0x0048D40C: return "warning";    // the health warning, 2ez calls it FirstRound
        case 0x0048D428: return "continue";
        case 0x0048D444: return "modeintro";
        // EZ2CATCH and CV2MIX run their own main-game screens; the port
        // names every stage "play", and a script says `screen play`
        case 0x0048D460: return "play";
        case 0x0048D47C: return "play";
        case 0x0048D498: return "gfresult";
        default:         return "unknown";
    }
}

// ---- files ---------------------------------------------------------------------

void closeAll() {
    if (g_frames)   { fclose(g_frames);   g_frames = nullptr; }
    if (g_draws)    { fclose(g_draws);    g_draws = nullptr; }
    if (g_textures) { fclose(g_textures); g_textures = nullptr; }
    if (g_pixels)   { fclose(g_pixels);   g_pixels = nullptr; }
}

void finish(const char* why) {
    EnterCriticalSection(&g_lock);
    if (g_armed) {
        g_armed = false;
        if (g_frames) fprintf(g_frames, "# ended %s frames=%lu draws=%lu pixels=%ld\n",
                              why, g_frame, g_drawCount, g_pixelIndex);
        closeAll();
        Logger::info(std::string("[OracleScreen] closed: ") + why);
    }
    LeaveCriticalSection(&g_lock);
}

// ---- textures -----------------------------------------------------------------

void labelSurface(void* surface, const char* name, const char* key, const char* how) {
    if (!surface) return;
    EnterCriticalSection(&g_lock);
    // A fresh id every time: a surface freed and re-created at the same
    // address is a different picture, and the draws already recorded under
    // the old id keep the old name.
    const uint32_t id = g_nextTexId++;
    g_texIds[surface] = id;
    g_surfSizes.erase(surface);
    if (g_textures)
        fprintf(g_textures, "%u\t%s\t%s\t%s\t%p\n", id, name ? name : "-",
                key ? key : "-", how, surface);
    LeaveCriticalSection(&g_lock);
}

uint32_t idForSurface(void* surface) {
    if (!surface) return 0;
    std::map<void*, uint32_t>::iterator it = g_texIds.find(surface);
    if (it != g_texIds.end()) return it->second;
    uint32_t id = g_nextTexId++;
    g_texIds[surface] = id;
    if (g_textures) fprintf(g_textures, "%u\t?\t-\tunlabelled\t%p\n", id, surface);
    return id;
}

// ---- the draw record ----------------------------------------------------------

struct DrawVert { float x, y, u, v; uint32_t color; };
struct DrawRec {
    uint32_t frame, type, fvf, tex0, tex1, mode, src, dst, nverts;
    DrawVert v[4];
};

size_t fvfStride(DWORD fvf, size_t* posBytes, size_t* diffuseAt, size_t* texAt) {
    size_t off = 0;
    switch (fvf & D3DFVF_POSITION_MASK) {
        case D3DFVF_XYZ:    off = 12; break;
        case D3DFVF_XYZRHW: off = 16; break;
        case D3DFVF_XYZB1:  off = 16; break;
        case D3DFVF_XYZB2:  off = 20; break;
        case D3DFVF_XYZB3:  off = 24; break;
        case D3DFVF_XYZB4:  off = 28; break;
        case D3DFVF_XYZB5:  off = 32; break;
        default:            off = 16; break;
    }
    *posBytes = off;
    if (fvf & D3DFVF_NORMAL)    off += 12;
    if (fvf & D3DFVF_RESERVED1) off += 4;
    *diffuseAt = (fvf & D3DFVF_DIFFUSE) ? off : (size_t)-1;
    if (fvf & D3DFVF_DIFFUSE)   off += 4;
    if (fvf & D3DFVF_SPECULAR)  off += 4;
    const size_t ntex = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    *texAt = ntex ? off : (size_t)-1;
    off += ntex * 8;
    return off;
}

// ---- blits ----------------------------------------------------------------------
// The original draws a few things straight onto the back buffer with
// DirectDraw - the warning picture, the fades (COLORFILL) - and those never
// reach DrawPrimitive. Recorded as type 1 (Blt), 2 (COLORFILL) or 3
// (BltFast) with the destination rectangle as the four corners and the
// source rectangle normalised to the source surface, so a blit compares
// with the port's quad of the same picture.


SurfSize surfaceSize(IDirectDrawSurface7* s) {
    std::map<void*, SurfSize>::iterator it = g_surfSizes.find(s);
    if (it != g_surfSizes.end()) return it->second;
    SurfSize sz = { 0, 0 };
    DDSURFACEDESC2 desc;
    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    if (SUCCEEDED(s->GetSurfaceDesc(&desc))) { sz.w = desc.dwWidth; sz.h = desc.dwHeight; }
    g_surfSizes[s] = sz;
    return sz;
}

void recordBlit(uint32_t type, IDirectDrawSurface7* src, const RECT& dst, const RECT* srcRect,
                DWORD flags, uint32_t color) {
    if (!g_armed || !g_draws) return;
    DrawRec r;
    memset(&r, 0, sizeof(r));
    r.frame = g_frame;
    r.type  = type;
    r.fvf   = flags;
    r.mode  = (uint32_t)-1;
    r.nverts = 4;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    if (src) {
        r.tex0 = idForSurface(src);
        SurfSize sz = surfaceSize(src);
        if (srcRect && sz.w && sz.h) {
            u0 = (float)srcRect->left / sz.w;   v0 = (float)srcRect->top / sz.h;
            u1 = (float)srcRect->right / sz.w;  v1 = (float)srcRect->bottom / sz.h;
        }
    }
    const float l = (float)dst.left, t = (float)dst.top, rr = (float)dst.right, b = (float)dst.bottom;
    // the same winding the quad family uses: (l,b) (l,t) (r,b) (r,t)
    r.v[0].x = l;  r.v[0].y = b; r.v[0].u = u0; r.v[0].v = v1;
    r.v[1].x = l;  r.v[1].y = t; r.v[1].u = u0; r.v[1].v = v0;
    r.v[2].x = rr; r.v[2].y = b; r.v[2].u = u1; r.v[2].v = v1;
    r.v[3].x = rr; r.v[3].y = t; r.v[3].u = u1; r.v[3].v = v0;
    for (int i = 0; i < 4; i++) r.v[i].color = color;
    EnterCriticalSection(&g_lock);
    fwrite(&r, sizeof(r), 1, g_draws);
    g_drawCount++;
    LeaveCriticalSection(&g_lock);
}

HRESULT STDMETHODCALLTYPE HookedBlt(IDirectDrawSurface7* self, LPRECT dst, IDirectDrawSurface7* src,
                                    LPRECT srcRect, DWORD flags, LPDDBLTFX fx) {
    if (g_armed && self == g_back) {
        RECT d;
        if (dst) d = *dst;
        else { SurfSize sz = surfaceSize(self); d.left = 0; d.top = 0; d.right = (LONG)sz.w; d.bottom = (LONG)sz.h; }
        if (flags & DDBLT_COLORFILL)
            recordBlit(2, nullptr, d, nullptr, flags, fx ? (uint32_t)fx->dwFillColor : 0);
        else
            recordBlit(1, src, d, srcRect, flags, 0xffffffffu);
    }
    return g_origBlt(self, dst, src, srcRect, flags, fx);
}

HRESULT STDMETHODCALLTYPE HookedBltFast(IDirectDrawSurface7* self, DWORD x, DWORD y, IDirectDrawSurface7* src,
                                        LPRECT srcRect, DWORD trans) {
    if (g_armed && self == g_back && src) {
        RECT d;
        SurfSize sz = surfaceSize(src);
        LONG w = srcRect ? srcRect->right - srcRect->left : (LONG)sz.w;
        LONG h = srcRect ? srcRect->bottom - srcRect->top : (LONG)sz.h;
        d.left = (LONG)x; d.top = (LONG)y; d.right = (LONG)x + w; d.bottom = (LONG)y + h;
        recordBlit(3, src, d, srcRect, trans, 0xffffffffu);
    }
    return g_origBltFast(self, x, y, src, srcRect, trans);
}

void hookBackBuffer(void* graphics) {
    IDirectDrawSurface7* back = *reinterpret_cast<IDirectDrawSurface7**>(
        static_cast<uint8_t*>(graphics) + OFF_BACK);
    if (!back || back == g_back) return;
    g_back = back;
    if (g_origBlt) return;   // the vtable is shared by every surface; hook once
    void** vtable = *reinterpret_cast<void***>(back);
    if (!hook_create(vtable[5], reinterpret_cast<void*>(&HookedBlt), reinterpret_cast<void**>(&g_origBlt)))
        Logger::warn("[OracleScreen] Blt hook failed; blits unrecorded");
    if (!hook_create(vtable[7], reinterpret_cast<void*>(&HookedBltFast), reinterpret_cast<void**>(&g_origBltFast)))
        Logger::warn("[OracleScreen] BltFast hook failed");
    Logger::info("[OracleScreen] back buffer blits hooked");
}

}  // namespace

namespace OracleScreen {

void onDrawPrimitive(IDirect3DDevice7* device, DWORD type, DWORD fvf,
                     const void* vertices, DWORD vertCount) {
    if (!g_armed || !g_draws || !device) return;

    DrawRec r;
    memset(&r, 0, sizeof(r));
    r.frame = g_frame;
    r.type  = type;
    r.fvf   = fvf;
    r.mode  = (uint32_t)g_mode;

    IDirectDrawSurface7* s0 = nullptr;
    IDirectDrawSurface7* s1 = nullptr;
    if (SUCCEEDED(device->GetTexture(0, &s0)) && s0) { r.tex0 = idForSurface(s0); s0->Release(); }
    if (SUCCEEDED(device->GetTexture(1, &s1)) && s1) { r.tex1 = idForSurface(s1); s1->Release(); }
    DWORD v = 0;
    if (SUCCEEDED(device->GetRenderState(D3DRENDERSTATE_SRCBLEND, &v)))  r.src = v;
    if (SUCCEEDED(device->GetRenderState(D3DRENDERSTATE_DESTBLEND, &v))) r.dst = v;

    size_t posBytes, diffuseAt, texAt;
    const size_t stride = fvfStride(fvf, &posBytes, &diffuseAt, &texAt);
    const unsigned n = vertCount < 4 ? vertCount : 4;
    r.nverts = vertCount;
    const uint8_t* p = static_cast<const uint8_t*>(vertices);
    for (unsigned i = 0; i < n && p; i++, p += stride) {
        const float* xy = reinterpret_cast<const float*>(p);
        r.v[i].x = xy[0];
        r.v[i].y = xy[1];
        if (diffuseAt != (size_t)-1) r.v[i].color = *reinterpret_cast<const uint32_t*>(p + diffuseAt);
        if (texAt != (size_t)-1) {
            const float* uv = reinterpret_cast<const float*>(p + texAt);
            r.v[i].u = uv[0];
            r.v[i].v = uv[1];
        }
    }

    EnterCriticalSection(&g_lock);
    if (g_draws) {
        fwrite(&r, sizeof(r), 1, g_draws);
        g_drawCount++;
    }
    LeaveCriticalSection(&g_lock);
}

}  // namespace OracleScreen

namespace {

// ---- pixels -------------------------------------------------------------------

void dumpBackBuffer(void* graphics) {
    IDirectDrawSurface7* back = *reinterpret_cast<IDirectDrawSurface7**>(
        static_cast<uint8_t*>(graphics) + OFF_BACK);
    if (!back || !g_pixels) return;

    DDSURFACEDESC2 desc;
    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    HRESULT hr = back->Lock(nullptr, &desc, DDLOCK_WAIT | DDLOCK_READONLY, nullptr);
    if (FAILED(hr)) {
        static bool said = false;
        if (!said) { said = true; Logger::warn("[OracleScreen] back buffer Lock failed; no pixels"); }
        return;
    }
    const DWORD bpp = desc.ddpfPixelFormat.dwRGBBitCount;
    const DWORD bytes = bpp / 8;
    if (!g_pixelHeader) {
        g_pixelHeader = true;
        fprintf(g_frames, "# pixel_format bpp=%lu w=%lu h=%lu rmask=%08lx gmask=%08lx bmask=%08lx\n",
                (unsigned long)bpp, (unsigned long)desc.dwWidth, (unsigned long)desc.dwHeight,
                (unsigned long)desc.ddpfPixelFormat.dwRBitMask,
                (unsigned long)desc.ddpfPixelFormat.dwGBitMask,
                (unsigned long)desc.ddpfPixelFormat.dwBBitMask);
    }
    const uint8_t* src = static_cast<const uint8_t*>(desc.lpSurface);
    for (DWORD y = 0; y < desc.dwHeight; y++)
        fwrite(src + (size_t)y * desc.lPitch, bytes, desc.dwWidth, g_pixels);
    back->Unlock(nullptr);
    g_pixelIndex++;
}

// ---- the script's actions ------------------------------------------------------

int djButtonFor(int btn) {
    switch (btn) {
        case OSC_BTN_START1:  return (int)DJButton::P1_START;
        case OSC_BTN_START2:  return (int)DJButton::P2_START;
        case OSC_BTN_FX1:     return (int)DJButton::EFFECTOR_1;
        case OSC_BTN_FX2:     return (int)DJButton::EFFECTOR_2;
        case OSC_BTN_FX3:     return (int)DJButton::EFFECTOR_3;
        case OSC_BTN_FX4:     return (int)DJButton::EFFECTOR_4;
        case OSC_BTN_SERVICE: return (int)DJButton::SERVICE;
        case OSC_BTN_TEST:    return (int)DJButton::TEST;
        case OSC_BTN_P1K1:    return (int)DJButton::P1_1;
        case OSC_BTN_P1K2:    return (int)DJButton::P1_2;
        case OSC_BTN_P1K3:    return (int)DJButton::P1_3;
        case OSC_BTN_P1K4:    return (int)DJButton::P1_4;
        case OSC_BTN_P1K5:    return (int)DJButton::P1_5;
        case OSC_BTN_P1PEDAL: return (int)DJButton::P1_PEDAL;
        case OSC_BTN_P2K1:    return (int)DJButton::P2_1;
        case OSC_BTN_P2K2:    return (int)DJButton::P2_2;
        case OSC_BTN_P2K3:    return (int)DJButton::P2_3;
        case OSC_BTN_P2K4:    return (int)DJButton::P2_4;
        case OSC_BTN_P2K5:    return (int)DJButton::P2_5;
        case OSC_BTN_P2PEDAL: return (int)DJButton::P2_PEDAL;
        default:              return -1;
    }
}

void scriptLine(const char* what) {
    if (g_frames) fprintf(g_frames, "I %lu %s\n", g_frame, what);
}

void cbButton(void*, int btn, int down) {
    char buf[64];
    _snprintf(buf, sizeof(buf), "%s %s", down ? "down" : "up", osc_button_name(btn));
    buf[sizeof(buf) - 1] = 0;
    scriptLine(buf);
    EZ2DJIO::scriptButton(djButtonFor(btn), down != 0);
}

void cbCoin(void*) {
    scriptLine("coin");
    EZ2DJIO::scriptCoin();
}

void cbTurntable(void*, int side, int units) {
    char buf[64];
    _snprintf(buf, sizeof(buf), "tt %s %d", side ? "p2" : "p1", units);
    buf[sizeof(buf) - 1] = 0;
    scriptLine(buf);
    EZ2DJIO::scriptTurntable(side, units);
}

void cbQuit(void*) {
    scriptLine("quit");
    g_quitting = true;
}

void cbLog(void*, const char* msg) {
    Logger::info(std::string("[OracleScreen] script: ") + msg);
}

const osc_callbacks g_cb = { nullptr, cbButton, cbCoin, cbTurntable, cbQuit, cbLog };

// ---- hooks ----------------------------------------------------------------------

void onScreen(unsigned vft, int entering, int depth) {
    if (!g_armed) return;
    EnterCriticalSection(&g_lock);
    if (entering) {
        g_screenSeq++;
        g_frameInScr = 0;
    }
    if (g_frames)
        fprintf(g_frames, "S %lu %s 0x%08X %s %lu %d\n", g_frame,
                entering ? "enter" : "exit", vft, canonicalName(vft), g_screenSeq, depth);
    LeaveCriticalSection(&g_lock);
    if (entering) g_chartRaised = false;
    if (entering && g_script) {
        osc_screen(g_script, canonicalName(vft));
        g_timeKeyed = false;          // frames, until the chart starts
        g_screenEnterMs = timeGetTime();
        g_scriptFrames = 0;
    }
}

int __attribute__((thiscall)) HookedPresent(void* self) {
    if (g_armed) {
        hookBackBuffer(self);
        EnterCriticalSection(&g_lock);
        long pix = -1;
        if (g_pixelsEvery > 0 && (g_frameInScr % (unsigned long)g_pixelsEvery) == 0) {
            pix = g_pixelIndex;
            dumpBackBuffer(self);
            if (pix == g_pixelIndex) pix = -1;   // the lock failed
        }
        if (g_frames)
            fprintf(g_frames, "F %lu %lu 0x%08X %lu %lu %lu %lu %ld\n",
                    g_frame, g_screenSeq, ScreenTrace::currentVft(), g_frameInScr,
                    (unsigned long)(timeGetTime() - g_t0),
                    g_drawFirst, g_drawCount - g_drawFirst, pix);
        g_frame++;
        g_frameInScr++;
        g_drawFirst = g_drawCount;
        LeaveCriticalSection(&g_lock);
    }

    const int rc = g_origPresent(self);

    if (g_armed) {
        paceFrame();
        if (g_script && !osc_done(g_script)) {
            if (g_timeKeyed) {
                const unsigned long due =
                    (unsigned long)((timeGetTime() - g_screenEnterMs) * 60ull / 1000ull);
                if (g_scriptFrames == 0) { osc_frame(g_script, &g_cb); g_scriptFrames = 1; }
                while (g_scriptFrames < due && !osc_done(g_script)) {
                    osc_frame(g_script, &g_cb);
                    g_scriptFrames++;
                }
            } else {
                osc_frame(g_script, &g_cb);
                g_scriptFrames++;
            }
        }
        if (!g_quitting && g_maxFrames && g_frame >= g_maxFrames) {
            Logger::warn("[OracleScreen] frame cap reached; stopping");
            g_quitting = true;
        }
        if (g_quitting) {
            finish(g_frame >= g_maxFrames ? "frame-cap" : "script-quit");
            ExitProcess(0);
        }
    }
    return rc;
}

int __attribute__((thiscall)) HookedLoadTexture(void* self, char* name, void** out, char* key) {
    const int rc = g_origLoadTexture(self, name, out, key);
    if (g_armed && out && *out)
        labelSurface(*static_cast<void**>(*out), name, key, rc ? "file" : "file-failed");
    return rc;
}

int __attribute__((thiscall)) HookedFindOrCreate(void* self, char* name, void** out, char* key, int flag) {
    const int rc = g_origFindOrCreate(self, name, out, key, flag);
    if (g_armed && out && *out)
        labelSurface(*static_cast<void**>(*out), name, key, "created");
    return rc;
}

// THE CHART'S ZERO. KSongPlayerBase::start @0x414630 is what the main game
// calls when READY is over and the song's clock begins; raised once per
// play screen as the pseudo-screen "chart", so a script's presses count
// from the note clock itself and the recorder's frames re-base there too.
// From here the script advances by elapsed time (the play screen is keyed
// on the clock, not on presents).
void __attribute__((thiscall)) HookedSongStart(void* self) {
    g_origSongStart(self);
    if (!g_armed || g_chartRaised) return;
    if (strcmp(canonicalName(ScreenTrace::currentVft()), "play") != 0) return;
    g_chartRaised = true;
    EnterCriticalSection(&g_lock);
    g_screenSeq++;
    g_frameInScr = 0;
    if (g_frames)
        fprintf(g_frames, "S %lu enter 0x00000000 chart %lu 1\n", g_frame, g_screenSeq);
    LeaveCriticalSection(&g_lock);
    if (g_script) {
        osc_screen(g_script, "chart");
        g_timeKeyed = true;
        g_screenEnterMs = timeGetTime();
        g_scriptFrames = 0;
    }
}

void __attribute__((thiscall)) HookedStageMode(void* self, int mode) {
    g_mode = mode;
    g_origStageMode(self, mode);
}

bool openOut(const std::string& dir) {
    CreateDirectoryA(dir.c_str(), nullptr);
    const std::string base = dir + (dir.empty() || dir[dir.size() - 1] == '\\' ? "" : "\\");
    g_frames   = fopen((base + "frames.txt").c_str(), "wb");
    g_draws    = fopen((base + "draws.bin").c_str(), "wb");
    g_textures = fopen((base + "textures.txt").c_str(), "wb");
    g_pixels   = g_pixelsEvery > 0 ? fopen((base + "pixels.raw").c_str(), "wb") : nullptr;
    if (!g_frames || !g_draws || !g_textures || (g_pixelsEvery > 0 && !g_pixels)) {
        closeAll();
        return false;
    }
    setvbuf(g_frames, g_framesBuf, _IOFBF, sizeof(g_framesBuf));
    setvbuf(g_draws,  g_drawsBuf,  _IOFBF, sizeof(g_drawsBuf));
    if (g_pixels) setvbuf(g_pixels, g_pixelsBuf, _IOFBF, sizeof(g_pixelsBuf));
    fprintf(g_frames, "# ez2oracle frames v1\n# side original\n# draw_record 116\n");
    return true;
}

}  // namespace

namespace OracleScreen {

void install(SettingsManager* settings, const std::string& gameId) {
    if (!settings || !settings->gameSettings().value("oracle_screen", false)) {
        return;
    }
    if (gameId != "ez2ac_fn_ex") {
        Logger::warn("[OracleScreen] no offsets for '" + gameId + "', disabled");
        return;
    }
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!g_base) return;

    const std::string out    = settings->gameSettings().value("oracle_screen_out", std::string());
    const std::string script = settings->gameSettings().value("oracle_screen_script", std::string());
    g_pixelsEvery = settings->gameSettings().value("oracle_screen_pixels", 1);
    g_fps         = settings->gameSettings().value("oracle_screen_fps", 60);
    {
        LARGE_INTEGER f;
        if (QueryPerformanceFrequency(&f)) g_qpcFreq = f.QuadPart;
    }
    g_maxFrames   = (unsigned long)settings->gameSettings().value("oracle_screen_max_frames", 36000);
    if (out.empty()) {
        Logger::error("[OracleScreen] oracle_screen_out not set");
        return;
    }

    InitializeCriticalSection(&g_lock);
    if (!openOut(out)) {
        Logger::error("[OracleScreen] cannot open output in " + out);
        return;
    }

    if (!script.empty()) {
        char err[256] = "";
        g_script = osc_load(script.c_str(), "orig", err, sizeof(err));
        if (!g_script) {
            Logger::error(std::string("[OracleScreen] script: ") + err);
            closeAll();
            return;
        }
        EZ2DJIO::scriptEnable(true);
        fprintf(g_frames, "# script %s\n", script.c_str());
    }

    bool ok = true;
    ok = hook_create(reinterpret_cast<void*>(g_base + RVA_PRESENT),
                     reinterpret_cast<void*>(&HookedPresent),
                     reinterpret_cast<void**>(&g_origPresent)) && ok;
    if (!ok) {
        Logger::error("[OracleScreen] hook on the present failed");
        closeAll();
        return;
    }
    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_LOADTEXTURE),
                     reinterpret_cast<void*>(&HookedLoadTexture),
                     reinterpret_cast<void**>(&g_origLoadTexture)))
        Logger::warn("[OracleScreen] loadTexture hook failed; textures unnamed");
    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_FINDORCREATE),
                     reinterpret_cast<void*>(&HookedFindOrCreate),
                     reinterpret_cast<void**>(&g_origFindOrCreate)))
        Logger::warn("[OracleScreen] findOrCreateTexture hook failed");
    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_SONGSTART),
                     reinterpret_cast<void*>(&HookedSongStart),
                     reinterpret_cast<void**>(&g_origSongStart)))
        Logger::warn("[OracleScreen] song-start hook failed; no chart pseudo-screen");
    if (!hook_create(reinterpret_cast<void*>(g_base + RVA_STAGEMODE),
                     reinterpret_cast<void*>(&HookedStageMode),
                     reinterpret_cast<void**>(&g_origStageMode)))
        Logger::warn("[OracleScreen] stage-mode hook failed; modes unknown");

    ScreenTrace::setObserver(onScreen);
    g_t0 = timeGetTime();
    g_armed = true;
    Logger::info("[OracleScreen] armed -> " + out +
                 (g_script ? " (scripted)" : " (recording only)"));
}

void shutdown() {
    if (g_script) { osc_free(g_script); g_script = nullptr; }
    finish("detach");
}

}  // namespace OracleScreen
