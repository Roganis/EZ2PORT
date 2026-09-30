/* A game session running inside the editor (EZ2EDIT-ROADMAP.md 7b).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The session is ez2play itself - `ez2play_main`, the same function the
 * program's main() calls (tools/ez2play/exe.c) - started with the screen's
 * own command line (core/screens.c) plus --fast (a frame is a 60 Hz tick
 * of a virtual clock, never a wait) and --wide 0 (the editor's canvas).
 * It runs on a FIBER (core/fiber.c) with the platform EMBEDDED
 * (platform.h ezPlatformEmbed): its frames draw into this module's target
 * and each ezPresent yields back here, so one resume is one frame and the
 * editor decides when the next one happens - played at 60 per second of
 * the editor's clock, paused, stepped, or replayed from the start to reach
 * a frame (a screen under a fixed clock and no input is the same picture at
 * the same frame, run after run; editor_live checks that). What was drawn
 * - the draw list, texture and clip per quad - is kept per frame, so the
 * composer's boxes come from the running screen. A save of the manifest
 * is picked up by the session's own watcher (ezInspectFrame still runs),
 * so the screen re-lays itself on its next frame. Stopping asks the
 * screens to leave as a closed window would (ezPlatformEmbedQuit), and the
 * session returns through its own clean-up.
 */
#include "editor.h"

#include "../core/fiber.h"
#include "../core/screens.h"
#include "../../../ez2/theme.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" int ez2play_main(int argc, char **argv);

namespace {

ez2_fiber *g_fiber;
EzCanvasTarget *g_target;
std::vector<std::string> g_args;
std::vector<char *> g_argv;
std::string g_name;
int g_frame = -1;                  /* frames presented since the start */
int g_rc = 0;
bool g_stopping = false;
double g_owed = 0;                 /* seconds of play not yet shown */
std::vector<LiveDraw> g_draws;
int g_press[EZ_IN_COUNT];          /* frames a pressed channel stays down */
bool g_muted = false;
int g_volume = 100;

std::string base_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

void yield_back(void *) { ez2_fiber_yield(); }

void body(void *)
{
    g_rc = ez2play_main((int)g_argv.size() - 1, g_argv.data());
}

/* one frame: the session to its next present, the host's state around it */
bool resume()
{
    if (!g_fiber || ez2_fiber_done(g_fiber))
        return false;
    for (int ch = 0; ch < EZ_IN_COUNT; ch++)
        if (g_press[ch] > 0 && --g_press[ch] == 0)
            ezInputInject(ch, 0);
    int vol = ezAudioMasterVolumeGet();
    ezAudioMasterVolume(g_muted ? 0 : g_volume);
    ezPlatformEmbed(g_target, yield_back, nullptr);
    bool alive = ez2_fiber_resume(g_fiber) != 0;
    ezPlatformEmbed(nullptr, nullptr, nullptr);
    if (g_frame < 0)
        g_volume = ezAudioMasterVolumeGet();   /* what the session set up */
    ezAudioMasterVolume(vol);
    g_frame++;
    const EzDrawNote *d = nullptr;
    int n = ezDrawListGet(&d);
    g_draws.clear();
    for (int i = 0; i < n; i++) {
        LiveDraw x;
        x.tex = d[i].tex;
        x.clip = d[i].clip;
        memcpy(x.xy, d[i].xy, sizeof x.xy);
        g_draws.push_back(x);
    }
    return alive;
}

/* the editor's own state after a session: the theme list, the root, the
 * text font the session installed and freed */
void restore()
{
    Editor &ed = editor();
    ezSetTextFont(nullptr, nullptr);
    ezSetAssetRoot(ed.root.c_str());
    ez2_theme_clear();
    ez2_theme_set_root(ed.root.c_str());
    if (!ed.theme.empty())
        ez2_theme_add(ed.theme.c_str());
    ezSetCanvas(640, 480);
}

} // namespace

bool live_start(const std::string &name, bool themed)
{
    Editor &ed = editor();
    live_stop();
    if (ed.root.empty()) {
        say("no game root", true);
        return false;
    }
    std::string play = base_dir() + "ez2play";
    const char *argv[64];
    char buf[2048];
    int n = ez2_screen_argv(play.c_str(), ed.exe.c_str(), ed.root.c_str(), themed ? ed.theme.c_str() : nullptr, name.c_str(), 1,
                            nullptr, nullptr, 0, argv, 64, buf, sizeof buf);
    g_args.clear();
    for (int i = 0; i < n; i++)
        g_args.push_back(strcmp(argv[i], "--windowed") ? argv[i] : "--fast");
    g_args.push_back("--only-themes");       /* this theme alone, not settings.ini's list */
    if (themed && !ed.theme.empty()) {
        g_args.push_back("--scenes");        /* the theme's scene behind its screen, as the */
        g_args.push_back("on");              /* shots show it (core/screens.c) */
    }
    g_args.push_back("--wide");
    g_args.push_back("0");
    g_argv.clear();
    for (auto &a : g_args)
        g_argv.push_back(&a[0]);
    g_argv.push_back(nullptr);
    if (!g_target)
        g_target = ezCanvasTargetNew();
    ezDrawListEnable(1);                  /* the composer's boxes are what it draws */
    g_fiber = ez2_fiber_new(body, nullptr, 64u * 1024 * 1024);
    if (!g_fiber) {
        say("cannot make a fiber for the session", true);
        return false;
    }
    g_name = name;
    g_frame = -1;
    g_owed = 0;
    g_rc = 0;
    memset(g_press, 0, sizeof g_press);
    printf("ez2edit: live %s\n", name.c_str());
    resume();                         /* up to its first present: set up, one frame */
    if (!live_running()) {
        say("the session ended before its first frame (exit " + std::to_string(g_rc) + ")", true);
        live_stop();
        return false;
    }
    return true;
}

void live_stop()
{
    if (!g_fiber)
        return;
    /* the screens leave as if the window had closed: the session returns
     * through its own clean-up */
    g_stopping = true;
    for (int i = 0; i < 20000 && !ez2_fiber_done(g_fiber); i++) {
        ezPlatformEmbed(g_target, yield_back, nullptr);
        ezPlatformEmbedQuit(1);
        ez2_fiber_resume(g_fiber);
        ezPlatformEmbed(nullptr, nullptr, nullptr);
    }
    bool done = ez2_fiber_done(g_fiber);
    if (done)
        ez2_fiber_free(g_fiber);          /* one that would not stop keeps its stack: leaked, not freed live */
    else
        fprintf(stderr, "ez2edit: the live session did not stop - left as it was\n");
    g_fiber = nullptr;
    g_stopping = false;
    g_draws.clear();
    for (int ch = 0; ch < EZ_IN_COUNT; ch++)
        if (g_press[ch])
            ezInputInject(ch, 0);
    memset(g_press, 0, sizeof g_press);
    restore();
    printf("ez2edit: live %s stopped after %d frames\n", g_name.c_str(), g_frame);
}

bool live_running() { return g_fiber && !ez2_fiber_done(g_fiber); }
int  live_frame() { return g_frame; }
const std::string &live_name() { return g_name; }
EzCanvasTarget *live_target() { return g_target; }
const std::vector<LiveDraw> &live_draws() { return g_draws; }

/* played: one frame per 60th of a second of the editor's clock, at most
 * four a pass so a slow frame is caught up, not queued */
void live_play(double seconds)
{
    if (!live_running())
        return;
    g_owed += seconds;
    int n = 0;
    while (g_owed >= 1.0 / 60 && n < 4 && live_running()) {
        resume();
        g_owed -= 1.0 / 60;
        n++;
    }
    if (g_owed > 1.0 / 60)
        g_owed = 0;
}

int live_step(int frames, double budget_ms)
{
    Uint64 t0 = SDL_GetTicksNS();
    int done = 0;
    while (done < frames && live_running()) {
        resume();
        done++;
        if (budget_ms > 0 && (double)(SDL_GetTicksNS() - t0) / 1e6 > budget_ms)
            break;
    }
    return done;
}

void live_press(int channel, int frames)
{
    if (channel < 0 || channel >= EZ_IN_COUNT)
        return;
    ezInputInject(channel, 1);
    g_press[channel] = frames > 0 ? frames + 1 : 2;
}

void live_mute(bool m) { g_muted = m; }
bool live_muted() { return g_muted; }

void live_shutdown()
{
    live_stop();
    ezCanvasTargetFree(g_target);
    g_target = nullptr;
}
