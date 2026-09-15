/* The inspector overlay and the hot reload. See ezinspect.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 */
#include "../platform.h"
#include "ezinspect.h"
#include "../../ez2/scenetrace.h"
#include "../../ez2/theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CLIPS 64
#define INPUTS 8
#define MANIFESTS 32

typedef struct {
    void  *clip;
    char   path[160];
    char   file[1024];
    int    layers, frames, last_frame;
    float  dx, dy;
    long   mtime;
    int    reloaded;                    /* times reloaded, for the overlay */
} Clip;

static int   g_enabled, g_on;
static long  g_frame;
static Clip  g_clips[CLIPS];
static int   g_nclips;
static int   (*g_reload)(void *clip);
static struct { int channel, down; long frame; } g_inputs[INPUTS];
static int   g_ninputs;
static struct { char file[1024]; long mtime; int changed; } g_manifests[MANIFESTS];
static int   g_nmanifests;

/* Textures: a growing array, polled TEX_SLICE at a time round-robin so a
 * screen with two thousand of them costs a few stats a frame. */
typedef struct { void *tex; char path[160]; char file[1024]; long mtime; } Tex;
static Tex  *g_tex;
static int   g_ntex, g_texcap, g_texcursor, g_tex_reloaded;
static int   (*g_tex_reload)(void *tex);
#define TEX_SLICE 64

/* Sounds: a screen holds a handful, all polled every time. */
#define SOUNDS 64
static struct { void *snd; char path[160]; char file[1024]; long mtime; } g_snd[SOUNDS];
static int g_nsnd, g_snd_reloaded;
static int (*g_snd_reload)(void *snd);

static long mtime_of(const char *file)
{
    struct stat st;
    return stat(file, &st) == 0 ? (long)st.st_mtime : 0;
}

/* EZ2_INSPECT_TRACE=1: every watch taken and every change seen. */
static int tracing(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("EZ2_INSPECT_TRACE") != 0;
    return on;
}

void ezInspectEnable(int on) { g_enabled = on; }
void ezInspectToggle(void)   { if (g_enabled) g_on = !g_on; }
int  ezInspectOn(void)       { return g_on; }

void ezInspectSetReloader(int (*reload)(void *clip)) { g_reload = reload; }

void ezInspectClipOpen(void *clip, const char *game_path, const char *file,
                       int layers, int frames)
{
    Clip *c;
    if (!g_enabled || g_nclips >= CLIPS)
        return;
    c = &g_clips[g_nclips++];
    memset(c, 0, sizeof *c);
    c->clip = clip;
    snprintf(c->path, sizeof c->path, "%s", game_path ? game_path : "");
    snprintf(c->file, sizeof c->file, "%s", file ? file : "");
    c->layers = layers;
    c->frames = frames;
    c->last_frame = -1;
    c->mtime = mtime_of(c->file);
}

void ezInspectClipDraw(void *clip, int frame, float dx, float dy)
{
    int i;
    if (!g_enabled)
        return;
    for (i = 0; i < g_nclips; i++)
        if (g_clips[i].clip == clip) {
            g_clips[i].last_frame = frame;
            g_clips[i].dx = dx;
            g_clips[i].dy = dy;
            return;
        }
}

void ezInspectClipClose(void *clip)
{
    int i;
    if (!g_enabled)
        return;
    for (i = 0; i < g_nclips; i++)
        if (g_clips[i].clip == clip) {
            g_clips[i] = g_clips[--g_nclips];
            return;
        }
}

void ezInspectInput(int channel, int down)
{
    if (!g_enabled)
        return;
    if (g_ninputs < INPUTS) {
        g_inputs[g_ninputs].channel = channel;
        g_inputs[g_ninputs].down = down;
        g_inputs[g_ninputs].frame = g_frame;
        g_ninputs++;
    } else {
        memmove(g_inputs, g_inputs + 1, sizeof g_inputs - sizeof g_inputs[0]);
        g_inputs[INPUTS - 1].channel = channel;
        g_inputs[INPUTS - 1].down = down;
        g_inputs[INPUTS - 1].frame = g_frame;
    }
}

void ezInspectSetTextureReloader(int (*reload)(void *tex)) { g_tex_reload = reload; }

void ezInspectTextureOpen(void *tex, const char *game_path, const char *file)
{
    Tex *t;
    if (!g_enabled || !tex || !file || !file[0])
        return;
    if (g_ntex == g_texcap) {
        int cap = g_texcap ? g_texcap * 2 : 256;
        Tex *grown = (Tex *)realloc(g_tex, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        g_tex = grown;
        g_texcap = cap;
    }
    t = &g_tex[g_ntex++];
    t->tex = tex;
    snprintf(t->path, sizeof t->path, "%s", game_path ? game_path : "");
    snprintf(t->file, sizeof t->file, "%s", file);
    t->mtime = mtime_of(file);
    if (tracing())
        fprintf(stderr, "inspector: watching texture %s = %s (%ld)\n", t->path, t->file, t->mtime);
}

void ezInspectTextureClose(void *tex)
{
    int i;
    if (!g_enabled || !tex)
        return;
    for (i = 0; i < g_ntex; i++)
        if (g_tex[i].tex == tex) {
            g_tex[i] = g_tex[--g_ntex];
            if (g_texcursor > g_ntex)
                g_texcursor = 0;
            return;
        }
}

void ezInspectSetSoundReloader(int (*reload)(void *snd)) { g_snd_reload = reload; }

void ezInspectSoundOpen(void *snd, const char *game_path, const char *file)
{
    if (!g_enabled || !snd || !file || !file[0] || g_nsnd >= SOUNDS)
        return;
    g_snd[g_nsnd].snd = snd;
    snprintf(g_snd[g_nsnd].path, sizeof g_snd[0].path, "%s", game_path ? game_path : "");
    snprintf(g_snd[g_nsnd].file, sizeof g_snd[0].file, "%s", file);
    g_snd[g_nsnd].mtime = mtime_of(file);
    if (tracing())
        fprintf(stderr, "inspector: watching sound %s = %s\n", g_snd[g_nsnd].path, file);
    g_nsnd++;
}

void ezInspectSoundClose(void *snd)
{
    int i;
    if (!g_enabled || !snd)
        return;
    for (i = 0; i < g_nsnd; i++)
        if (g_snd[i].snd == snd) {
            g_snd[i] = g_snd[--g_nsnd];
            return;
        }
}

void ezInspectWatchManifest(const char *file)
{
    int i;
    if (!g_enabled || !file)
        return;
    for (i = 0; i < g_nmanifests; i++)
        if (strcmp(g_manifests[i].file, file) == 0) {
            g_manifests[i].mtime = mtime_of(file);
            g_manifests[i].changed = 0;
            return;
        }
    if (g_nmanifests < MANIFESTS) {
        snprintf(g_manifests[g_nmanifests].file, sizeof g_manifests[0].file, "%s", file);
        g_manifests[g_nmanifests].mtime = mtime_of(file);
        g_manifests[g_nmanifests].changed = 0;
        g_nmanifests++;
    }
}

/* Every 30 frames: stat what is watched, reload the clips whose file moved
 * on. A save is usually two writes (truncate, then the content), so a file
 * is reloaded only once its size and time have held for one poll. */
static void poll_files(void)
{
    static long last_poll;
    int i;

    if (g_frame - last_poll < 30)
        return;
    last_poll = g_frame;
    for (i = 0; i < g_nclips; i++) {
        long m = mtime_of(g_clips[i].file);
        if (m != 0 && m != g_clips[i].mtime) {
            g_clips[i].mtime = m;
            if (g_reload && g_reload(g_clips[i].clip)) {
                g_clips[i].reloaded++;
                fprintf(stderr, "inspector: reloaded %s\n", g_clips[i].path);
            } else {
                fprintf(stderr, "inspector: %s changed but did not reload\n", g_clips[i].path);
            }
        }
    }
    /* the textures, one slice per poll */
    for (i = 0; i < TEX_SLICE && g_ntex > 0; i++) {
        Tex *t;
        long m;
        if (g_texcursor >= g_ntex)
            g_texcursor = 0;
        t = &g_tex[g_texcursor++];
        m = mtime_of(t->file);
        if (tracing() && m != t->mtime)
            fprintf(stderr, "inspector: %s moved %ld -> %ld\n", t->file, t->mtime, m);
        if (m != 0 && m != t->mtime) {
            t->mtime = m;
            if (g_tex_reload && g_tex_reload(t->tex)) {
                g_tex_reloaded++;
                fprintf(stderr, "inspector: reloaded %s\n", t->path);
            } else {
                fprintf(stderr, "inspector: %s changed but did not reload\n", t->path);
            }
        }
    }
    for (i = 0; i < g_nsnd; i++) {
        long m = mtime_of(g_snd[i].file);
        if (m != 0 && m != g_snd[i].mtime) {
            g_snd[i].mtime = m;
            if (g_snd_reload && g_snd_reload(g_snd[i].snd)) {
                g_snd_reloaded++;
                fprintf(stderr, "inspector: reloaded %s\n", g_snd[i].path);
            } else {
                fprintf(stderr, "inspector: %s changed but did not reload\n", g_snd[i].path);
            }
        }
    }
    for (i = 0; i < g_nmanifests; i++) {
        long m = mtime_of(g_manifests[i].file);
        if (m != 0 && m != g_manifests[i].mtime) {
            g_manifests[i].mtime = m;
            g_manifests[i].changed = 1;
            fprintf(stderr, "inspector: manifest changed: %s\n", g_manifests[i].file);
        }
    }
}

void ezInspectFrame(void)
{
    if (!g_enabled)
        return;
    g_frame++;
    poll_files();
}

/* The channel names, platform.h's enum in its own order. */
static const char *channel_name(int ch)
{
    static const char *const names[] = {
        "key1", "key2", "key3", "key4", "key5", "key6", "key7",
        "scr+", "scr-", "pedal", "start", "fx1", "fx2", "fx3", "fx4",
        "p2key1", "p2key2", "p2key3", "p2key4", "p2key5", "p2key6", "p2key7",
        "p2scr+", "p2scr-", "p2pedal", "p2start", "test", "service", "coin"
    };
    return ch >= 0 && ch < (int)(sizeof names / sizeof names[0]) ? names[ch] : "?";
}

void ezInspectDraw(void)
{
    char line[256];
    int y = 4, i, rows, n;
    const char *screen = ez2_scenetrace_current();

    if (!g_on)
        return;
    rows = 4 + g_nclips + (g_ninputs ? 1 : 0) + ez2_theme_count() + 1;
    n = 0;
    for (i = 0; i < g_nmanifests; i++) n += g_manifests[i].changed;
    rows += n;
    ezSetTextScale(1);
    ezFillRect(0, 0, 640, 8 + rows * 11, 0xc0000000);
    snprintf(line, sizeof line, "INSPECTOR  screen %s  frame %ld  (F12 hides)",
             screen && screen[0] ? screen : "?", g_frame);
    ezDrawText(4, y, line, 0xffffff80); y += 11;
    snprintf(line, sizeof line, "%d clip%s open - role path, layers, last frame @ offset",
             g_nclips, g_nclips == 1 ? "" : "s");
    ezDrawText(4, y, line, 0xffa0a0a0); y += 11;
    for (i = 0; i < g_nclips; i++) {
        const Clip *c = &g_clips[i];
        snprintf(line, sizeof line, "%-52.52s %2dL %4d/%-4d @%g,%g%s",
                 c->path, c->layers, c->last_frame, c->frames, c->dx, c->dy,
                 c->reloaded ? " (reloaded)" : "");
        ezDrawText(4, y, line, c->reloaded ? 0xff80ff80 : 0xffe0e0e0); y += 11;
    }
    if (g_ninputs) {
        int o = snprintf(line, sizeof line, "inputs:");
        for (i = 0; i < g_ninputs && o < (int)sizeof line - 24; i++)
            o += snprintf(line + o, sizeof line - (size_t)o, " %s%s@%ld",
                          channel_name(g_inputs[i].channel),
                          g_inputs[i].down ? "" : "^", g_inputs[i].frame);
        ezDrawText(4, y, line, 0xff80c0ff); y += 11;
    }
    snprintf(line, sizeof line, "%d texture%s and %d sound%s watched", g_ntex, g_ntex == 1 ? "" : "s",
             g_nsnd, g_nsnd == 1 ? "" : "s");
    if (g_tex_reloaded || g_snd_reloaded)
        snprintf(line + strlen(line), sizeof line - strlen(line), ", %d reloaded",
                 g_tex_reloaded + g_snd_reloaded);
    ezDrawText(4, y, line, 0xffa0a0a0); y += 11;
    for (i = 0; i < ez2_theme_count(); i++) {
        snprintf(line, sizeof line, "theme %d: %s", i + 1, ez2_theme_dir(i));
        ezDrawText(4, y, line, 0xffc0ffc0); y += 11;
    }
    if (ez2_theme_count() == 0) {
        ezDrawText(4, y, "no theme in force", 0xff808080); y += 11;
    }
    for (i = 0; i < g_nmanifests; i++)
        if (g_manifests[i].changed) {
            snprintf(line, sizeof line, "manifest changed: %s", g_manifests[i].file);
            ezDrawText(4, y, line, 0xffffc080); y += 11;
        }
}
