/* ez2edit - the native theming editor (EZ2EDIT-ROADMAP.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../LICENSE.
 *
 *   ez2edit [--root GAME] [--theme DIR] [--config-dir DIR] [PATH...]
 *   ez2edit ... --frames N --shot OUT.bmp     run N frames, shoot the window
 *                                             and quit (ctest, headless)
 *
 * STEP 0, THE SHELL: one window, the port's own (ezPlatformInit - SDL3 and
 * the GL 3.3 context every preview is drawn in), with Dear ImGui drawn over
 * it through its SDL3 and OpenGL3 backends. The dock space is Tree |
 * (Preview over Timeline) | Properties; the layout is saved as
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
#include "core/project.h"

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
std::vector<std::string> g_to_open;       /* PATH arguments - opened from step 1 */

bool g_show_times = false, g_show_demo = false, g_reset_layout = false;
float g_times[240];
int   g_times_at = 0;
Uint64 g_last_ns = 0;
int   g_quiet_frames = 0;                   /* frames to draw after the last event */

/* the folder dialog answers on its own thread (SDL_ShowOpenFolderDialog) */
std::mutex  g_pick_mu;
std::string g_picked_root;

EzCanvasTarget *g_preview = nullptr;

void set_title(SDL_Window *w)
{
    char t[1400];
    snprintf(t, sizeof t, "ez2edit - %s - %s", ez2_project_theme_name(&g_proj),
             g_have_root ? g_proj.root : "no game root");
    SDL_SetWindowTitle(w, t);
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
    if (w)
        set_title(w);
}

int event_hook(const void *ev, void *)
{
    ImGui_ImplSDL3_ProcessEvent(static_cast<const SDL_Event *>(ev));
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

void build_layout(ImGuiID dock, const ImGuiViewport *vp)
{
    ImGuiID left, rest, right, mid, bottom, top;

    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
    ImGui::DockBuilderSplitNode(dock, ImGuiDir_Left, 0.20f, &left, &rest);
    ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.30f, &right, &mid);
    ImGui::DockBuilderSplitNode(mid, ImGuiDir_Down, 0.30f, &bottom, &top);
    ImGui::DockBuilderDockWindow("Tree", left);
    ImGui::DockBuilderDockWindow("Preview", top);
    ImGui::DockBuilderDockWindow("Timeline", bottom);
    ImGui::DockBuilderDockWindow("Properties", right);
    ImGui::DockBuilderFinish(dock);
}

void menu_bar(SDL_Window *w, bool *quit)
{
    if (!ImGui::BeginMainMenuBar())
        return;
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
                    snprintf(g_proj.theme, sizeof g_proj.theme, "%s/themes/%s",
                             ez2_cfgdir(), names[i]);
                    snprintf(g_proj.theme_from, sizeof g_proj.theme_from, "menu");
                    apply_project(w);
                }
            if (n == 0)
                ImGui::TextDisabled("(no themes yet)");
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q"))
            *quit = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Frame times", "Ctrl+Shift+F", &g_show_times);
        if (ImGui::MenuItem("Reset layout"))
            g_reset_layout = true;
        ImGui::Separator();
        ImGui::MenuItem("ImGui demo", nullptr, &g_show_demo);
        ImGui::EndMenu();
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

void panels()
{
    if (ImGui::Begin("Tree")) {
        ImGui::SeparatorText("Project");
        ImGui::TextWrapped("game root: %s", g_have_root ? g_proj.root : "(none - Project > Game root...)");
        ImGui::TextDisabled("from %s", g_proj.root_from[0] ? g_proj.root_from : "nowhere");
        ImGui::TextWrapped("theme: %s", g_proj.theme);
        ImGui::TextDisabled("from %s", g_proj.theme_from);
        if (!g_to_open.empty()) {
            ImGui::SeparatorText("To open");
            for (const std::string &p : g_to_open)
                ImGui::BulletText("%s", p.c_str());
            ImGui::TextDisabled("clips open here from step 1");
        }
    }
    ImGui::End();

    if (ImGui::Begin("Preview")) {
        /* the canvas, drawn by the port into its own target and shown as an
         * image - the path every preview takes from step 1 */
        ImVec2 avail = ImGui::GetContentRegionAvail();
        int cw = 640, ch = 480;
        ezGetCanvas(&cw, &ch);
        float s = avail.x / cw < avail.y / ch ? avail.x / cw : avail.y / ch;
        if (s > 0.05f && ezCanvasTargetBegin(g_preview, cw, ch)) {
            ezDrawText(16, 16, "NO CLIP OPEN", 0xff808080);
            ezCanvasTargetEnd();
            bool top_down = ezCanvasTargetTopDown() != 0;
            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + (avail.x - cw * s) * 0.5f,
                                       ImGui::GetCursorPosY() + (avail.y - ch * s) * 0.5f));
            ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezCanvasTargetGL(g_preview)),
                         ImVec2(cw * s, ch * s),
                         top_down ? ImVec2(0, 0) : ImVec2(0, 1),
                         top_down ? ImVec2(1, 1) : ImVec2(1, 0));
        }
    }
    ImGui::End();

    if (ImGui::Begin("Timeline"))
        ImGui::TextDisabled("layers and keys - step 1");
    ImGui::End();
    if (ImGui::Begin("Properties"))
        ImGui::TextDisabled("the selected key - step 2");
    ImGui::End();
}

} // namespace

int main(int argc, char **argv)
{
    const char *root_arg = nullptr, *theme_arg = nullptr, *shot = nullptr;
    int frames = -1;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--root") && i + 1 < argc)            root_arg = argv[++i];
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc)      theme_arg = argv[++i];
        else if (!strcmp(argv[i], "--config-dir") && i + 1 < argc) ez2_cfgdir_set(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc)     frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc)       shot = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            puts("ez2edit [--root GAME] [--theme DIR] [--config-dir DIR] [PATH...]\n"
                 "        [--frames N --shot OUT.bmp]");
            return 0;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "ez2edit: unknown option %s\n", argv[i]);
            return 2;
        } else {
            g_to_open.push_back(argv[i]);
        }
    }

    ez2_project_resolve(&g_proj, root_arg, theme_arg);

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
    ImGui_ImplSDL3_InitForOpenGL(win, ezPlatformGLContext());
    ImGui_ImplOpenGL3_Init("#version 330");
    ezPlatformSetEventHook(event_hook, nullptr);
    g_preview = ezCanvasTargetNew();

    bool quit = false;
    int done = 0;
    g_quiet_frames = 3;
    while (!quit) {
        /* nothing moving and nothing arrived: sleep on the queue */
        if (frames < 0 && !g_show_times && g_quiet_frames <= 0)
            SDL_WaitEventTimeout(nullptr, 500);
        ezBeginFrame();                      /* pumps (hook -> ImGui) and clears */
        if (ezPlatformQuitRequested())
            break;
        if (g_quiet_frames > 0)
            g_quiet_frames--;
        {
            Uint64 now = SDL_GetTicksNS();
            if (g_last_ns)
                g_times[g_times_at] = (float)((now - g_last_ns) / 1e6);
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
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_F, ImGuiInputFlags_RouteGlobal))
            g_show_times = !g_show_times;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Q, ImGuiInputFlags_RouteGlobal))
            quit = true;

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
        panels();
        if (g_show_times)
            frame_times();
        if (g_show_demo)
            ImGui::ShowDemoWindow(&g_show_demo);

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
        ezEndFrame();
        done++;
        if (frames >= 0 && done >= frames) {
            if (shot)
                printf("ez2edit: shot %s %s\n", shot, ezScreenShot(shot) ? "written" : "FAILED");
            quit = true;
        }
        ezPresent();
    }

    ezCanvasTargetFree(g_preview);
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();                 /* writes the layout */
    ezPlatformShutdown();
    printf("ez2edit: %d frames%s%s\n", done, g_ini_path.empty() ? "" : ", layout in ",
           g_ini_path.c_str());
    return 0;
}
