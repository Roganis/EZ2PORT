/* The port's half of the screen oracle - see ezoracle.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * The files and their formats are the DLL's, to the byte where it matters:
 * frames.txt with F/S/I lines, draws.bin of 116-byte records, textures.txt
 * of `id name`, pixels.raw of packed frames. The one difference is declared
 * in the header lines - the port's pixels are RGBA top-down as GL hands
 * them back, the original's are whatever its back buffer holds - and
 * compare.py reads both headers. */
#include "ezoracle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../platform.h"
#include "ezinput.h"
#include "../../ez2/oscript.h"

/* ezpad.c: move a turntable by `units`, as a real encoder would. */
void ez2_pad_script_move(int tt, int units, unsigned int now);

static int      g_state = -1;      /* -1 unseen, 0 off, 1 on */
static FILE    *g_frames, *g_draws, *g_textures, *g_pixels;
static unsigned g_frame, g_screen_seq, g_frame_in_screen;
static unsigned g_draw_count, g_draw_first;
static long     g_pixel_index;
static int      g_pixels_every = 1;
static unsigned g_max_frames = 36000;
static int      g_pixel_header;
static int      g_quit;
static Uint64   g_t0;
static osc     *g_script;
static int      g_coin_up_due;     /* release the coin channel next frame */
static Uint64   g_next_frame_ns;   /* the pacer's next frame boundary */
/* the play screen is keyed on time (see the DLL's note): while it runs
 * the script advances by elapsed 60 Hz frames, not by presents */
static int      g_time_keyed;
static Uint64   g_screen_enter_ms;
static unsigned g_script_frames;

/* THE PACER. The play loop is deliberately unpaced (play.c) and leans on
 * vsync; the offscreen driver has none, so headless it spun at ~500 fps
 * while the chart ran on the wall clock, and every frame-stamped press
 * came eight times too early. A recording holds the cabinet's 60 the same
 * way the DLL's present hook does on the original: sleep to within a
 * millisecond of the boundary, then spin. */
static void pace(void)
{
    const Uint64 budget = 1000000000ull / 60;
    Uint64 now = SDL_GetTicksNS();
    static int free_run = -1;       /* a test whose script has no play screen */

    if (free_run < 0)
        free_run = getenv("EZ2_ORACLE_UNPACED") != 0;
    if (free_run)
        return;

    if (g_next_frame_ns == 0 || now > g_next_frame_ns + budget * 4)
        g_next_frame_ns = now;
    g_next_frame_ns += budget;
    for (;;) {
        now = SDL_GetTicksNS();
        if (now >= g_next_frame_ns)
            break;
        if (g_next_frame_ns - now > 2000000ull)
            SDL_DelayNS(1000000ull);
    }
}

/* the current pass's records, written out at the present */
static unsigned char *g_pass;
static unsigned       g_pass_n, g_pass_cap;

typedef struct { char name[192]; unsigned id; } texname;
static texname *g_tex;
static int      g_ntex, g_texcap;

static void closeall(void)
{
    if (g_frames)   { fclose(g_frames);   g_frames = 0; }
    if (g_draws)    { fclose(g_draws);    g_draws = 0; }
    if (g_textures) { fclose(g_textures); g_textures = 0; }
    if (g_pixels)   { fclose(g_pixels);   g_pixels = 0; }
}

static void finish(const char *why)
{
    if (g_state != 1)
        return;
    g_state = 0;
    if (g_frames)
        fprintf(g_frames, "# ended %s frames=%u draws=%u pixels=%ld\n",
                why, g_frame, g_draw_count, g_pixel_index);
    closeall();
    if (g_script) { osc_free(g_script); g_script = 0; }
    fprintf(stderr, "oracle: closed (%s)\n", why);
}

static int init(void)
{
    const char *out, *script, *v;
    char path[1200];

    if (g_state >= 0)
        return g_state;
    out = getenv("EZ2_ORACLE_OUT");
    script = getenv("EZ2_ORACLE_SCRIPT");
    v = getenv("EZ2_ORACLE_MAX_FRAMES");
    if (v) g_max_frames = (unsigned)atoi(v);
    if (!out || !out[0]) {
        /* A SCRIPT WITHOUT A RECORDING: the script drives the session and
         * nothing is written. That run is not faithful (ez2_faithful keys
         * on EZ2_ORACLE_OUT), so it can drive what a theme or a scene
         * draws - a scripted walk through the menus of a themed port. */
        if (script && script[0]) {
            char err[256] = "";
            g_script = osc_load(script, "port", err, sizeof err);
            if (!g_script) {
                fprintf(stderr, "oracle: script: %s\n", err);
                g_state = 0;
                return 0;
            }
            g_t0 = SDL_GetTicks();
            g_state = 1;
            fprintf(stderr, "oracle: scripted by %s, nothing recorded\n", script);
            return 1;
        }
        g_state = 0;
        return 0;
    }
    v = getenv("EZ2_ORACLE_PIXELS");
    if (v) g_pixels_every = atoi(v);

    SDL_CreateDirectory(out);
    snprintf(path, sizeof path, "%s/frames.txt", out);   g_frames = fopen(path, "wb");
    snprintf(path, sizeof path, "%s/draws.bin", out);    g_draws = fopen(path, "wb");
    snprintf(path, sizeof path, "%s/textures.txt", out); g_textures = fopen(path, "wb");
    if (g_pixels_every > 0) {
        snprintf(path, sizeof path, "%s/pixels.raw", out);
        g_pixels = fopen(path, "wb");
    }
    if (!g_frames || !g_draws || !g_textures || (g_pixels_every > 0 && !g_pixels)) {
        fprintf(stderr, "oracle: cannot open output in %s\n", out);
        closeall();
        g_state = 0;
        return 0;
    }
    setvbuf(g_draws, 0, _IOFBF, 4 << 20);
    if (g_pixels) setvbuf(g_pixels, 0, _IOFBF, 8 << 20);
    fprintf(g_frames, "# ez2oracle frames v1\n# side port\n# draw_record 116\n");

    if (script && script[0]) {
        char err[256] = "";
        g_script = osc_load(script, "port", err, sizeof err);
        if (!g_script) {
            fprintf(stderr, "oracle: script: %s\n", err);
            closeall();
            g_state = 0;
            return 0;
        }
        fprintf(g_frames, "# script %s\n", script);
    }
    g_t0 = SDL_GetTicks();
    g_state = 1;
    fprintf(stderr, "oracle: armed -> %s%s\n", out, g_script ? " (scripted)" : "");
    return 1;
}

int ez2_oracle_on(void)
{
    return init();
}

static unsigned tex_id(const char *name)
{
    int i;

    if (!name || !name[0])
        return 0;
    for (i = 0; i < g_ntex; i++)
        if (strcmp(g_tex[i].name, name) == 0)
            return g_tex[i].id;
    if (g_ntex == g_texcap) {
        int n = g_texcap ? g_texcap * 2 : 256;
        texname *p = (texname *)realloc(g_tex, (size_t)n * sizeof *p);
        if (!p)
            return 0;
        g_tex = p;
        g_texcap = n;
    }
    SDL_strlcpy(g_tex[g_ntex].name, name, sizeof g_tex[g_ntex].name);
    g_tex[g_ntex].id = (unsigned)g_ntex + 1;
    if (g_textures)
        fprintf(g_textures, "%u\t%s\t-\tfile\t%p\n", g_tex[g_ntex].id, name, (void *)0);
    return g_tex[g_ntex++].id;
}

/* The DLL's DrawRec, written field by field so the layout is the wire's and
 * not the compiler's. */
static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static void putf(unsigned char *p, float f)
{
    unsigned v;
    memcpy(&v, &f, 4);
    put32(p, v);
}

void ez2_oracle_draw(int type, const char *tex0, const char *tex1, int mode,
                     int src, int dst, const float *xy8, const float *uv8,
                     const unsigned int *argb4, int nverts)
{
    unsigned char rec[116];
    int i;

    if (init() != 1 || !g_draws)
        return;
    memset(rec, 0, sizeof rec);
    put32(rec + 0,  g_frame);
    put32(rec + 4,  (unsigned)type);
    put32(rec + 8,  0x1c4);
    put32(rec + 12, tex_id(tex0));
    put32(rec + 16, tex_id(tex1));
    put32(rec + 20, (unsigned)mode);
    put32(rec + 24, (unsigned)src);
    put32(rec + 28, (unsigned)dst);
    put32(rec + 32, (unsigned)nverts);
    for (i = 0; i < 4 && i < nverts; i++) {
        unsigned char *v = rec + 36 + i * 20;
        putf(v + 0,  xy8 ? xy8[i * 2] : 0.0f);
        putf(v + 4,  xy8 ? xy8[i * 2 + 1] : 0.0f);
        putf(v + 8,  uv8 ? uv8[i * 2] : 0.0f);
        putf(v + 12, uv8 ? uv8[i * 2 + 1] : 0.0f);
        put32(v + 16, argb4 ? argb4[i] : 0);
    }
    if (g_pass_n == g_pass_cap) {
        unsigned n = g_pass_cap ? g_pass_cap * 2 : 1024;
        unsigned char *p = (unsigned char *)realloc(g_pass, (size_t)n * sizeof rec);
        if (!p)
            return;
        g_pass = p;
        g_pass_cap = n;
    }
    memcpy(g_pass + (size_t)g_pass_n * sizeof rec, rec, sizeof rec);
    g_pass_n++;
}

void ez2_oracle_begin(void)
{
    g_pass_n = 0;              /* whatever the last pass drew was never shown */
}

int ez2_oracle_wants_pixels(void)
{
    if (init() != 1 || !g_pixels || g_pixels_every <= 0)
        return 0;
    return (g_frame_in_screen % (unsigned)g_pixels_every) == 0;
}

/* ---- the script's actions ---------------------------------------------- */

static int channel_for(int btn)
{
    switch (btn) {
    case OSC_BTN_START1:  return EZ_IN_START;
    case OSC_BTN_START2:  return EZ_IN_P2_START;
    case OSC_BTN_FX1:     return EZ_IN_EFFECT1;
    case OSC_BTN_FX2:     return EZ_IN_EFFECT2;
    case OSC_BTN_FX3:     return EZ_IN_EFFECT3;
    case OSC_BTN_FX4:     return EZ_IN_EFFECT4;
    case OSC_BTN_SERVICE: return EZ_IN_SERVICE;
    case OSC_BTN_TEST:    return EZ_IN_TEST;
    case OSC_BTN_P1K1:    return EZ_IN_KEY1;
    case OSC_BTN_P1K2:    return EZ_IN_KEY2;
    case OSC_BTN_P1K3:    return EZ_IN_KEY3;
    case OSC_BTN_P1K4:    return EZ_IN_KEY4;
    case OSC_BTN_P1K5:    return EZ_IN_KEY5;
    case OSC_BTN_P1PEDAL: return EZ_IN_PEDAL;
    case OSC_BTN_P2K1:    return EZ_IN_P2_KEY1;
    case OSC_BTN_P2K2:    return EZ_IN_P2_KEY2;
    case OSC_BTN_P2K3:    return EZ_IN_P2_KEY3;
    case OSC_BTN_P2K4:    return EZ_IN_P2_KEY4;
    case OSC_BTN_P2K5:    return EZ_IN_P2_KEY5;
    case OSC_BTN_P2PEDAL: return EZ_IN_P2_PEDAL;
    default:              return -1;
    }
}

static void script_line(const char *what)
{
    if (g_frames)
        fprintf(g_frames, "I %u %s\n", g_frame, what);
}

/* The time a delivered action is stamped with. On the clock-keyed chart
 * that is the action's INTENDED time - the screen's entry plus its script
 * frame at 60 Hz - not the moment of delivery: a present that stalls
 * (the GPU is shared) delivers late, and a press stamped late is judged
 * late, which is the delivery's fault and not the port's. */
static unsigned int action_time(void)
{
    /* +1: an action delivered after frame f's present is what frame f+1
     * samples, on the original too; stamped at f the port read it a frame
     * early (-17 ms on average against the notes). */
    if (g_time_keyed)
        return (unsigned int)(g_screen_enter_ms + (Uint64)(g_script_frames + 1) * 1000 / 60);
    return ezTimeMs();
}

static void cb_button(void *u, int btn, int down)
{
    char buf[64];
    (void)u;
    snprintf(buf, sizeof buf, "%s %s", down ? "down" : "up", osc_button_name(btn));
    script_line(buf);
    ez2_input_channel(channel_for(btn), down, action_time());
}

static void cb_coin(void *u)
{
    (void)u;
    script_line("coin");
    ez2_input_channel(EZ_IN_COIN, 1, ezTimeMs());
    g_coin_up_due = 1;
}

static void cb_turntable(void *u, int side, int units)
{
    char buf[64];
    (void)u;
    snprintf(buf, sizeof buf, "tt %s %d", side ? "p2" : "p1", units);
    script_line(buf);
    ez2_pad_script_move(side ? EZ_TT_P2 : EZ_TT_P1, units, ezTimeMs());
}

static void cb_quit(void *u)
{
    (void)u;
    script_line("quit");
    g_quit = 1;
}

static void cb_log(void *u, const char *msg)
{
    (void)u;
    fprintf(stderr, "oracle: script: %s\n", msg);
}

static const osc_callbacks g_cb = { 0, cb_button, cb_coin, cb_turntable, cb_quit, cb_log };

/* ---- per frame ---------------------------------------------------------- */

void ez2_oracle_frame(const unsigned char *rgba, int w, int h)
{
    long pix = -1;

    if (init() != 1)
        return;
    if (g_draws && g_pass_n) {
        fwrite(g_pass, 116, g_pass_n, g_draws);
        g_draw_count += g_pass_n;
        g_pass_n = 0;
    }
    if (rgba && g_pixels && ez2_oracle_wants_pixels()) {
        if (!g_pixel_header) {
            g_pixel_header = 1;
            fprintf(g_frames, "# pixel_format bpp=32 w=%d h=%d rmask=000000ff gmask=0000ff00 bmask=00ff0000\n", w, h);
        }
        fwrite(rgba, 4, (size_t)w * (size_t)h, g_pixels);
        pix = g_pixel_index++;
    }
    if (g_frames)
        fprintf(g_frames, "F %u %u 0x00000000 %u %lu %u %u %ld\n",
                g_frame, g_screen_seq, g_frame_in_screen,
                (unsigned long)(SDL_GetTicks() - g_t0),
                g_draw_first, g_draw_count - g_draw_first, pix);
    g_frame++;
    g_frame_in_screen++;
    g_draw_first = g_draw_count;
    pace();

    if (g_coin_up_due) {
        g_coin_up_due = 0;
        ez2_input_channel(EZ_IN_COIN, 0, ezTimeMs());
    }
    if (g_script && !osc_done(g_script)) {
        if (g_time_keyed) {
            unsigned due = (unsigned)((SDL_GetTicks() - g_screen_enter_ms) * 60 / 1000);
            if (g_script_frames == 0) { osc_frame(g_script, &g_cb); g_script_frames = 1; }
            while (g_script_frames < due && !osc_done(g_script)) {
                osc_frame(g_script, &g_cb);
                g_script_frames++;
            }
        } else {
            osc_frame(g_script, &g_cb);
            g_script_frames++;
        }
    }
    if (!g_quit && g_max_frames && g_frame >= g_max_frames) {
        fprintf(stderr, "oracle: frame cap reached; stopping\n");
        g_quit = 2;
    }
    if (g_quit)
        finish(g_quit == 2 ? "frame-cap" : "script-quit");
}

int ez2_oracle_quit_requested(void)
{
    return g_quit != 0;
}

/* The screens call this (platform.h) with their own name; the canonical
 * names are the port's already. */
/* THE RECORDING'S MARK AND THE SCRIPT'S CLOCK ARE NOT THE SAME INSTANT, and
 * on the chart they must not be. The mark is what pairs the two recordings
 * frame by frame, and it is deliberately raised one frame BEFORE the port's
 * song clock starts, because the original's recorder hooks the song's start
 * call while its audio clock only begins some 12 ms later - without that
 * shift every note sat 3-5 px ahead of the original's in the comparison.
 *
 * The script's chart clock is the zero every generated press is stamped
 * from, and that has to be the SONG's zero. Sharing one call made every
 * scripted press land a frame early: the port judged them 17.2 ms before
 * their notes on average (its own log, and 16.8 on Ruby) against a 22 ms
 * KOOL window, which is what turned 23 of 110 KOOLs into COOLs while the
 * original hit 106 of 110 with no COOL at all. One knob, two purposes.
 *
 * So `ezOracleMark` writes the recording's S line only, and the ordinary
 * call still does both for every other screen. */
static int g_mark_only, g_script_only;

void ezOracleMark(const char *name)
{
    g_mark_only = 1;
    ezOracleScreen(name);
    g_mark_only = 0;
}

/* And the other half: start the script's clock for a screen the recording
 * has already marked, without a second S line. */
void ezOracleScriptScreen(const char *name)
{
    g_script_only = 1;
    ezOracleScreen(name);
    g_script_only = 0;
}

void ezOracleScreen(const char *name)
{
    if (init() != 1 || !name)
        return;
    /* A clip is a helper the warning and the mode screens run INSIDE
     * themselves; the original has no screen for it, so its frames stay
     * with the screen that started it. */
    if (strcmp(name, "clip") == 0)
        return;
    /* the course wheel (RadioMix's channel select) is the song select's
     * own screen class in the original (0x48d3b8) */
    if (strcmp(name, "channel") == 0)
        name = "select";
    /* and the name entry is the original's ranking screen's keys-mode face
     * (RankingDirector under g_1b2f024 = 1 goes straight to the entry) */
    if (strcmp(name, "name") == 0)
        name = "ranking";
    if (!g_script_only) {
        g_screen_seq++;
        g_frame_in_screen = 0;
        if (g_frames)
            fprintf(g_frames, "S %u enter 0x00000000 %s %u 0\n",
                    g_frame, name, g_screen_seq);
    }
    if (g_script && !g_mark_only) {
        osc_screen(g_script, name);
        /* the pseudo-screen "chart" (play.c raises it when READY ends and
         * the song's clock starts) is keyed on the clock: from there the
         * script advances by elapsed time, everywhere else per frame */
        g_time_keyed = strcmp(name, "chart") == 0;
        g_screen_enter_ms = SDL_GetTicks();
        g_script_frames = 0;
    }
}
