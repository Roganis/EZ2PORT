/* The screen composer (EZ2EDIT-ROADMAP.md step 7a).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A screen's layout edited on the port's own picture of it - the browser's
 * screen.html, natively. The picture and its draw list come from a CHILD
 * ez2play (`--shot ... --shot-draws ... --shot-exit`, core/screens.c's
 * command line), run in the background so the editor never waits on it;
 * the draw list is where the hit boxes come from, so a role's box is
 * exactly where the port put it. Click a box to pick its role, drag it (or
 * nudge it with the arrows, Shift for 10) and the role's x / y go into the
 * THEME's copy of the manifest - the offset or the position, as the role
 * table says - and the screen is shot again. The table re-points a role's
 * path (typed, or picked from the game's files), sets its x / y / anchor,
 * plays a sound role, resets what the theme set; a picture dropped on a
 * texture or sound row replaces that file in the theme. Hold "original"
 * to see the screen without the theme, or keep it below. "Launch here"
 * runs the real game on the screen in its own window - still the final
 * check - and a running one re-reads the manifest when a save lands
 * (its "manifest:" lines are shown).
 *
 * Step 7b replaces the child with the session running in-process.
 */
#include "editor.h"

#include "imgui_internal.h"                 /* ImRect */

#include "../core/assets.h"
#include "../core/screens.h"
extern "C" {
#include "../../../scene/scenehost.h"
}

extern "C" int g_screen_relays;          /* tools/ez2play/screens.c */
#include "../../../ez2/cfgdir.h"
#include "../../../ez2/vfs.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <strings.h>

namespace {

struct Box { std::string section; std::vector<std::array<float, 8>> quads; int ax = 0, ay = 0; };
struct Shot {
    long gen = -1;
    EzTexture *tex = nullptr;
    unsigned gl = 0;               /* the live target instead of a picture */
    bool gl_topdown = true;
    int w = 0, h = 0;
    std::vector<Box> boxes;
    std::string err;
};

std::map<std::string, Shot> g_shots;         /* by name|themed|wide */
long g_gen = 0;                              /* bumped on every theme write */
std::string g_name = "title";
bool g_open_asked = false;
bool g_themed = true, g_wide = false, g_beside = false, g_hold = false;

ez2_screen_info g_info{};
bool g_info_ok = false;
long g_info_gen = -1;
std::string g_info_name;
std::map<std::string, std::array<char, 512>> g_path_buf;
std::map<std::string, std::array<char, 32>> g_x_buf, g_y_buf;

std::string g_sel;
bool g_drag = false;
ImVec2 g_d0;
int g_dx = 0, g_dy = 0;
int g_nx = 0, g_ny = 0;                      /* a nudge collecting */
uint64_t g_nudge_at = 0;

/* the child taking a shot */
SDL_Process *g_proc = nullptr;
SDL_IOStream *g_proc_io = nullptr;
std::string g_proc_key, g_proc_bmp, g_proc_draws, g_proc_log;
uint64_t g_proc_t0 = 0;
int g_proc_estimate = 1;

/* live: the session in-process (ui/live.cpp) */
bool g_live = true, g_play = true;
int  g_seek = -1;                            /* a frame to reach by replaying */
Shot g_live_shot;
int  g_live_boxes_at = -2;
bool g_live_themed = true;
/* after a save: did the running screen re-lay itself? */
int g_check_frame = -1;
int g_check_relays = 0;

ImRect g_panel, g_pic;
float g_pic_scale = 1;
std::map<std::string, ImRect> g_rows;
std::string g_pick_for;
char g_pick_q[128];
std::vector<std::string> g_pick_list;
std::string g_note;                          /* the launched game's last manifest line */
uint64_t g_note_at = 0;
EzSound *g_sound = nullptr;

std::string base_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

std::string screens_dir() { return base_dir() + "screens"; }

std::string scratch_dir()
{
    const char *cfg = ez2_cfgdir();
    std::string d = std::string(cfg ? cfg : ".") + "/ez2edit/screens/";
    ez2_vfs_makedirs((d + "x").c_str());
    return d;
}

std::string key_of(const std::string &name, bool themed, bool wide)
{
    return name + "|" + (themed ? "1" : "0") + (wide ? "|wide" : "");
}

void live_restart();

/* ---- the roles ---- */

void load_info()
{
    if (g_info_ok && g_info_name == g_name && g_info_gen == g_gen)
        return;
    if (g_info_ok)
        ez2_screen_info_free(&g_info);
    g_info_ok = ez2_screen_roles(screens_dir().c_str(), editor().theme.c_str(), g_name.c_str(), &g_info) != 0;
    g_info_name = g_name;
    g_info_gen = g_gen;
    g_path_buf.clear();
    g_x_buf.clear();
    g_y_buf.clear();
    for (int i = 0; g_info_ok && i < g_info.nroles; i++) {
        const ez2_screen_role &r = g_info.roles[i];
        snprintf(g_path_buf[r.section].data(), 512, "%s", r.path);
        if (r.has_xy) {
            snprintf(g_x_buf[r.section].data(), 32, "%g", r.x);
            snprintf(g_y_buf[r.section].data(), 32, "%g", r.y);
        } else {
            g_x_buf[r.section][0] = 0;
            g_y_buf[r.section][0] = 0;
        }
    }
}

const ez2_screen_role *role(const std::string &section)
{
    for (int i = 0; g_info_ok && i < g_info.nroles; i++)
        if (section == g_info.roles[i].section)
            return &g_info.roles[i];
    return nullptr;
}

const Box *box_of(const Shot *s, const std::string &section)
{
    for (auto &b : s->boxes)
        if (b.section == section)
            return &b;
    return nullptr;
}

/* where x / y say it is now: the theme's or the manifest's value, else the
 * drawn position for an absolute role, else no offset */
void current(const ez2_screen_role *r, const Shot *s, int *x, int *y)
{
    const Box *b = s ? box_of(s, r->section) : nullptr;
    if (r->has_xy) {
        *x = (int)lrint(r->x);
        *y = (int)lrint(r->y);
    } else if (r->absolute && b) {
        *x = b->ax;
        *y = b->ay;
    } else {
        *x = *y = 0;
    }
}

/* the running screen to the frame it is on, from a fresh start: what a
 * change the screen's watcher cannot re-lay needs - a scene is opened once,
 * when the screen starts */
void replay_here()
{
    int to = live_frame();
    live_restart();
    g_seek = to;
    g_check_frame = -1;
}

bool save(const std::vector<ez2_screen_change> &ch)
{
    char err[700];
    bool scene = false;
    for (const auto &c : ch)
        scene |= !strcmp(c.section, EZ2_SCENE_SECTION);
    if (!ez2_screen_save(screens_dir().c_str(), editor().theme.c_str(), g_name.c_str(), ch.data(), (int)ch.size(),
                         err, sizeof err)) {
        say(err, true);
        return false;
    }
    g_gen++;
    if (g_live && live_running()) {
        /* the running screen's watcher re-reads the manifest on its next
         * frame; whether the role moved says if it re-laid itself */
        g_check_frame = live_frame();
        g_check_relays = g_screen_relays;
        if (!g_play || scene)
            replay_here();              /* paused, or a scene: the exact frame again */
        say("saved into the theme's screens/" + std::string(g_info.manifest));
    } else {
        say("saved into the theme's screens/" + std::string(g_info.manifest) + " - shooting it again");
    }
    if (editor().launched)
        g_note_at = SDL_GetTicksNS() + 1200000000ull;   /* the running game re-reads it */
    return true;
}

void save_xy(const std::string &section, int x, int y)
{
    char xs[32], ys[32];
    snprintf(xs, sizeof xs, "%d", x);
    snprintf(ys, sizeof ys, "%d", y);
    save({ { section.c_str(), "x", xs }, { section.c_str(), "y", ys } });
}

/* ---- the child ---- */

void finish_shot()
{
    int code = -1;
    if (!g_proc || !SDL_WaitProcess(g_proc, false, &code)) {
        if (g_proc && SDL_GetTicksNS() - g_proc_t0 > 120000000000ull) {
            SDL_KillProcess(g_proc, true);             /* two minutes: it is stuck */
            SDL_WaitProcess(g_proc, true, &code);
            code = -2;
        } else {
            return;
        }
    }
    SDL_DestroyProcess(g_proc);
    g_proc = nullptr;
    if (g_proc_io)
        SDL_CloseIO(g_proc_io);
    g_proc_io = nullptr;
    Shot &s = g_shots[g_proc_key];
    if (s.tex)
        ezTextureFree(s.tex);
    s = Shot();
    s.gen = g_gen;
    SDL_Surface *bmp = SDL_LoadBMP(g_proc_bmp.c_str());
    if (!bmp) {
        size_t n = 0;
        char *log = (char *)SDL_LoadFile(g_proc_log.c_str(), &n);
        std::string tail = log ? std::string(log, n) : std::string();
        SDL_free(log);
        if (tail.size() > 600)
            tail = tail.substr(tail.size() - 600);
        char head[200];
        snprintf(head, sizeof head, "no picture (%s after %.1f s)\n", code == -2 ? "timed out" : "exit",
                 (double)(SDL_GetTicksNS() - g_proc_t0) / 1e9);
        s.err = head + tail;
        return;
    }
    SDL_Surface *c = SDL_ConvertSurface(bmp, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(bmp);
    if (c) {
        std::vector<unsigned char> px((size_t)c->w * c->h * 4);
        for (int y = 0; y < c->h; y++)
            memcpy(&px[(size_t)y * c->w * 4], (unsigned char *)c->pixels + (size_t)y * c->pitch, (size_t)c->w * 4);
        s.tex = ezTextureFromPixels(px.data(), c->w, c->h);
        s.w = c->w;
        s.h = c->h;
        SDL_DestroySurface(c);
    }
    /* the hit boxes: the draws' textures are taken relative to the theme,
     * the root or the HD pack */
    ez2_screen_info info;
    if (ez2_screen_roles(screens_dir().c_str(), editor().theme.c_str(), g_proc_key.substr(0, g_proc_key.find('|')).c_str(),
                         &info)) {
        std::string hd = base_dir() + "hd";
        const char *bases[] = { editor().theme.c_str(), editor().root.c_str(), hd.c_str() };
        ez2_screen_box *b = nullptr;
        int n = ez2_screen_boxes(&info, g_proc_draws.c_str(), bases, 3, &b);
        for (int i = 0; i < n; i++) {
            Box x;
            x.section = b[i].section;
            x.ax = b[i].anchor[0];
            x.ay = b[i].anchor[1];
            for (int q = 0; q < b[i].nquads; q++) {
                std::array<float, 8> a;
                memcpy(a.data(), b[i].quads[q], sizeof(float) * 8);
                x.quads.push_back(a);
            }
            s.boxes.push_back(x);
        }
        ez2_screen_boxes_free(b, n);
        ez2_screen_info_free(&info);
    }
    printf("ez2edit: shot %s in %.1f s, %zu roles drawn\n", g_proc_key.c_str(),
           (double)(SDL_GetTicksNS() - g_proc_t0) / 1e9, s.boxes.size());
}

void start_shot(const std::string &name, bool themed, bool wide)
{
    Editor &ed = editor();
    std::string key = key_of(name, themed, wide);
    if (g_proc)
        return;
    Shot &s = g_shots[key];
    if (ed.exe.empty()) {
        s = Shot();
        s.gen = g_gen;
        s.err = "no game executable to shoot with: set EZ2_EXE, or put EZ2AC_Unpacked.exe in the game root";
        return;
    }
    std::string dir = scratch_dir(), stem = dir + name + (themed ? "-1" : "-0") + (wide ? "-wide" : "");
    g_proc_bmp = stem + ".bmp";
    g_proc_draws = stem + ".jsonl";
    g_proc_log = stem + ".log";
    remove(g_proc_bmp.c_str());
    remove(g_proc_draws.c_str());
    std::string play = base_dir() + "ez2play";
#ifdef _WIN32
    play += ".exe";
#endif
    const char *argv[64];
    char buf[2048];
    ez2_screen_argv(play.c_str(), ed.exe.c_str(), ed.root.c_str(), themed ? ed.theme.c_str() : nullptr, name.c_str(),
                    0, g_proc_bmp.c_str(), g_proc_draws.c_str(), wide, argv, 64, buf, sizeof buf);
    SDL_Environment *env = SDL_CreateEnvironment(true);
    SDL_SetEnvironmentVariable(env, "SDL_VIDEODRIVER", "offscreen", true);
    SDL_SetEnvironmentVariable(env, "SDL_AUDIODRIVER", "dummy", true);
    g_proc_io = SDL_IOFromFile(g_proc_log.c_str(), "w");
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)argv);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    if (g_proc_io) {
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_POINTER, g_proc_io);
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    }
    g_proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    g_proc_key = key;
    g_proc_t0 = SDL_GetTicksNS();
    const ez2_screen_recipe *r = ez2_screen_recipe_find(name.c_str());
    g_proc_estimate = r ? r->estimate : 1;
    if (!g_proc) {
        if (g_proc_io) SDL_CloseIO(g_proc_io);
        g_proc_io = nullptr;
        s = Shot();
        s.gen = g_gen;
        s.err = std::string("cannot run ez2play: ") + SDL_GetError();
    }
}

/* the shots this view needs, one at a time: the picture first */
void want_shots()
{
    finish_shot();
    if (g_proc)
        return;
    std::string k = key_of(g_name, g_themed, g_wide);
    if (!(g_live && !g_wide) && g_shots[k].gen != g_gen) {
        start_shot(g_name, g_themed, g_wide);
        return;
    }
    if ((g_beside || g_hold) && g_themed) {
        std::string o = key_of(g_name, false, g_wide);
        if (g_shots[o].gen != g_gen)
            start_shot(g_name, false, g_wide);
    }
}

/* ---- the picture ---- */

bool in_quad(const std::array<float, 8> &q, float x, float y)
{
    int s = 0;
    for (int i = 0; i < 4; i++) {
        float ax = q[i * 2], ay = q[i * 2 + 1], bx = q[(i + 1) % 4 * 2], by = q[(i + 1) % 4 * 2 + 1];
        float c = (bx - ax) * (y - ay) - (by - ay) * (x - ax);
        if (c != 0) {
            int sg = c > 0 ? 1 : -1;
            if (!s) s = sg;
            else if (sg != s) return false;
        }
    }
    return true;
}

std::string hit(const Shot *s, float x, float y)
{
    std::string found;
    float area = 1e9f;
    for (auto &b : s->boxes)
        for (auto &q : b.quads)
            if (in_quad(q, x, y)) {
                float x0 = std::min({ q[0], q[2], q[4], q[6] }), x1 = std::max({ q[0], q[2], q[4], q[6] });
                float y0 = std::min({ q[1], q[3], q[5], q[7] }), y1 = std::max({ q[1], q[3], q[5], q[7] });
                float a = (x1 - x0) * (y1 - y0);
                if (a < area) {
                    area = a;
                    found = b.section;
                }
            }
    return found;
}

void picture(const Shot *s, const Shot *orig, float scale)
{
    const Shot *show = g_hold && orig && orig->tex ? orig : s;
    if (!show || (!show->tex && !show->gl)) {
        ImGui::Dummy(ImVec2(640 * scale, 480 * scale));
        return;
    }
    ImVec2 p0 = ImGui::GetCursorScreenPos(), sz(show->w * scale, show->h * scale);
    if (show->tex)
        ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(show->tex)), sz);
    else
        ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)show->gl), sz,
                     show->gl_topdown ? ImVec2(0, 0) : ImVec2(0, 1), show->gl_topdown ? ImVec2(1, 1) : ImVec2(1, 0));
    g_pic = ImRect(p0, ImVec2(p0.x + sz.x, p0.y + sz.y));
    g_pic_scale = scale;
    if (g_hold || g_wide)                    /* the boxes are design space: not at 16:9 */
        return;
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("##canvas", sz);
    spot_item("screen-canvas");
    ImVec2 m = ImGui::GetIO().MousePos;
    float cx = (m.x - p0.x) / scale, cy = (m.y - p0.y) / scale;
    if (ImGui::IsItemActivated()) {
        g_sel = hit(s, cx, cy);
        g_drag = !g_sel.empty();
        g_d0 = ImVec2(cx, cy);
        g_dx = g_dy = 0;
    }
    if (g_drag && ImGui::IsItemActive()) {
        g_dx = (int)lrintf(cx - g_d0.x);
        g_dy = (int)lrintf(cy - g_d0.y);
    }
    if (g_drag && ImGui::IsItemDeactivated()) {
        g_drag = false;
        const ez2_screen_role *r = role(g_sel);
        if (r && (g_dx || g_dy)) {
            int x, y;
            current(r, s, &x, &y);
            std::string sec = g_sel;
            save_xy(sec, x + g_dx, y + g_dy);
        }
        g_dx = g_dy = 0;
    }
    /* the boxes */
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(p0, g_pic.Max, true);
    for (auto &b : s->boxes) {
        bool on = b.section == g_sel;
        float dx = on ? (float)(g_dx + g_nx) : 0, dy = on ? (float)(g_dy + g_ny) : 0;
        for (auto &q : b.quads) {
            ImVec2 pts[4];
            for (int i = 0; i < 4; i++)
                pts[i] = ImVec2(p0.x + (q[i * 2] + dx) * scale, p0.y + (q[i * 2 + 1] + dy) * scale);
            if (on)
                dl->AddConvexPolyFilled(pts, 4, IM_COL32(255, 204, 51, 30));
            dl->AddPolyline(pts, 4, on ? IM_COL32(255, 204, 51, 255) : IM_COL32(120, 200, 255, 115),
                            ImDrawFlags_Closed, on ? 2.0f : 1.0f);
        }
        if (on) {
            const ez2_screen_role *r = role(b.section);
            int x = 0, y = 0;
            if (r)
                current(r, s, &x, &y);
            char t[300];
            if (g_dx || g_dy || g_nx || g_ny)
                snprintf(t, sizeof t, "%s  %d,%d  -> %d,%d", b.section.c_str(), x, y, x + g_dx + g_nx, y + g_dy + g_ny);
            else
                snprintf(t, sizeof t, "%s  %d,%d", b.section.c_str(), x, y);
            float tx = std::max(2.0f, std::min((float)b.ax + dx, 420.0f)), ty = std::max(12.0f, (float)b.ay + dy - 4);
            dl->AddText(ImVec2(p0.x + tx * scale, p0.y + ty * scale - 13), IM_COL32(255, 204, 51, 255), t);
        }
    }
    dl->PopClipRect();
}

/* arrows nudge the picked role, Shift by 10; it is saved once they stop */
void nudge_keys()
{
    if (g_sel.empty() || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) ||
        ImGui::GetIO().WantTextInput)
        return;
    const struct { ImGuiKeyChord k; int x, y; } keys[] = {
        { ImGuiKey_LeftArrow, -1, 0 }, { ImGuiKey_RightArrow, 1, 0 }, { ImGuiKey_UpArrow, 0, -1 },
        { ImGuiKey_DownArrow, 0, 1 },
        { ImGuiMod_Shift | ImGuiKey_LeftArrow, -10, 0 }, { ImGuiMod_Shift | ImGuiKey_RightArrow, 10, 0 },
        { ImGuiMod_Shift | ImGuiKey_UpArrow, 0, -10 }, { ImGuiMod_Shift | ImGuiKey_DownArrow, 0, 10 },
    };
    for (auto &k : keys)
        if (ImGui::Shortcut(k.k, ImGuiInputFlags_Repeat | ImGuiInputFlags_RouteFocused)) {
            g_nx += k.x;
            g_ny += k.y;
            g_nudge_at = SDL_GetTicksNS();
        }
}

void nudge_settle(const Shot *s)
{
    if ((g_nx || g_ny) && SDL_GetTicksNS() - g_nudge_at > 400000000ull) {
        const ez2_screen_role *r = role(g_sel);
        if (r) {
            int x, y;
            current(r, s, &x, &y);
            std::string sec = g_sel;
            save_xy(sec, x + g_nx, y + g_ny);
        }
        g_nx = g_ny = 0;
    }
}

/* ---- the table ---- */

std::vector<std::string> exts_of(const char *kind)
{
    if (!strcmp(kind, "clip")) return { ".str" };
    if (!strcmp(kind, "texture")) return { ".abm", ".bmp" };
    if (!strcmp(kind, "sound")) return { ".ssf", ".wav" };
    if (!strcmp(kind, "movie")) return { ".spv" };
    return {};
}

bool has_ci(const char *s, const char *t)
{
    std::string a(s), b(t);
    for (auto &c : a) c = (char)tolower((unsigned char)c);
    for (auto &c : b) c = (char)tolower((unsigned char)c);
    return a.find(b) != std::string::npos;
}

void pick_popup()
{
    if (!ImGui::BeginPopup("##pick"))
        return;
    const ez2_screen_role *r = role(g_pick_for);
    if (g_pick_for == EZ2_SCENE_SECTION) {
        /* a scene: the theme's own EZ2SKIN projects, not the game's files */
        static char files[256][512];
        int n = ez2_screen_scene_files(editor().theme.c_str(), files, 256), shown = 0;
        ImGui::Text("a scene behind %s: an EZ2SKIN project in the theme", g_info.name);
        ImGui::SetNextItemWidth(420);
        ImGui::InputTextWithHint("##pq", "filter", g_pick_q, sizeof g_pick_q);
        spot_item("pick-filter");
        ImGui::BeginChild("##pl", ImVec2(420, 200));
        for (int i = 0; i < n; i++) {
            if (g_pick_q[0] && !has_ci(files[i], g_pick_q))
                continue;
            if (ImGui::Selectable(files[i])) {
                std::string v = files[i];
                save({ { EZ2_SCENE_SECTION, "path", v.c_str() } });
                ImGui::CloseCurrentPopup();
            }
            if (shown < 5)
                spot_item(("pick-item:" + std::to_string(shown)).c_str());
            shown++;
        }
        if (n == 0)
            ImGui::TextWrapped("no .ez2.json or .ez2pack in the theme yet: save a project from "
                               "EZ2SKIN's editor into its scenes/ folder");
        ImGui::EndChild();
        ImGui::EndPopup();
        return;
    }
    if (!r) {
        ImGui::EndPopup();
        return;
    }
    ImGui::Text("a %s for %s", r->kind, r->section);
    ImGui::SetNextItemWidth(420);
    if (ImGui::InputTextWithHint("##pq", "filter", g_pick_q, sizeof g_pick_q) || ImGui::IsWindowAppearing())
        g_pick_list = tree_files(exts_of(r->kind), g_pick_q, 400);
    spot_item("pick-filter");
    ImGui::BeginChild("##pl", ImVec2(420, 300));
    for (size_t i = 0; i < g_pick_list.size(); i++) {
        if (ImGui::Selectable(g_pick_list[i].c_str())) {
            std::string sec = g_pick_for, v = g_pick_list[i];
            save({ { sec.c_str(), "path", v.c_str() } });
            ImGui::CloseCurrentPopup();
        }
        if (i < 5)
            spot_item(("pick-item:" + std::to_string(i)).c_str());
    }
    ImGui::EndChild();
    ImGui::EndPopup();
}

void table(const Shot *s)
{
    Editor &ed = editor();
    g_rows.clear();
    if (!g_info_ok) {
        ImGui::TextDisabled("%s has no manifest - nothing to lay out", g_name.c_str());
        return;
    }
    if (!ImGui::BeginTable("##roles", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                           ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable, ImVec2(0, -ImGui::GetTextLineHeightWithSpacing() * 2)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("role", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("kind", ImGuiTableColumnFlags_WidthFixed, 110);
    ImGui::TableSetupColumn("path", ImGuiTableColumnFlags_WidthStretch, 2.0f);
    ImGui::TableSetupColumn("x", ImGuiTableColumnFlags_WidthFixed, 56);
    ImGui::TableSetupColumn("y", ImGuiTableColumnFlags_WidthFixed, 56);
    ImGui::TableSetupColumn("anchor", ImGuiTableColumnFlags_WidthFixed, 90);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 80);
    ImGui::TableHeadersRow();
    struct Change { std::string sec, key, val; bool set; };
    std::vector<Change> todo;                   /* applied after the table: a save reloads the roles */
    std::string reset_sec;
    for (int i = 0; i < g_info.nroles; i++) {
        const ez2_screen_role &r = g_info.roles[i];
        const Box *b = s ? box_of(s, r.section) : nullptr;
        std::string sec = r.section;
        ImGui::PushID(i);
        ImGui::TableNextRow();
        if (sec == g_sel)
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(90, 70, 20, 160));
        ImGui::TableNextColumn();
        float row_top = ImGui::GetCursorScreenPos().y;
        if (ImGui::Selectable(r.role, sec == g_sel))
            g_sel = sec;
        spot_item(("role:" + sec).c_str());
        if (r.theme_keys[0]) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "theme: %s", r.theme_keys);
        }
        if (r.movable && !b && !g_wide && s && s->tex) {
            ImGui::SameLine();
            ImGui::TextDisabled("not drawn");
        }
        ImGui::TableNextColumn();
        ImGui::Text("%s%s", r.kind, r.absolute ? " (pos)" : r.movable ? " (offset)" : "");
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-44);
        if (r.inherited)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.55f, 0.65f, 1));
        ImGui::InputText("##path", g_path_buf[sec].data(), 512);
        if (r.inherited)
            ImGui::PopStyleColor();
        spot_item(("path:" + sec).c_str());
        if (ImGui::IsItemHovered() && r.inherited)
            ImGui::SetTooltip("from the pattern role");
        if (ImGui::IsItemDeactivatedAfterEdit())
            todo.push_back({ sec, "path", g_path_buf[sec].data(), true });
        ImGui::SameLine();
        if (ImGui::SmallButton("pick")) {
            g_pick_for = sec;
            const char *p = r.path, *e = strrchr(p, '\\') ? strrchr(p, '\\') : strrchr(p, '/');
            std::string folder;
            if (e) {
                std::string head(p, e);
                size_t k = head.find_last_of("/\\");
                folder = k == std::string::npos ? head : head.substr(k + 1);
            }
            snprintf(g_pick_q, sizeof g_pick_q, "%s", folder.c_str());
            ImGui::OpenPopup("##pick");
        }
        spot_item(("pick:" + sec).c_str());
        pick_popup();
        for (int k = 0; k < 2; k++) {
            ImGui::TableNextColumn();
            if (!r.movable)
                continue;
            char hint[32] = "0";
            if (r.absolute && b)
                snprintf(hint, sizeof hint, "%d", k ? b->ay : b->ax);
            auto &buf = k ? g_y_buf[sec] : g_x_buf[sec];
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint(k ? "##y" : "##x", hint, buf.data(), buf.size(),
                                     ImGuiInputTextFlags_CharsScientific);
            spot_item(((k ? "y:" : "x:") + sec).c_str());
            if (ImGui::IsItemDeactivatedAfterEdit())
                todo.push_back({ sec, k ? "y" : "x", buf.data(), buf[0] != 0 });
        }
        ImGui::TableNextColumn();
        if (r.movable) {
            static const char *const names[] = { "(code's)", "left", "center", "right", "cover" };
            int cur = 0;
            for (int k = 1; k < 5; k++)
                if (!strcmp(r.anchor, names[k]))
                    cur = k;
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##anchor", names[cur])) {
                for (int k = 0; k < 5; k++) {
                    if (ImGui::Selectable(names[k], k == cur) && k != cur)
                        todo.push_back({ sec, "anchor", names[k], k != 0 });
                    spot_item(("anchor-" + std::string(names[k]) + ":" + sec).c_str());
                }
                ImGui::EndCombo();
            }
            spot_item(("anchor:" + sec).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("widescreen anchor (--wide): where the role sits when the canvas is wider than 640");
        }
        ImGui::TableNextColumn();
        if (!strcmp(r.kind, "sound") && r.path[0] && !r.pattern) {
            if (ImGui::SmallButton(">")) {
                if (g_sound) {
                    ezSoundStop(g_sound);
                    ezSoundFree(g_sound);
                }
                g_sound = ezSoundLoad(r.path);   /* the theme's copy when it has one */
                if (g_sound)
                    ezSoundPlay(g_sound, 0);
            }
            spot_item(("play:" + sec).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("play it (the theme's copy when it has one)");
            ImGui::SameLine();
        }
        if (r.theme_keys[0]) {
            if (ImGui::SmallButton("reset"))
                reset_sec = sec;
            spot_item(("reset:" + sec).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("drop the theme's values for this role");
        }
        float row_bottom = ImGui::GetItemRectMax().y;
        g_rows[sec] = ImRect(ImVec2(g_panel.Min.x, row_top), ImVec2(g_panel.Max.x, std::max(row_bottom, row_top + 18)));
        ImGui::PopID();
    }
    ImGui::EndTable();
    for (auto &t : todo)
        save({ { t.sec.c_str(), t.key.c_str(), t.set ? t.val.c_str() : nullptr } });
    if (!reset_sec.empty()) {
        ez2_screen_reset(screens_dir().c_str(), ed.theme.c_str(), g_name.c_str(), reset_sec.c_str());
        g_gen++;
        say("the theme's values for " + reset_sec + " dropped");
        if (reset_sec == EZ2_SCENE_SECTION && g_live && live_running())
            replay_here();
    }
    /* A THEME'S SCENE (SCENE-RENDERER.md): the one role a theme adds */
    bool has_scene = false;
    for (int i = 0; i < g_info.nroles; i++)
        has_scene |= !strcmp(g_info.roles[i].kind, "scene");
    if (g_info.scene_ok && !has_scene && !ed.theme.empty()) {
        if (ImGui::SmallButton("+ a scene behind this screen")) {
            g_pick_for = EZ2_SCENE_SECTION;
            g_pick_q[0] = 0;
            ImGui::OpenPopup("##pick");
        }
        spot_item("add-scene");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("an EZ2SKIN project from the theme, drawn behind the screen in place of its "
                              "background (players see it with Scenes = on)");
        pick_popup();
    }
    if (has_scene && ez2_scene_library_state() == 0)
        ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1),
                           "no scene library: put libez2embed (EZ2SKIN's ez_embed) beside ez2play, "
                           "or name it in EZ2_EMBED_LIB, to see the scene");
    if (g_info.theme_has)
        ImGui::TextDisabled("theme copy: %s", g_info.theme_file);
    else
        ImGui::TextDisabled("the theme has no copy of screens/%s yet - the first move writes one", g_info.manifest);
    if (g_info.unknown[0])
        ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1), "ignored by the port (not roles of this screen): %s", g_info.unknown);
}

/* the launched game's last "manifest:" line, a moment after a save */
void launch_note()
{
    if (!g_note_at || SDL_GetTicksNS() < g_note_at)
        return;
    g_note_at = 0;
    const char *cfg = ez2_cfgdir();
    size_t n = 0;
    char *log = (char *)SDL_LoadFile((std::string(cfg ? cfg : ".") + "/ez2edit/launch.log").c_str(), &n);
    if (!log)
        return;
    std::string text(log, n), last;
    SDL_free(log);
    size_t at = 0;
    while (at < text.size()) {
        size_t e = text.find('\n', at);
        std::string line = text.substr(at, e == std::string::npos ? std::string::npos : e - at);
        if (!line.compare(0, 9, "manifest:") || !line.compare(0, 6, "theme:"))
            last = line;
        at = e == std::string::npos ? text.size() : e + 1;
    }
    if (!last.empty())
        g_note = "launched game: " + last;
}

/* ---- the live session ---- */

bool g_live_started = false;                 /* auto-start once per screen / theme choice */

void live_restart()
{
    g_live_themed = g_themed;
    g_live_started = true;
    live_start(g_name, g_themed);
    g_live_boxes_at = -2;
}

void live_update()
{
    ImGuiIO &io = ImGui::GetIO();
    if (!g_live || g_wide) {
        if (live_running())
            live_stop();
        g_live_started = false;
        return;
    }
    if (!g_live_started || (live_running() && (live_name() != g_name || g_live_themed != g_themed)) ||
        (!live_running() && (live_name() != g_name || g_live_themed != g_themed)))
        live_restart();
    if (g_seek >= 0) {
        if (g_seek < live_frame() || !live_running())
            live_restart();
        live_step(g_seek - live_frame(), 25.0);   /* a few a pass: the editor stays live */
        if (live_frame() >= g_seek || !live_running())
            g_seek = -1;
    } else if (g_play) {
        live_play(io.DeltaTime);
    }
    if (g_check_frame >= 0 && g_seek < 0) {
        /* playing: the screen's own watcher re-reads a manifest it loaded
         * every 30 frames; one that reads its layout once (or a theme copy
         * that did not exist when it started) is run again to this frame */
        if (g_screen_relays != g_check_relays) {
            printf("ez2edit: live %s re-laid itself at frame %d\n", g_name.c_str(), live_frame());
            say("re-laid live at frame " + std::to_string(live_frame()));
            g_check_frame = -1;
        } else if (live_frame() > g_check_frame + 40 || !g_play) {
            int to = live_frame();
            printf("ez2edit: live %s restarted to frame %d\n", g_name.c_str(), to);
            say("the screen reads that at its start: restarted to frame " + std::to_string(to));
            live_restart();
            g_seek = to;
            g_check_frame = -1;
        }
        g_live_boxes_at = -2;
    }
    /* the frame as a shot: its target, the boxes of what it drew */
    if (live_frame() != g_live_boxes_at) {
        g_live_boxes_at = live_frame();
        g_live_shot = Shot();
        g_live_shot.gen = g_gen;
        g_live_shot.gl = ezCanvasTargetGL(live_target());
        g_live_shot.gl_topdown = ezCanvasTargetTopDown() != 0;
        g_live_shot.w = 640;
        g_live_shot.h = 480;
        std::vector<ez2_screen_draw> d;
        for (auto &x : live_draws())
            d.push_back({ x.tex.c_str(), x.clip.c_str(), { x.xy[0], x.xy[1], x.xy[2], x.xy[3], x.xy[4], x.xy[5], x.xy[6], x.xy[7] } });
        std::string hd = base_dir() + "hd";
        const char *bases[] = { editor().theme.c_str(), editor().root.c_str(), hd.c_str() };
        load_info();
        ez2_screen_box *b = nullptr;
        int n = g_info_ok ? ez2_screen_boxes_from(&g_info, d.data(), (int)d.size(), bases, 3, &b) : 0;
        for (int i = 0; i < n; i++) {
            Box x;
            x.section = b[i].section;
            x.ax = b[i].anchor[0];
            x.ay = b[i].anchor[1];
            for (int q = 0; q < b[i].nquads; q++) {
                std::array<float, 8> a;
                memcpy(a.data(), b[i].quads[q], sizeof(float) * 8);
                x.quads.push_back(a);
            }
            g_live_shot.boxes.push_back(x);
        }
        ez2_screen_boxes_free(b, n);
    }
}

void live_bar()
{
    static const struct { const char *label, *spot; int ch; } buttons[] = {
        { "START", "live-start", EZ_IN_START }, { "COIN", "live-coin", EZ_IN_COIN },
        { "SERVICE", "live-service", EZ_IN_SERVICE }, { "TEST", "live-test", EZ_IN_TEST },
    };
    if (ImGui::SmallButton(g_play ? "Pause" : "Play"))
        g_play = !g_play;
    spot_item("live-play");
    ImGui::SameLine();
    if (ImGui::SmallButton("Step")) {
        g_play = false;
        live_step(1, 0);
    }
    spot_item("live-step");
    ImGui::SameLine();
    if (ImGui::SmallButton("Restart"))
        live_restart();
    spot_item("live-restart");
    ImGui::SameLine();
    ImGui::Text("frame %d", live_frame());
    ImGui::SameLine();
    static int go = 0;
    ImGui::SetNextItemWidth(80);
    ImGui::InputInt("##goto", &go, 0, 0);
    /* Enter goes there, the same number again too */
    if (ImGui::IsItemDeactivated() && go >= 0 &&
        (ImGui::IsItemDeactivatedAfterEdit() || ImGui::IsKeyPressed(ImGuiKey_Enter) ||
         ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))) {
        g_seek = go;
        g_play = false;
    }
    spot_item("live-goto");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("go to a frame: played again from the start if it is behind");
    for (auto &b : buttons) {
        ImGui::SameLine();
        if (ImGui::SmallButton(b.label))
            live_press(b.ch, 6);
        spot_item(b.spot);
    }
    ImGui::SameLine();
    bool mute = live_muted();
    if (ImGui::Checkbox("mute", &mute))
        live_mute(mute);
    spot_item("live-mute");
    if (!live_running() && g_live_started)
        ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "the session ended at frame %d - Restart runs it again", live_frame());
}

} // namespace

/* =========================================================================
 * the panel
 * ========================================================================= */

void screen_touch() { g_gen++; }
bool screen_busy()
{
    if (g_live && !g_wide)
        return g_seek >= 0 || g_check_frame >= 0 || g_proc != nullptr ||
               ((g_beside || g_hold) && g_themed && g_shots[key_of(g_name, false, false)].gen != g_gen);
    return g_proc != nullptr || g_shots[key_of(g_name, g_themed, g_wide)].gen != g_gen;
}
bool screen_animating() { return g_proc != nullptr || g_seek >= 0 || (g_live && g_play && live_running()); }

void screen_open(const char *name)
{
    ez2_screen_entry e[64];
    int n = ez2_screen_list(screens_dir().c_str(), e, 64);
    for (int i = 0; i < n; i++) {
        std::string stem(e[i].manifest, strlen(e[i].manifest) - 4);
        if (e[i].name == std::string(name) || stem == name) {
            g_name = e[i].name;
            g_sel.clear();
            g_open_asked = true;
            return;
        }
    }
    say(std::string("no screen composer for ") + name + " (it has no manifest)", true);
}

bool screen_contains(ImVec2 at) { return g_panel.Contains(at); }

void screen_drop(const std::vector<std::string> &files, ImVec2 at)
{
    Editor &ed = editor();
    for (auto &row : g_rows) {
        if (!row.second.Contains(at))
            continue;
        const ez2_screen_role *r = role(row.first);
        if (!r || (strcmp(r->kind, "texture") && strcmp(r->kind, "sound"))) {
            say("drop a picture on a texture row, or a sound on a sound row", true);
            return;
        }
        if (!r->path[0] || r->pattern) {
            say(std::string("this role names several files (") + r->path + ") - pick one in the tree to replace", true);
            return;
        }
        char msg[2600];
        bool ok = !strcmp(r->kind, "texture")
                ? ez2_asset_import_texture(ed.root.c_str(), ed.theme.c_str(), r->path, files[0].c_str(), assets_fit(),
                                           msg, sizeof msg)
                : ez2_asset_import_sound(ed.root.c_str(), ed.theme.c_str(), r->path, files[0].c_str(), msg, sizeof msg);
        assets_written(msg, ok);
        return;
    }
    say("drop on a texture or sound row of the table", true);
}

bool screen_point(float x, float y, ImVec2 *out)
{
    if (g_pic.GetWidth() <= 0)
        return false;
    *out = ImVec2(g_pic.Min.x + x * g_pic_scale, g_pic.Min.y + y * g_pic_scale);
    return true;
}

/* the shot on show: the live frame, or the child's picture */
const Shot *shown()
{
    if (g_live && !g_wide && live_frame() >= 0)
        return &g_live_shot;
    auto it = g_shots.find(key_of(g_name, g_themed, g_wide));
    return it == g_shots.end() ? nullptr : &it->second;
}
int screen_boxes() { const Shot *s = shown(); return s ? (int)s->boxes.size() : 0; }
const char *screen_selected() { return g_sel.c_str(); }
int screen_role_xy(const char *section, double *x, double *y)
{
    load_info();
    const ez2_screen_role *r = role(section);
    if (!r || !r->has_xy)
        return 0;
    *x = r->x;
    *y = r->y;
    return 1;
}
int screen_theme_has() { load_info(); return g_info_ok && g_info.theme_has; }
int screen_theme_key(const char *section, const char *key)
{
    load_info();
    const ez2_screen_role *r = role(section);
    if (!r)
        return 0;
    std::string keys = std::string(",") + r->theme_keys + ",";
    return keys.find(std::string(",") + key + ",") != std::string::npos;
}
int screen_has_original() { auto it = g_shots.find(key_of(g_name, false, g_wide)); return it != g_shots.end() && it->second.tex; }
/* a box's centre, in picture pixels */
bool screen_box_centre(const char *section, float *x, float *y)
{
    const Shot *s = shown();
    if (!s)
        return false;
    const Box *b = box_of(s, section);
    if (!b || b->quads.empty())
        return false;
    const auto &q = b->quads[0];
    *x = (q[0] + q[2] + q[4] + q[6]) / 4;
    *y = (q[1] + q[3] + q[5] + q[7]) / 4;
    return true;
}
const char *screen_error() { auto it = g_shots.find(key_of(g_name, g_themed, g_wide)); return it == g_shots.end() ? "" : it->second.err.c_str(); }

void panel_screen()
{
    if (g_open_asked) {
        ImGui::SetWindowFocus("Screen");
        g_open_asked = false;
    }
    /* never on its first frame: it shares the Preview's place, and a clip
     * being edited keeps the picture and the keyboard */
    if (!ImGui::Begin("Screen", nullptr, ImGuiWindowFlags_NoFocusOnAppearing)) {
        g_panel = ImRect();
        ImGui::End();
        finish_shot();
        return;
    }
    Editor &ed = editor();
    g_panel = ImRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                                                   ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
    if (ed.root.empty()) {
        ImGui::TextDisabled("no game root - Project > Game root...");
        ImGui::End();
        return;
    }
    load_info();
    want_shots();
    launch_note();

    /* the bar */
    {
        ez2_screen_entry e[64];
        int n = ez2_screen_list(screens_dir().c_str(), e, 64), cur = 0;
        for (int i = 0; i < n; i++)
            if (g_name == e[i].name)
                cur = i;
        ImGui::SetNextItemWidth(170);
        if (ImGui::BeginCombo("##screen", n ? e[cur].label : g_name.c_str(), ImGuiComboFlags_HeightLargest)) {
            for (int i = 0; i < n; i++) {
                if (ImGui::Selectable(e[i].label, i == cur)) {
                    g_name = e[i].name;
                    g_sel.clear();
                }
                spot_item(("screen:" + std::string(e[i].name)).c_str());
            }
            ImGui::EndCombo();
        }
        spot_item("screen-combo");
    }
    ImGui::SameLine();
    ImGui::Checkbox("live", &g_live);
    spot_item("screen-live");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the screen running here, in-process (step 7b); off: a picture shot by a child ez2play");
    ImGui::SameLine();
    ImGui::Checkbox("with the theme", &g_themed);
    spot_item("screen-themed");
    ImGui::SameLine();
    if (ImGui::Button("Reshoot")) {
        g_shots.erase(key_of(g_name, g_themed, g_wide));
        g_shots.erase(key_of(g_name, false, g_wide));
    }
    spot_item("screen-reshoot");
    ImGui::SameLine();
    if (ImGui::Button("Launch here"))
        launch_screen(g_name);
    spot_item("screen-launch");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("run ez2play in a window on this screen with the theme; saves land in it live");
    ImGui::Button("Hold: original");
    g_hold = ImGui::IsItemActive() && g_themed;
    spot_item("screen-hold");
    ImGui::SameLine();
    ImGui::Checkbox("original too", &g_beside);
    spot_item("screen-beside");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("the original's picture beside (or below) the theme's");
    ImGui::SameLine();
    ImGui::Checkbox("wide", &g_wide);
    spot_item("screen-wide");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("shoot at 16:9 (ez2play --wide 1) to see the anchors - boxes and drags are off there");

    live_update();
    if (g_live && !g_wide)
        live_bar();
    const Shot *s = nullptr, *orig = nullptr;
    if (g_live && !g_wide && live_frame() >= 0) {
        s = &g_live_shot;
    } else {
        auto it = g_shots.find(key_of(g_name, g_themed, g_wide));
        if (it != g_shots.end() && it->second.gen >= 0)
            s = &it->second;
    }
    {
        auto io = g_shots.find(key_of(g_name, false, g_wide));
        if (g_themed && io != g_shots.end() && io->second.tex)
            orig = &io->second;
    }
    if (g_seek >= 0) {
        ImGui::TextColored(ImVec4(0.6f, 0.8f, 1, 1), "going to frame %d... %d", g_seek, live_frame());
    } else if (g_proc && !(g_live && !g_wide)) {
        double t = (double)(SDL_GetTicksNS() - g_proc_t0) / 1e9;
        ImGui::TextColored(ImVec4(0.6f, 0.8f, 1, 1), "shooting %s... %.1f s (about %d s)", g_proc_key.c_str(), t,
                           g_proc_estimate);
    } else if (s && !s->err.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.5f, 0.5f, 1));
        ImGui::TextWrapped("%s", s->err.c_str());
        ImGui::PopStyleColor();
    } else if (!g_note.empty()) {
        ImGui::TextDisabled("%s", g_note.c_str());
    } else {
        ImGui::TextDisabled("click a box to pick its role, drag it (arrows nudge 1 px, Shift 10); "
                            "drop a picture on a texture row");
    }

    /* the picture over the table */
    ImVec2 avail = ImGui::GetContentRegionAvail();
    int w = s && s->w ? s->w : (g_wide ? 854 : 640), h = s && s->h ? s->h : 480;
    /* the original beside or below, whichever shows them larger */
    bool two = g_beside && g_themed;
    float room_h = avail.y * 0.62f;
    float s_one = std::min(avail.x / w, room_h / h);
    float s_below = std::min(avail.x / w, room_h / (2.0f * h));
    float s_side = std::min((avail.x - 8) / (2.0f * w), room_h / h);
    bool side = two && s_side >= s_below;
    float scale = two ? std::max(s_below, s_side) : s_one;
    if (scale > 2) scale = 2;
    nudge_keys();
    picture(s, orig, scale);
    if (two) {
        if (side)
            ImGui::SameLine(0, 8);
        if (orig && orig->tex)
            ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(orig->tex)), ImVec2(orig->w * scale, orig->h * scale));
        else
            ImGui::Dummy(ImVec2(w * scale, h * scale));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("the original, no theme");
    }
    nudge_settle(s);
    table(s);
    ImGui::End();
}

void screen_shutdown()
{
    live_shutdown();
    if (g_proc) {
        SDL_KillProcess(g_proc, true);
        SDL_WaitProcess(g_proc, true, nullptr);
        SDL_DestroyProcess(g_proc);
        g_proc = nullptr;
    }
    if (g_proc_io)
        SDL_CloseIO(g_proc_io);
    for (auto &s : g_shots)
        if (s.second.tex)
            ezTextureFree(s.second.tex);
    g_shots.clear();
    if (g_sound) {
        ezSoundStop(g_sound);
        ezSoundFree(g_sound);
    }
    if (g_info_ok)
        ez2_screen_info_free(&g_info);
}
