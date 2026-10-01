/* ez2edit - the native theming editor (EZ2EDIT-ROADMAP.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 *   ez2edit [--root GAME] [--theme DIR] [--config-dir DIR] [--trace RUN.jsonl] [PATH...]
 *   ez2edit ... --frames N --shot OUT.bmp     run N frames, shoot the window
 *   ez2edit ... --script FILE [--shot OUT.bmp] a list of actions as real input
 *                                             (ui/script.cpp), headless, then
 *                                             the window's picture
 *                                             and quit (ctest, headless)
 *   ez2edit ... --open-env VAR                also open the clip $VAR names
 *   ez2edit ... --at F --layer L              start at frame F with layer L
 *                                             selected (for shots)
 *   ez2edit ... --play [--zoom PCT] --stats   play the first clip; at exit
 *                                             print the frame times (step 1's
 *                                             acceptance measurement)
 *
 * STEP 1, THE CLIP VIEWER (ui/): a clip opens from the command line or
 * File > Open clip..., one tab each, drawn by the port in the Preview
 * (ui/preview.cpp), its layers and poses on the Timeline (ui/timeline.cpp),
 * what it draws at the frame in Properties (ui/props.cpp). Space plays,
 * the arrows step, Home / End jump.
 *
 * STEP 0, THE SHELL: one window, the port's own (ezPlatformInit - SDL3 and
 * the GL 3.3 context every preview is drawn in), with Dear ImGui drawn over
 * it through its SDL3 and OpenGL3 backends. The dock space is Tree |
 * (Preview over Timeline) | (Properties over Asset); the layout is saved as
 * <config>/ez2edit.ini. The game root and the theme come from
 * core/project.c (clipedit.sh's rules) and are switched from the Project
 * menu. Ctrl+Shift+F shows the last 240 frame times - the acceptance test
 * for every later step. The panels are placeholders until step 1.
 *
 * THE FRAME is the platform's own: ezBeginFrame (it pumps - the P1 hook
 * hands every event to ImGui first - and clears the window), the previews
 * drawn into their offscreen canvases (P2), the ImGui frame, ezEndFrame,
 * ezPresent. With nothing moving and no input the loop waits on the event
 * queue, so an idle editor costs no CPU.
 */
#include "imgui.h"
#include "imgui_internal.h"                 /* DockBuilder */
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_sdl3.h"

#include <SDL3/SDL.h>

#include "../../platform/platform.h"
#include "../../ez2/cfgdir.h"
#include "../../ez2/theme.h"
#include "core/plates.h"
#include "core/project.h"
#include "../../ez2/textspec.h"
#include "../../ez2/ttf.h"
#include "ui/editor.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

ez2_project g_proj;
bool        g_have_root = false;
std::string g_ini_path;
std::vector<std::string> g_to_open;       /* PATH arguments, opened once the window is up */

bool g_show_times = false, g_show_demo = false, g_reset_layout = false;
float g_times[240];
int   g_times_at = 0;
Uint64 g_last_ns = 0;
int   g_quiet_frames = 0;                   /* frames to draw after the last event */

/* the dialogs answer on their own thread (SDL_ShowOpen*Dialog) */
std::mutex  g_pick_mu;
std::string g_picked_root;
std::vector<std::string> g_picked_clips;

/* --stats: the frame intervals after the first 30 (start-up is not play) */
std::vector<float> g_stats;
double g_refresh_hz = 0;

void set_title(SDL_Window *w)
{
    char t[1400];
    snprintf(t, sizeof t, "ez2edit - %s - %s", ez2_project_theme_name(&g_proj),
             g_have_root ? g_proj.root : "no game root");
    SDL_SetWindowTitle(w, t);
}

std::string exe_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

/* THE PORT'S OWN TEXT, as ez2play loads it (TEXT.md): the plates in text/
 * beside the executable in the language settings.ini names, the theme's
 * text/manifest.ini over them - so a plate the port draws natively looks
 * here as it does in the game */
void text_load()
{
    char lang[32];
    std::string text = exe_dir() + "text", overlay = std::string(g_proj.theme) + "/text/manifest.ini";
    ez2_ttf_set_dir(exe_dir().c_str());
    ez2_plate_lang(g_proj.theme, lang, sizeof lang);
    if (!ez2_textspec_load(text.c_str(), lang[0] ? lang : nullptr))
        return;
    SDL_PathInfo pi;
    if (SDL_GetPathInfo(overlay.c_str(), &pi))
        ez2_textspec_overlay(overlay.c_str(), nullptr);
}

/* the game tree and the edited theme over it, as ez2bga --theme lays them */
void apply_project(SDL_Window *w)
{
    g_have_root = g_proj.root[0] != 0;
    if (g_have_root)
        ezSetAssetRoot(g_proj.root);
    ez2_theme_clear();
    if (g_have_root)
        ez2_theme_set_root(g_proj.root);
    if (ez2_project_ensure_theme(&g_proj))
        ez2_theme_add(g_proj.theme);
    printf("ez2edit: game root %s (%s)\n", g_have_root ? g_proj.root : "(none)", g_proj.root_from);
    printf("ez2edit: theme %s (%s)\n", g_proj.theme, g_proj.theme_from);
    editor().root = g_proj.root;
    editor().theme = g_proj.theme;
    editor().exe = g_proj.exe;
    text_load();
    if (w)
        set_title(w);
}

bool g_close_asked = false;             /* the window's close button */
/* a drop in progress: SDL sends BEGIN, a FILE per file, then COMPLETE */
std::vector<std::string> g_drop_files;
ImVec2 g_drop_at;

int event_hook(const void *ev, void *)
{
    const SDL_Event *e = static_cast<const SDL_Event *>(ev);
    if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
        g_close_asked = true;
    if (e->type == SDL_EVENT_DROP_BEGIN)
        g_drop_files.clear();
    if (e->type == SDL_EVENT_DROP_FILE && e->drop.data) {
        g_drop_files.push_back(e->drop.data);
        g_drop_at = ImVec2(e->drop.x, e->drop.y);
    }
    if (e->type == SDL_EVENT_DROP_COMPLETE && !g_drop_files.empty()) {
        if (assets_contains(g_drop_at))
            assets_drop(g_drop_files);           /* into the Asset panel's row */
        else if (screen_contains(g_drop_at))
            screen_drop(g_drop_files, g_drop_at);    /* onto a role row of the composer */
        else
            queue_import(g_drop_files, true, g_drop_at);
        g_drop_files.clear();
    }
    ImGui_ImplSDL3_ProcessEvent(e);
    g_quiet_frames = 3;                     /* hover, release and settle */
    return 1;                               /* the editor takes no game input */
}

void SDLCALL on_root_picked(void *, const char *const *files, int)
{
    if (files && files[0]) {
        std::lock_guard<std::mutex> lock(g_pick_mu);
        g_picked_root = files[0];
    }
}

void SDLCALL on_clips_picked(void *, const char *const *files, int)
{
    std::lock_guard<std::mutex> lock(g_pick_mu);
    for (int i = 0; files && files[i]; i++)
        g_picked_clips.push_back(files[i]);
}

void open_dialog(SDL_Window *w)
{
    static const SDL_DialogFileFilter filters[] = {
        { "Clips and scenes (.str, .scr, .json)", "str;scr;json" },
        { "All files", "*" },
    };
    std::string where = g_have_root ? std::string(g_proj.root) + "/bg" : std::string();
    SDL_ShowOpenFileDialog(on_clips_picked, nullptr, w, filters, 2,
                           where.empty() ? nullptr : where.c_str(), true);
}

void build_layout(ImGuiID dock, const ImGuiViewport *vp)
{
    ImGuiID left, rest, right, mid, bottom, top, asset;

    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
    ImGui::DockBuilderSplitNode(dock, ImGuiDir_Left, 0.20f, &left, &rest);
    ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.30f, &right, &mid);
    ImGui::DockBuilderSplitNode(mid, ImGuiDir_Down, 0.30f, &bottom, &top);
    ImGui::DockBuilderDockWindow("Tree", left);
    ImGui::DockBuilderDockWindow("Preview", top);
    ImGui::DockBuilderDockWindow("Screen", top);        /* a tab beside the Preview */
    ImGui::DockBuilderDockWindow("Text", top);          /* ...and the plates */
    ImGui::DockBuilderDockWindow("Timeline", bottom);
    ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.45f, &asset, &right);
    ImGui::DockBuilderDockWindow("Properties", right);
    ImGui::DockBuilderDockWindow("Asset", asset);
    ImGui::DockBuilderDockWindow("Themes", asset);      /* a tab beside the Asset panel */
    ImGui::DockBuilderFinish(dock);
}

void menu_bar(SDL_Window *w, bool *quit)
{
    if (!ImGui::BeginMainMenuBar())
        return;
    ClipView *cv = editor().current();
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open clip or scene...", "Ctrl+O"))
            open_dialog(w);
        if (ImGui::MenuItem("Add picture...", nullptr, false, cv != nullptr))
            add_picture_dialog();
        if (ImGui::MenuItem("Save", "Ctrl+S", false, cv != nullptr))
            save_doc(cv);
        if (ImGui::MenuItem("Export .str", "Ctrl+E", false, cv != nullptr))
            export_doc(cv);
        if (ImGui::MenuItem("Close", "Ctrl+W", false, cv != nullptr))
            request_close(editor().cur);
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q"))
            *quit = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        const char *u = !cv ? nullptr : cv->is_scene ? ez2_doc_scene_undo_label(&cv->scn)
                                                     : ez2_cmd_undo_label(&cv->doc.cmd);
        const char *r = !cv ? nullptr : cv->is_scene ? ez2_doc_scene_redo_label(&cv->scn)
                                                     : ez2_cmd_redo_label(&cv->doc.cmd);
        std::string ul = std::string("Undo ") + (u ? u : ""), rl = std::string("Redo ") + (r ? r : "");
        if (ImGui::MenuItem(ul.c_str(), "Ctrl+Z", false, u != nullptr) &&
            (cv->is_scene ? ez2_doc_scene_undo(&cv->scn) : ez2_doc_clip_undo(&cv->doc)))
            cv->changes++;
        if (ImGui::MenuItem(rl.c_str(), "Ctrl+Y", false, r != nullptr) &&
            (cv->is_scene ? ez2_doc_scene_redo(&cv->scn) : ez2_doc_clip_redo(&cv->doc)))
            cv->changes++;
        ImGui::Separator();
        ImGui::TextDisabled("Ctrl+C / Ctrl+V copy and paste a key; Delete removes the selected keys");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Project")) {
        if (ImGui::MenuItem("Game root..."))
            SDL_ShowOpenFolderDialog(on_root_picked, nullptr, w,
                                     g_have_root ? g_proj.root : nullptr, false);
        if (ImGui::BeginMenu("Theme")) {
            char names[64][128];
            int n = ez2_project_list_themes(names, 64);
            const char *cur = ez2_project_theme_name(&g_proj);
            for (int i = 0; i < n; i++)
                if (ImGui::MenuItem(names[i], nullptr, strcmp(names[i], cur) == 0) &&
                    strcmp(names[i], cur) != 0 && ez2_cfgdir()) {
                    std::string why;
                    if (!project_switch_theme(std::string(ez2_cfgdir()) + "/themes/" + names[i], why))
                        say(why, true);
                }
            if (n == 0)
                ImGui::TextDisabled("(no themes yet)");
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Frame times", "Ctrl+Shift+F", &g_show_times);
        if (ImGui::MenuItem("Themes"))
            ImGui::SetWindowFocus("Themes");
        if (ImGui::MenuItem("Text plates"))
            ImGui::SetWindowFocus("Text");
        if (ImGui::MenuItem("Reset layout"))
            g_reset_layout = true;
        ImGui::Separator();
        ImGui::MenuItem("ImGui demo", nullptr, &g_show_demo);
        ImGui::EndMenu();
    }
    /* the last thing that happened, at the right */
    const Editor &ed = editor();
    if (!ed.status.empty()) {
        /* right-aligned; a message longer than the room starts after the
         * menus and is cut at the edge - the whole of it on hover */
        float wtext = ImGui::CalcTextSize(ed.status.c_str()).x;
        float x = std::max(ImGui::GetCursorPosX() + 24.0f, ImGui::GetWindowWidth() - wtext - 16.0f);
        ImGui::SameLine(x);
        ImGui::TextColored(ed.status_err ? ImVec4(1.0f, 0.5f, 0.5f, 1) : ImVec4(0.6f, 0.8f, 0.6f, 1),
                           "%s", ed.status.c_str());
        if (ImGui::IsItemHovered() && x + wtext > ImGui::GetWindowWidth())
            ImGui::SetTooltip("%s", ed.status.c_str());
    }
    ImGui::EndMainMenuBar();
}

void frame_times()
{
    float worst = 0, sum = 0;
    int worst_at = 0;

    for (int i = 0; i < 240; i++) {
        sum += g_times[i];
        if (g_times[i] > worst) { worst = g_times[i]; worst_at = i; }
    }
    ImGui::SetNextWindowBgAlpha(0.85f);
    if (ImGui::Begin("Frame times", &g_show_times, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("mean %.2f ms, worst %.2f ms (%d frames ago)", sum / 240.0f, worst,
                    (g_times_at - worst_at + 240) % 240);
        ImGui::PlotLines("##t", g_times, 240, g_times_at, nullptr, 0.0f, 33.4f, ImVec2(480, 90));
        ImGui::TextDisabled("16.7 ms is one refresh at 60 Hz; the loop draws "
                            "continuously while this is open");
    }
    ImGui::End();
}

void panels(SDL_Window *w)
{
    if (ImGui::Begin("Tree")) {
        ImGui::SeparatorText("Project");
        ImGui::TextWrapped("game root: %s", g_have_root ? g_proj.root : "(none - Project > Game root...)");
        ImGui::TextDisabled("from %s", g_proj.root_from[0] ? g_proj.root_from : "nowhere");
        ImGui::TextWrapped("theme: %s", g_proj.theme);
        ImGui::TextDisabled("from %s", g_proj.theme_from);
        if (ImGui::Button("Open clip..."))
            open_dialog(w);
        panel_documents();
        panel_tree();
    }
    ImGui::End();
    panel_preview();
    panel_timeline();
    panel_properties();
    panel_asset();
    panel_screen();
    panel_text();
    panel_themes();
}

} // namespace

/* the editor writes into another theme from now on (ui/editor.h) */
bool project_switch_theme(const std::string &dir, std::string &why)
{
    Editor &ed = editor();
    for (auto &d : ed.docs)
        if (view_dirty(d.get())) {
            why = std::string(view_name(d.get())) + " has unsaved edits - save or close it first";
            return false;
        }
    SDL_PathInfo pi;
    if (!SDL_GetPathInfo(dir.c_str(), &pi) || pi.type != SDL_PATHTYPE_DIRECTORY) {
        why = "no such folder: " + dir;
        return false;
    }
    live_stop();                             /* it ran with the old theme */
    /* the open documents, by what they are, to open again against the new one */
    std::vector<std::string> reopen;
    for (auto &d : ed.docs) {
        const char *gp = d->is_scene ? d->scn.game_path : d->doc.game_path;
        reopen.push_back(gp[0] ? gp : view_file(d.get()));
    }
    ed.docs.clear();
    ed.cur = -1;
    snprintf(g_proj.theme, sizeof g_proj.theme, "%s", dir.c_str());
    snprintf(g_proj.theme_from, sizeof g_proj.theme_from, "the Themes panel");
    apply_project(static_cast<SDL_Window *>(ezPlatformWindow()));
    for (auto &p : reopen)
        open_clip(p.c_str());
    tree_touch();
    screen_touch();
    say("now editing " + dir);
    return true;
}

void project_text_reload() { text_load(); }

int main(int argc, char **argv)
{
    const char *root_arg = nullptr, *theme_arg = nullptr, *shot = nullptr;
    int frames = -1;
    bool start_playing = false, stats = false;
    double seconds = 0;
    int start_layer = -1, start_frame = -1;
    float start_zoom = 0.0f;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc)            root_arg = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc)      theme_arg = argv[++i];
        else if (!strcmp(argv[i], "--config-dir") && i + 1 < argc) ez2_cfgdir_set(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)     frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc)       shot = argv[++i];
        else if (!strcmp(argv[i], "--play"))                       start_playing = true;
        else if (!strcmp(argv[i], "--zoom") && i + 1 < argc)       start_zoom = (float)atof(argv[++i]) / 100.0f;
        else if (!strcmp(argv[i], "--stats"))                      stats = true;
        else if (!strcmp(argv[i], "--seconds") && i + 1 < argc)    seconds = atof(argv[++i]);
        else if (!strcmp(argv[i], "--layer") && i + 1 < argc)      start_layer = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) {
            if (!script_load(argv[++i])) {
                fprintf(stderr, "ez2edit: cannot read the script %s\n", argv[i]);
                return 2;
            }
        }
        else if (!strcmp(argv[i], "--at") && i + 1 < argc)         start_frame = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--trace") && i + 1 < argc)      tree_set_trace(argv[++i]);
        else if (!strcmp(argv[i], "--open-env") && i + 1 < argc) {
            /* the clip an environment variable names - how ctest hands the
             * game's files over (check.sh sets EZ2_STR after configuring) */
            const char *p = getenv(argv[++i]);
            if (!p || !p[0]) {
                printf("ez2edit: SKIP - %s names no clip\n", argv[i]);
                return getenv("EZ2_SKIP_IF_ABSENT") ? 77 : 2;
            }
            g_to_open.push_back(p);
        }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            puts("ez2edit [--root GAME] [--theme DIR] [--config-dir DIR] [--trace RUN.jsonl] [PATH...]\n"
                 "        [--frames N --shot OUT.bmp] [--script FILE [--shot OUT.bmp]]\n"
                 "        [--play [--zoom PCT] --stats [--seconds S]]");
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "ez2edit: unknown option %s\n", argv[i]);
            return 2;
        } else {
            g_to_open.push_back(argv[i]);
        }
    }

    ez2_project_resolve(&g_proj, root_arg, theme_arg);
    /* a script that plays the game's screens has nothing to run without the
     * game: ctest skips it rather than failing every check (EZ2_ROOT) */
    if (script_active() && script_needs_root() && !g_proj.root[0] &&
        getenv("EZ2_SKIP_IF_ABSENT")) {
        printf("ez2edit: SKIP - the script needs the game's files (no game root; EZ2_ROOT)\n");
        return 77;
    }

    /* the window's close button asks (unsaved clips), it does not quit:
     * without this SDL turns the last window's close into a quit, which
     * the platform pump honours unconditionally */
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    if (!ezPlatformInit(1400, 860, 0)) {
        /* wine has no GL 3.3 context: the GL tests skip there (check.sh) */
        if (getenv("EZ2_SKIP_IF_ABSENT")) {
            printf("ez2edit: SKIP - no GL 3.3 context here\n");
            return 77;
        }
        fprintf(stderr, "ez2edit: no window (GL 3.3 context)\n");
        return 1;
    }
    SDL_Window *win = static_cast<SDL_Window *>(ezPlatformWindow());
    SDL_SetWindowResizable(win, true);
    g_refresh_hz = ezDisplayRefreshHz();
    ezPlatformSetQuitKeys(0, 0);            /* Escape closes a popup here */
    apply_project(win);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    {
        char p[1024];
        if (ez2_cfgfile("ez2edit.ini", p, sizeof p))
            g_ini_path = p;
        io.IniFilename = g_ini_path.empty() ? nullptr : g_ini_path.c_str();
    }
    ImGui::StyleColorsDark();                /* decision D: stock for now */
    {
        float scale = SDL_GetWindowDisplayScale(win);
        if (scale > 0.5f && scale != 1.0f) {
            ImGui::GetStyle().ScaleAllSizes(scale);
            ImGui::GetStyle().FontScaleDpi = scale;
        }
    }
    if (script_active()) {
        /* a headless frame is a tenth of a millisecond: a script's pointer
         * would have to rest for thousands of frames before a tooltip */
        ImGui::GetStyle().HoverDelayShort = ImGui::GetStyle().HoverDelayNormal = 0.0f;
        ImGui::GetStyle().HoverStationaryDelay = 0.0f;
    }
    ImGui_ImplSDL3_InitForOpenGL(win, ezPlatformGLContext());
    ImGui_ImplOpenGL3_Init("#version 330");
    ezPlatformSetEventHook(event_hook, nullptr);
    for (const std::string &p : g_to_open)
        open_clip(p.c_str());
    if (script_active() && !g_to_open.empty() && editor().docs.empty() && getenv("EZ2_SKIP_IF_ABSENT")) {
        printf("ez2edit: SKIP - the script's clip is not here (%s)\n", editor().status.c_str());
        return 77;
    }
    if (!editor().docs.empty()) {
        /* the first clip named is the one shown, and the one --play plays */
        Editor &ed = editor();
        ed.cur = ed.select = 0;
        ClipView *v = ed.docs[0].get();
        if (start_zoom > 0.0f) {
            v->fit = false;
            v->zoom = start_zoom;
        }
        if (start_layer >= 0)
            v->layer = start_layer;
        if (start_frame >= 0)
            set_frame(v, start_frame);
        if (start_playing)
            play(v, true);
    }

    bool quit = false;
    int done = 0;
    const uint64_t t_start = SDL_GetTicksNS();
    g_quiet_frames = 3;
    while (!quit) {
        /* nothing moving and nothing arrived: sleep on the queue */
        if (frames < 0 && seconds <= 0 && !script_active() && !g_show_times && g_quiet_frames <= 0)
            SDL_WaitEventTimeout(nullptr, 500);
        ezBeginFrame();                      /* pumps (hook -> ImGui) and clears */
        if (ezPlatformQuitRequested())
            break;
        if (g_quiet_frames > 0)
            g_quiet_frames--;
        {
            Uint64 now = SDL_GetTicksNS();
            if (g_last_ns) {
                g_times[g_times_at] = (float)((now - g_last_ns) / 1e6);
                if (stats && done >= 30)
                    g_stats.push_back(g_times[g_times_at]);
            }
            g_times_at = (g_times_at + 1) % 240;
            g_last_ns = now;
        }
        {
            std::lock_guard<std::mutex> lock(g_pick_mu);
            if (!g_picked_root.empty()) {
                snprintf(g_proj.root, sizeof g_proj.root, "%s", g_picked_root.c_str());
                snprintf(g_proj.root_from, sizeof g_proj.root_from, "menu");
                g_picked_root.clear();
                apply_project(win);
            }
            for (const std::string &p : g_picked_clips)
                open_clip(p.c_str());
            g_picked_clips.clear();
        }
        if (transport_tick() || screen_animating())
            g_quiet_frames = 2;                /* playing: draw every refresh */

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        script_frame();                    /* --script: this frame's input */
        assets_frame();                    /* a file dialog answered */
        ImGui::NewFrame();
        script_in_frame();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F, ImGuiInputFlags_RouteGlobal))
            g_show_times = !g_show_times;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Q, ImGuiInputFlags_RouteGlobal))
            quit = true;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, ImGuiInputFlags_RouteGlobal))
            open_dialog(win);
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_W, ImGuiInputFlags_RouteGlobal))
            request_close(editor().cur);
        edit_keys();
        transport_keys();

        imports_frame();                   /* drops and picks: pictures, or clips to open */
        menu_bar(win, &quit);
        {
            const ImGuiViewport *vp = ImGui::GetMainViewport();
            ImGuiID dock = ImGui::GetID("ez2edit.dock");
            if (g_reset_layout || !ImGui::DockBuilderGetNode(dock)) {
                build_layout(dock, vp);
                g_reset_layout = false;
            }
            ImGui::DockSpaceOverViewport(dock, vp);
        }
        panels(win);
        if (g_show_times)
            frame_times();
        if (g_show_demo)
            ImGui::ShowDemoWindow(&g_show_demo);
        modals();
        edits_frame();
        /* quitting: the menu, Ctrl+Q or the window's close button - asked
         * first when a clip has unsaved edits */
        if (quit || g_close_asked) {
            quit = false;
            g_close_asked = false;
            if (frames >= 0 || seconds > 0 || script_done() || request_quit())
                editor().quit_now = true;
        }
        if (editor().quit_now)
            quit = true;

        ImGui::Render();
        {
            /* the whole window is the editor's: the output rect is what
             * ezScreenShot reads, and the canvas targets restore it */
            int fw = 0, fh = 0;
            SDL_GetWindowSizeInPixels(win, &fw, &fh);
            int ltrb[4] = { 0, 0, fw, fh };
            ezSetOutputRect(ltrb);
        }
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        script_after_render();
        ezEndFrame();
        done++;
        if (seconds > 0 && (SDL_GetTicksNS() - t_start) / 1e9 >= seconds)
            quit = true;
        if (script_done()) {
            /* --script FILE --shot OUT: the whole flow run, then its picture
             * (EZ2EDIT-ROADMAP.md 9 - what replaced the browser editor's
             * selftest) */
            if (shot && frames < 0)
                printf("ez2edit: shot %s %s\n", shot, ezScreenShot(shot) ? "written" : "FAILED");
            quit = true;
        }
        if (frames >= 0 && done >= frames) {
            if (shot)
                printf("ez2edit: shot %s %s\n", shot, ezScreenShot(shot) ? "written" : "FAILED");
            quit = true;
        }
        ezPresent();
    }

    stop_launched();
    editor().docs.clear();                   /* their targets and clips, while GL is up */
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    screen_shutdown();                       /* its child, its pictures */
    assets_shutdown();                       /* textures and sounds, while GL is up */
    tree_shutdown();
    ImGui::DestroyContext();                 /* writes the layout */
    ezPlatformShutdown();
    printf("ez2edit: %d frames%s%s\n", done, g_ini_path.empty() ? "" : ", layout in ",
           g_ini_path.c_str());
    if (script_done() && script_failed())
        return 1;
    if (stats && !g_stats.empty()) {
        /* a MISSED REFRESH is an interval over one and a half of the
         * display's: under vsync a frame on time is one period, a late one
         * two */
        double sum = 0, hz = g_refresh_hz > 0 ? g_refresh_hz : 60.0, period = 1000.0 / hz;
        float worst = 0;
        int missed = 0, over = 0;
        for (float t : g_stats) {
            sum += t;
            if (t > worst) worst = t;
            if (t > period * 1.5)
                missed++;
            if (t > 1000.0f / 60.0f)            /* longer than a 60 fps clip frame */
                over++;
        }
        printf("ez2edit: stats %zu frames at %.0f Hz (%.2f ms), mean %.2f ms, worst %.2f ms, "
               "%d missed a refresh, %d over 16.7 ms\n", g_stats.size(), hz, period,
               sum / g_stats.size(), worst, missed, over);
    }
    return 0;
}
