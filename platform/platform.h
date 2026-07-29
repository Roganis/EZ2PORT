#ifndef EZ2_PLATFORM_H
#define EZ2_PLATFORM_H

/* The porting seam.
 *
 * Everything the game needs from the machine, expressed without Win32, COM or
 * DirectX. Two implementations are planned:
 *
 *   platform/win32/  - DDraw7 + DSound + DInput, i.e. what the original does.
 *                      Kept as the reference so the port can be diffed against
 *                      the original binary running under Wine.
 *   platform/sdl/    - the portable one.
 *
 * The engine classes that sit on top of this are KGraphics, EzSubsystem and
 * Obj40C180's input half; see docs/PORTING.md section 3 for why those are the
 * right seams and nothing below them leaks into game code.
 *
 * NOTHING HERE IS IMPLEMENTED YET. This file exists so the shape is agreed
 * before code is written against it.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EzTexture EzTexture;
typedef struct EzSound   EzSound;

/* ---- lifecycle ---------------------------------------------------------- */
int  ezPlatformInit(int width, int height, int fullscreen);
void ezPlatformShutdown(void);
/* Pump the OS event queue. Returns 0 when the app has been asked to quit -
 * this replaces KEngineApp::pumpMessages @0x4011a0. */
int  ezPlatformPump(void);

/* ---- time --------------------------------------------------------------- */
/* Milliseconds since start. Replaces timeGetTime, which the original calls
 * both through the IAT and through a 5-byte thunk (see CLAUDE.md). */
unsigned int ezTimeMs(void);
void         ezSleepMs(unsigned int ms);

/* ---- graphics ----------------------------------------------------------- */
/* The original's model is a back buffer that is filled and then presented, plus
 * textured quads with one blend mode set at a time (KGraphics::setBlend takes a
 * D3DBLEND src/dst pair - see include/icom.h for the D3D7 slot evidence). */
void ezBeginFrame(void);
void ezEndFrame(void);
void ezPresent(void);

EzTexture *ezTextureLoad(const char *path);
void       ezTextureFree(EzTexture *t);
void       ezTextureSize(EzTexture *t, int *w, int *h);

void ezSetBlend(int srcFactor, int dstFactor);
void ezDrawQuad(EzTexture *t, float x, float y, float w, float h,
                unsigned int argb);
/* Solid colour fill - what KGraphics::m40a6a0 @0x40a6a0 does with a
 * DDBLT_COLORFILL blit (decoded in wip/kgraphics-colorfill.cpp). */
void ezFillRect(int x, int y, int w, int h, unsigned int argb);

/* ---- audio -------------------------------------------------------------- */
EzSound *ezSoundLoad(const char *path);
void     ezSoundFree(EzSound *s);
void     ezSoundPlay(EzSound *s, int loop);
void     ezSoundStop(EzSound *s);
/* The original works in DirectSound units: volume is hundredths of a dB in
 * [-10000, 0] and pan the same range. Keep that so game code is unchanged. */
void     ezSoundVolume(EzSound *s, int dsVolume);
void     ezSoundPan(EzSound *s, int dsPan);
int      ezSoundPlaying(EzSound *s);

/* ---- input -------------------------------------------------------------- */
/* The engine polls; it does not take events. Obj40C180 keeps a 128-entry table
 * and a four-state press tracker per entry (see include/bigbase.h). */
void ezInputPoll(void);
int  ezInputDown(int channel);

/* ---- cabinet I/O -------------------------------------------------------- */
/* Ports 0x100..0x105 in the original, and ALREADY gated on the flag at
 * 0x4200f4 - so a port can simply report "no board" and the existing code path
 * handles it. Lamps become no-ops or a debug overlay. */
int  ezCabinetPresent(void);
int  ezCabinetRead(int port);
void ezCabinetWrite(int port, int value);

/* ---- files -------------------------------------------------------------- */
/* Case-insensitive, backslash-tolerant resolution over the asset tree: the
 * game hard-codes paths like "system\\TestMode\\Grid.bmp". */
int  ezPathResolve(const char *gamePath, char *out, int outSize);

#ifdef __cplusplus
}
#endif

#endif /* EZ2_PLATFORM_H */
