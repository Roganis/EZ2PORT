/* ez2play/transition.c - the way between screens: a theme's
 * [scene.transition] turns the game's fades into EZ2SKIN transitions
 * (MODDING.md 2.10).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 * EVERY SCREEN FADES THROUGH draw_fade - in from black at its start, out to
 * black when it leaves, and the clip screens' phases between. A theme that
 * names a scene in screens/transition.ini ([scene.transition], a project
 * with screen_transitions) has those fades drawn by the scene instead: the
 * frame drawn so far is copied (ezCanvasGrab) and handed over as the slot
 * "screen", the scene is told how far the fade is, and its picture - the
 * screen going out into the scene's own (the gap), or coming in out of it -
 * covers the canvas. Whatever the screen draws after its fade (the credit
 * plate on some) stays on top, as over the black.
 *
 * THE THEME SETS THE PACE (the owner, 2026-10-01: a transition's
 * animation matters as much as the screen's, so its timing follows the
 * theme). The scene says how long each screen takes to go out and to come
 * in, and how long the gap shows alone after one went out
 * (transition_timing); every fade of the game runs that long - the shared
 * Fade (core.c), the step fades (transition_step / transition_gone), the
 * play screen's entry and end ramps - and the screen waits for it as it
 * waited for its own fade. A length of 0 keeps the game's. A screen that
 * opens fully lit (the title) right after one went out into the gap comes
 * in out of it over the theme's arrival (the game's usual fade-in when it
 * gives none), drawn over the screen: its logic runs from its first frame
 * as before.
 *
 * BETWEEN SCREENS, ONLY LOADING (the owner, 2026-10-02, MODDING.md T2):
 * while a theme sets the pace (transition_paced), the classic waits that
 * hold art on a timer between screens are not kept - screen_paced_out
 * (screens.c) says which screen skips its own.
 *
 * Never in faithful mode, never on the test menu, only with theme scenes on
 * (Scenes = on, EZ2_SCENES=1). A scene that fails, or a library too old to
 * know screen transitions, leaves the black fades.
 *
 * EZ2_TRANSITION_SHOTS=DIR writes every frame a transition draws as
 * DIR/NNNNN-<screen>-<out|in>.bmp (the frame as far as the fade: what the
 * screen draws over it later is not in it) - to see a run's transitions
 * frame by frame. EZ2_TRANSITION_TRACE=1 prints each fade frame's level,
 * phase and gap on stderr. */
#include "ez2play.h"

#include "../../ez2/screenspec.h"

#include <stdlib.h>
#include <string.h>

enum { PH_NONE, PH_OUT, PH_IN, PH_GAP, PH_AUTO };

static struct {
    ez2_scene      *scene;
    char            path[512];      /* the scene open, "" none */
    EzCanvasTarget *grab;
    int             phase;
    int             last;           /* the last fade level seen */
    int             auto_frame;     /* PH_AUTO: frames into the arrival */
    int             drawn;          /* the scene has drawn once (its clock runs from there) */
    int             out_frames, in_frames, hold_frames;   /* the theme's pace for g_screen, 0 = the game's */
} T = { 0, "", 0, PH_NONE, 255, 0, 0, 0, 0, 0 };

static int frames_of(float seconds)
{
    int n = (int)(seconds * 60.0f + 0.5f);

    return seconds > 0.0f ? (n < 1 ? 1 : n) : 0;
}

/* The pace of the screen just begun (its rules' or the scene's). */
static void read_timing(void)
{
    float o = 0.0f, i = 0.0f, h = 0.0f;

    if (T.scene)
        ez2_scene_transition_timing(T.scene, g_screen ? g_screen : "", &o, &i, &h);
    T.out_frames = frames_of(o);
    T.in_frames = frames_of(i);
    T.hold_frames = frames_of(h);
}

int transition_frames(int leaving, int game_frames)
{
    int f;

    if (!T.scene || game_frames <= 0)
        return game_frames;             /* no scene, or a screen with no such fade */
    f = leaving ? T.out_frames : T.in_frames;
    return f > 0 ? f : game_frames;
}

int transition_paced(void)
{
    return T.scene != 0;
}

int transition_hold_frames(void)
{
    return T.scene ? T.hold_frames : 0;
}

int transition_step(int leaving, int game_step)
{
    int game, n;

    if (game_step <= 0)
        return game_step;
    game = (255 + game_step - 1) / game_step;
    n = transition_frames(leaving, game);
    return n == game ? game_step : (255 + n - 1) / n;
}

int transition_gone(int level, int *held)
{
    if (level > 0)
        return 0;
    return (*held)++ >= transition_hold_frames();
}

static int trace_on(void)
{
    static int on = -1;

    if (on < 0)
        on = getenv("EZ2_TRANSITION_TRACE") != 0;
    return on;
}

static int scenes_on(void)
{
    const char *env = getenv("EZ2_SCENES");

    return !ez2_faithful() && (g_cfg.scenes || (env && env[0] && env[0] != '0'));
}

/* The first theme on the list with a [scene.transition]: its file. */
static int theme_transition(char *out, size_t n)
{
    ez2_screen_spec *spec;
    char path[1024];
    int i, found = 0;

    spec = (ez2_screen_spec *)calloc(1, sizeof *spec);
    if (!spec)
        return 0;
    for (i = 0; !found && i < ez2_theme_count(); i++)
        if (ez2_theme_find_in(i, "screens/transition.ini", path, sizeof path) &&
            ez2_screenspec_load(path, spec))
            found = ez2_screen_scene_file(spec, "transition", out, n);
    free(spec);
    return found;
}

static void close_scene(void)
{
    ez2_scene_close(T.scene);
    T.scene = 0;
    T.path[0] = 0;
    T.phase = PH_NONE;
    T.drawn = 0;
    T.out_frames = T.in_frames = T.hold_frames = 0;
}

void transition_screen(void)
{
    char path[512];
    int cw = SCREEN_W, ch = SCREEN_H;

    /* A screen that went out (into the gap, or most of the way) is gone:
     * the next one comes in out of the gap, by its own fade or ours. */
    if (T.phase == PH_OUT || T.phase == PH_GAP)
        T.phase = PH_GAP;
    else
        T.phase = PH_NONE;
    if (!scenes_on() || (g_screen && strcmp(g_screen, "test") == 0) ||
        !theme_transition(path, sizeof path)) {
        close_scene();
        return;
    }
    if (T.scene && strcmp(path, T.path) == 0) {
        read_timing();
        return;
    }
    {
        int keep = T.phase;

        close_scene();
        T.phase = keep;
    }
    ezGetCanvas(&cw, &ch);
    T.scene = ez2_scene_open(path, cw * 2, ch * 2);
    ez2_scene_set_rate(T.scene, 60.0);      /* the fades run on the game's 60 */
    if (!T.scene)
        return;
    if (!ez2_scene_has_transition_api()) {
        /* an older library would draw the gap over the whole fade */
        ezLogf("transition: the scene library predates screen transitions - plain fades\n");
        ez2_scene_close(T.scene);
        T.scene = 0;
        return;
    }
    snprintf(T.path, sizeof T.path, "%s", path);
    ezLogf("transition: %s\n", path);
    read_timing();
}

int transition_fade(int level)
{
    EzsClock ck;
    float gap;
    int leaving, gw = 0, gh = 0, cw = SCREEN_W, ch = SCREEN_H, drew;

    if (!T.scene)
        return 0;
    if (level < 0)
        level = 0;
    if (level >= 255) {
        /* lit: a fade over, or a screen that opened lit after the gap */
        if (T.phase == PH_GAP) {
            T.phase = PH_AUTO;
            T.auto_frame = 0;
        }
        if (T.phase != PH_AUTO) {
            T.phase = PH_NONE;
            T.last = 255;
            return 0;
        }
    } else {
        switch (T.phase) {
        case PH_GAP:
        case PH_AUTO:
            T.phase = PH_IN;                /* the new screen's own fade-in */
            break;
        case PH_NONE:
            /* a fade begins: a fade-in starts dark, a fade-out lit */
            T.phase = level < 128 ? PH_IN : PH_OUT;
            break;
        case PH_OUT:
            if (level > T.last)
                T.phase = PH_IN;            /* out and back in on one screen */
            break;
        case PH_IN:
            if (level < T.last)
                T.phase = PH_OUT;
            break;
        }
    }
    if (T.phase == PH_AUTO) {
        int n = T.in_frames > 0 ? T.in_frames : FADE_IN_FRAMES;

        if (T.auto_frame >= n) {
            T.phase = PH_NONE;
            T.last = 255;
            return 0;
        }
        gap = 1.0f - (float)T.auto_frame / (float)n;
        T.auto_frame++;
        leaving = 0;
    } else {
        gap = 1.0f - (float)level / 255.0f;
        leaving = T.phase == PH_OUT;
    }
    T.last = level;
    if (trace_on())
        fprintf(stderr, "trfade %s level %d phase %d gap %.3f\n", g_screen ? g_screen : "", level, T.phase, gap);

    if (!T.grab)
        T.grab = ezCanvasTargetNew();
    if (!T.grab || !ezCanvasGrab(T.grab, &gw, &gh))
        return 0;
    ez2_scene_image_gl(T.scene, "screen", ezCanvasTargetGL(T.grab), gw, gh);
    ez2_scene_transition(T.scene, g_screen ? g_screen : "", gap, leaving);
    memset(&ck, 0, sizeof ck);
    ck.song_ms = -1.0;                  /* no song: the scene's own clock */
    ck.dt_ms = T.drawn ? 1000.0f / 60.0f : 0.0f;   /* a tick a frame, as the menus */
    ezGetCanvas(&cw, &ch);
    ezPushAnchor(EZ_ANCHOR_CANVAS);
    drew = ez2_scene_draw(T.scene, &ck, 0.0f, 0.0f, (float)cw, (float)ch);
    ezPopAnchor();
    if (drew) {
        static const char *shots = (const char *)-1;
        static unsigned shot_n;

        T.drawn = 1;
        if (shots == (const char *)-1)
            shots = getenv("EZ2_TRANSITION_SHOTS");
        if (shots && shots[0]) {
            char path[1200];

            snprintf(path, sizeof path, "%s/%05u-%s-%s.bmp", shots, shot_n++,
                     g_screen ? g_screen : "screen", leaving ? "out" : "in");
            ezScreenShot(path);
        }
    }
    return drew;
}
