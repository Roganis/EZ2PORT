/* The game tree, docked (EZ2EDIT-ROADMAP.md step 5).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * core/tree.c builds it - the screens in play order, their roles, play per
 * mode, songs, unreferenced; this draws it: badges (theme, trace,
 * missing), a search whose hits carry the way down to them, a thumbnail
 * on every clip and texture row and a large one on hover, and a selection
 * (click, Ctrl-click, Shift-click) that Reset and Export act on together
 * (EDITOR-ROADMAP.md Q7). Double-click opens a clip or a scene.
 *
 * THUMBNAILS are drawn by the port into a small target (P2) and read back,
 * a few a frame under a time budget so the editing preview never stalls,
 * and cached as PNGs in <config>/ez2edit/thumbs/ keyed by the game path
 * and the size and time of every file that stands for it (the game's and
 * the theme's) - so a save makes a new key and the old picture is simply
 * never asked for again.
 */
#include "editor.h"

#include "imgui_internal.h"                 /* ImRect */

#include "../core/io.h"
#include "../core/tree.h"
#include "../../../ez2/cfgdir.h"
#include "../../../scene/bga.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <strings.h>

namespace {

ez2_tree_node *g_tree;
std::string g_built_root, g_built_theme, g_built_trace, g_trace, g_screens;
bool g_touched = false;

/* ---- the selection: file rows, in the order they were drawn ---- */
std::set<const ez2_tree_node *> g_sel;
const ez2_tree_node *g_anchor;
std::vector<const ez2_tree_node *> g_order, g_order_last;
bool g_row_thumbs = true;

/* ---- search ---- */
char g_query[256];
std::string g_query_done = "\x01";
struct Hit { const ez2_tree_node *n; std::string crumbs; };
std::vector<Hit> g_hits;
int g_hits_total = 0;

/* ---- what --script can point at ---- */
std::map<std::string, ImRect> g_spots;

std::string base_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

bool ends_ci(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcasecmp(s + a - b, t);
}

bool is_file_row(const ez2_tree_node *n) { return n->path || n->nrun; }
bool openable(const ez2_tree_node *n)
{
    return (n->path && (ends_ci(n->path, ".str") || ends_ci(n->path, ".scr"))) || n->clip;
}

/* =========================================================================
 * thumbnails
 * ========================================================================= */

const int TW = 128, TH = 96;

struct Thumb { EzTexture *tex = nullptr; bool done = false; };
std::map<std::string, Thumb> g_thumbs;           /* by game path */
std::vector<std::string> g_want;                 /* asked for this frame, not made yet */

void thumbs_drop()
{
    for (auto &t : g_thumbs)
        if (t.second.tex)
            ezTextureFree(t.second.tex);
    g_thumbs.clear();
}

void stamp(std::string &key, const char *file)
{
    SDL_PathInfo pi;
    char b[64];
    if (file && SDL_GetPathInfo(file, &pi)) {
        snprintf(b, sizeof b, "|%llu:%lld", (unsigned long long)pi.size, (long long)pi.modify_time);
        key += file;
        key += b;
    }
}

/* the cache file: the game path and every file standing for it */
std::string cache_file(const std::string &path)
{
    std::string key = path;
    char f[2200], copies[8][1024];
    stamp(key, ez2_tree_game_file(g_tree, path.c_str(), f, sizeof f));
    int n = ez2_tree_theme_copies(g_tree, path.c_str(), copies, 8);
    for (int i = 0; i < n; i++)
        stamp(key, copies[i]);
    unsigned long long h = 1469598103934665603ull;
    for (unsigned char c : key) { h ^= c; h *= 1099511628211ull; }
    const char *cfg = ez2_cfgdir();
    if (!cfg)
        return std::string();
    char out[2400];
    snprintf(out, sizeof out, "%s/ez2edit/thumbs/%016llx.png", cfg, h);
    return out;
}

EzTexture *from_surface(SDL_Surface *s)
{
    SDL_Surface *c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ABGR8888);   /* RGBA bytes */
    EzTexture *t = nullptr;
    if (c) {
        std::vector<unsigned char> px((size_t)c->w * c->h * 4);
        for (int y = 0; y < c->h; y++)
            memcpy(&px[(size_t)y * c->w * 4], (unsigned char *)c->pixels + (size_t)y * c->pitch, (size_t)c->w * 4);
        t = ezTextureFromPixels(px.data(), c->w, c->h);
        SDL_DestroySurface(c);
    }
    return t;
}

/* the picture drawn by the port: a clip a third of the way in, a texture
 * fitted to the frame; top-down RGBA, or empty */
std::vector<unsigned char> render(const std::string &path)
{
    std::vector<unsigned char> out;
    EzCanvasTarget *t = ezCanvasTargetNew();
    ez2_doc_clip doc;
    ez2_bga_clip *c = nullptr;
    EzTexture *tex = nullptr;
    bool clip = ends_ci(path.c_str(), ".str");
    char err[600];
    /* a clip as a document opens it: the theme's copy (JSON or binary)
     * before the game's, as the port plays it */
    if (clip && ez2_doc_clip_open(&doc, editor().root.c_str(), path.c_str(), err, sizeof err))
        c = doc.clip;
    else if (clip)
        clip = false;
    else
        tex = ezTextureLoad(path.c_str());
    if ((c || tex) && ezCanvasTargetBegin(t, TW, TH)) {
        if (c) {
            ez2_bga_clip_draw(c, ez2_bga_clip_frames(c) / 3);
        } else {
            int cw = 640, ch = 480, w = 0, h = 0;
            ezGetCanvas(&cw, &ch);
            ezTextureSize(tex, &w, &h);
            if (w > 0 && h > 0) {
                float s = std::min((float)cw / w, (float)ch / h);
                ezSetCombiner(0);        /* as scene/bga.c draws a cell */
                ezSetBlend(5, 6);
                ezBindTexture(0, tex);
                ezDrawTex(tex, (cw - w * s) / 2, (ch - h * s) / 2, w * s, h * s, 0xffffffffu);
                ezBindTexture(0, nullptr);
            }
        }
        int w = 0, h = 0;
        unsigned char *px = ezScreenPixels(&w, &h);
        ezCanvasTargetEnd();
        if (px && w == TW && h == TH)
            out.assign(px, px + (size_t)w * h * 4);
        free(px);
    }
    if (clip)
        ez2_doc_clip_close(&doc);
    if (tex)
        ezTextureFree(tex);
    ezCanvasTargetFree(t);
    return out;
}

void make_thumb(const std::string &path)
{
    Thumb &th = g_thumbs[path];
    th.done = true;
    std::string file = cache_file(path);
    if (!file.empty()) {
        if (SDL_Surface *s = SDL_LoadPNG(file.c_str())) {
            th.tex = from_surface(s);
            SDL_DestroySurface(s);
            return;
        }
    }
    std::vector<unsigned char> px = render(path);
    if (px.empty())
        return;
    th.tex = ezTextureFromPixels(px.data(), TW, TH);
    if (!file.empty()) {
        std::string dir = file.substr(0, file.find_last_of('/'));
        SDL_CreateDirectory(dir.c_str());
        SDL_Surface *s = SDL_CreateSurfaceFrom(TW, TH, SDL_PIXELFORMAT_ABGR8888, px.data(), TW * 4);
        if (s) {
            SDL_SavePNG(s, file.c_str());
            SDL_DestroySurface(s);
        }
    }
}

/* the thumbnail of a row: a clip, a texture, a run's first frame */
const char *thumb_path(const ez2_tree_node *n)
{
    const char *p = n->path ? n->path : n->nrun ? n->run[0] : nullptr;
    if (!p || !(ends_ci(p, ".str") || ends_ci(p, ".abm") || ends_ci(p, ".bmp") || ends_ci(p, ".dds")))
        return nullptr;
    return p;
}

EzTexture *thumb(const ez2_tree_node *n)
{
    const char *p = thumb_path(n);
    if (!p)
        return nullptr;
    auto it = g_thumbs.find(p);
    if (it != g_thumbs.end())
        return it->second.tex;
    if (std::find(g_want.begin(), g_want.end(), p) == g_want.end())
        g_want.push_back(p);
    return nullptr;
}

/* a few a frame: 3 ms, the rows in view first (they asked first) */
void thumbs_frame()
{
    Uint64 t0 = SDL_GetTicksNS();
    size_t i = 0;
    while (i < g_want.size() && SDL_GetTicksNS() - t0 < 3000000ull)
        make_thumb(g_want[i++]);
    g_want.clear();
}

void thumb_image(const ez2_tree_node *n, ImVec2 size)
{
    EzTexture *t = thumb(n);
    if (!t || !ezTextureGL(t)) {
        ImGui::Dummy(size);
        return;
    }
    ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(t)), size);
}

/* =========================================================================
 * building, badges
 * ========================================================================= */

void clear_selection()
{
    g_sel.clear();
    g_anchor = nullptr;
}

void ensure_tree()
{
    Editor &ed = editor();
    if (ed.root.empty())
        return;
    if (g_screens.empty())
        g_screens = base_dir() + "screens";
    if (!g_tree || g_built_root != ed.root || g_built_trace != g_trace) {
        Uint64 t0 = SDL_GetTicksNS();
        ez2_tree_free(g_tree);
        clear_selection();
        g_hits.clear();
        g_query_done = "\x01";
        thumbs_drop();
        g_tree = ez2_tree_build(ed.root.c_str(), ed.theme.c_str(), g_screens.c_str(),
                                g_trace.empty() ? nullptr : g_trace.c_str());
        g_built_root = ed.root;
        g_built_theme = ed.theme;
        g_built_trace = g_trace;
        g_touched = false;
        printf("ez2edit: the game tree, %d screens and groups, in %.0f ms\n", g_tree->nkids,
               (double)(SDL_GetTicksNS() - t0) / 1e6);
        return;
    }
    if (g_built_theme != ed.theme || g_touched) {
        ez2_tree_rebadge(g_tree, ed.theme.c_str());
        g_built_theme = ed.theme;
        g_touched = false;
        thumbs_drop();                   /* read again from the cache: new keys where files changed */
    }
}

void badges(const ez2_tree_node *n)
{
    if (n->theme) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "theme");
    }
    if (n->from && !strcmp(n->from, "trace")) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.45f, 0.7f, 1.0f, 1), "trace");
    }
    if (n->missing) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1), "missing");
    }
}

void tooltip(const ez2_tree_node *n)
{
    if (!ImGui::BeginTooltip())
        return;
    if (thumb_path(n))
        thumb_image(n, ImVec2(TW * 2.0f, TH * 2.0f));
    ImGui::TextUnformatted(n->name);
    if (n->path)
        ImGui::TextDisabled("%s", n->path);
    if (n->nrun)
        ImGui::TextDisabled("%d files, %s .. %s", n->nrun, n->run[0], n->run[n->nrun - 1]);
    if (n->pattern)
        ImGui::TextDisabled("pattern %s", n->pattern);
    if (n->clip)
        ImGui::TextDisabled("in %s", n->clip);
    char copies[8][1024];
    int c = n->path ? ez2_tree_theme_copies(g_tree, n->path, copies, 8) : 0;
    for (int i = 0; i < c; i++)
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "theme: %s", copies[i]);
    if (openable(n))
        ImGui::TextDisabled("double-click to open");
    ImGui::EndTooltip();
}

void open_node(const ez2_tree_node *n)
{
    if (n->path && (ends_ci(n->path, ".str") || ends_ci(n->path, ".scr")))
        open_clip(n->path);
    else if (n->clip)
        open_clip(n->clip);
}

/* a click on a file row: select it; Ctrl toggles; Shift takes the range
 * from the last click, in the order the rows were drawn */
void click_row(const ez2_tree_node *n)
{
    ImGuiIO &io = ImGui::GetIO();
    if (io.KeyShift && g_anchor) {
        auto a = std::find(g_order_last.begin(), g_order_last.end(), g_anchor);
        auto b = std::find(g_order_last.begin(), g_order_last.end(), n);
        if (a != g_order_last.end() && b != g_order_last.end()) {
            if (a > b) std::swap(a, b);
            if (!io.KeyCtrl)
                g_sel.clear();
            for (auto i = a; i <= b; ++i)
                g_sel.insert(*i);
            return;
        }
    }
    if (io.KeyCtrl) {
        if (!g_sel.erase(n))
            g_sel.insert(n);
    } else {
        g_sel.clear();
        g_sel.insert(n);
    }
    g_anchor = n;
}

void context_menu(const ez2_tree_node *n);

/* the raw count: a Selectable owns the button once pressed, and
 * IsMouseDoubleClicked honours that ownership */
bool double_clicked()
{
    const ImGuiIO &io = ImGui::GetIO();
    return io.MouseClicked[0] && io.MouseClickedCount[0] == 2;
}

/* one row: a file row is a selectable leaf, anything else a tree node */
void row(const ez2_tree_node *n, const std::string &id)
{
    ImGui::PushID(id.c_str());
    bool file = is_file_row(n);
    if (file) {
        g_order.push_back(n);
        bool sel = g_sel.count(n) != 0;
        bool has_kids = n->nkids > 0;
        ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow |
                                (sel ? ImGuiTreeNodeFlags_Selected : 0) |
                                (has_kids ? 0 : ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        bool open = ImGui::TreeNodeEx("##row", fl, "%s", n->name);
        g_spots[std::string("row:") + n->name] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
            click_row(n);
        if (ImGui::IsItemHovered() && double_clicked())
            open_node(n);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            tooltip(n);
        context_menu(n);
        if (g_row_thumbs && thumb_path(n)) {
            ImGui::SameLine();
            thumb_image(n, ImVec2(TW / 5.0f, TH / 5.0f));
        }
        badges(n);
        if (open && has_kids) {
            for (int i = 0; i < n->nkids; i++)
                row(&n->kids[i], std::to_string(i));
            ImGui::TreePop();
        }
    } else {
        bool open = ImGui::TreeNodeEx("##grp", ImGuiTreeNodeFlags_SpanAvailWidth |
                                      (n->nkids ? 0 : ImGuiTreeNodeFlags_Leaf), "%s", n->name);
        g_spots[std::string("row:") + n->name] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && (n->pattern || n->missing))
            tooltip(n);
        if (n->screen && ImGui::IsItemHovered() && double_clicked())
            screen_open(n->screen);              /* the composer on it */
        else if (n->screen && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("double-click: lay it out in the Screen composer");
        badges(n);
        if (open) {
            for (int i = 0; i < n->nkids; i++)
                row(&n->kids[i], std::to_string(i));
            ImGui::TreePop();
        }
    }
    ImGui::PopID();
}

/* ---- search: every node whose name or path holds the words ---- */

bool matches(const ez2_tree_node *n, const std::string &q)
{
    auto has = [&](const char *s) {
        if (!s) return false;
        std::string l = s;
        for (auto &c : l) c = (char)tolower((unsigned char)c);
        return l.find(q) != std::string::npos;
    };
    return has(n->name) || has(n->path);
}

void search(const ez2_tree_node *n, std::vector<const char *> &path, const std::string &q)
{
    for (int i = 0; i < n->nkids; i++) {
        const ez2_tree_node *c = &n->kids[i];
        if (matches(c, q)) {
            g_hits_total++;
            if (g_hits.size() < 2000) {
                std::string crumbs;
                for (const char *p : path) {
                    if (!crumbs.empty()) crumbs += " / ";
                    crumbs += p;
                }
                g_hits.push_back({ c, crumbs });
            }
        }
        path.push_back(c->name);
        search(c, path, q);
        path.pop_back();
    }
}

void search_rows()
{
    std::string q = g_query;
    for (auto &c : q) c = (char)tolower((unsigned char)c);
    if (q != g_query_done) {
        g_hits.clear();
        g_hits_total = 0;
        std::vector<const char *> path;
        search(g_tree, path, q);
        g_query_done = q;
    }
    ImGui::TextDisabled("%d found%s", g_hits_total, g_hits_total > (int)g_hits.size() ? " (the first 2000)" : "");
    ImGuiListClipper clip;
    clip.Begin((int)g_hits.size(), ImGui::GetTextLineHeightWithSpacing() * 2);
    while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const ez2_tree_node *n = g_hits[i].n;
            ImGui::PushID(i);
            bool file = is_file_row(n);
            if (file)
                g_order.push_back(n);
            if (ImGui::Selectable(n->name, g_sel.count(n) != 0) && file)
                click_row(n);
            g_spots[std::string("row:") + n->name] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
            if (ImGui::IsItemHovered() && double_clicked())
                open_node(n);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                tooltip(n);
            context_menu(n);
            if (g_row_thumbs && thumb_path(n)) {
                ImGui::SameLine();
                thumb_image(n, ImVec2(TW / 5.0f, TH / 5.0f));
            }
            badges(n);
            ImGui::TextDisabled("    %s", g_hits[i].crumbs.c_str());
            ImGui::PopID();
        }
}

/* =========================================================================
 * batch operations: the selection's files, reset or exported together
 * ========================================================================= */

std::vector<std::string> selected_paths()
{
    std::vector<std::string> out;
    for (const ez2_tree_node *n : g_sel) {
        if (n->nrun)
            for (int i = 0; i < n->nrun; i++)
                out.push_back(n->run[i]);
        else if (n->path)
            out.push_back(n->path);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

/* the files the theme holds for these, and which of them are open */
int theme_count(const std::vector<std::string> &paths)
{
    int n = 0;
    char copies[8][1024];
    for (auto &p : paths)
        n += ez2_tree_theme_copies(g_tree, p.c_str(), copies, 8) > 0;
    return n;
}

ClipView *open_on(const char *file)
{
    for (auto &d : editor().docs)
        if (!strcmp(view_file(d.get()), file))
            return d.get();
    return nullptr;
}

std::vector<std::string> g_reset_ask;    /* waiting on the confirmation */

void reset_now(const std::vector<std::string> &paths)
{
    int files = 0, rows = 0;
    std::string skipped;
    for (auto &p : paths) {
        char copies[8][1024], msg[1200] = "";
        int c = ez2_tree_theme_copies(g_tree, p.c_str(), copies, 8);
        bool busy = false;
        for (int i = 0; i < c; i++)
            if (open_on(copies[i]))
                busy = true;
        if (busy) {                  /* an open tab edits that very file: close it first */
            skipped += skipped.empty() ? p : ", " + p;
            continue;
        }
        int g = ez2_tree_reset(g_tree, p.c_str(), msg, sizeof msg);
        if (msg[0])
            say(msg, true);
        files += g;
        rows += g > 0;
    }
    tree_touch();
    char m[600];
    snprintf(m, sizeof m, "reset %d: %d theme files deleted%s%s", rows, files,
             skipped.empty() ? "" : "; open in a tab, close first: ", skipped.c_str());
    say(m, !skipped.empty());
}

void export_now(const std::vector<std::string> &paths)
{
    Editor &ed = editor();
    int done = 0, failed = 0;
    for (auto &p : paths) {
        if (!ends_ci(p.c_str(), ".str"))
            continue;
        char msg[2600];
        ez2_doc_clip d;
        char err[600];
        if (!ez2_doc_clip_open(&d, ed.root.c_str(), p.c_str(), err, sizeof err)) {
            failed++;
            continue;
        }
        ClipView *v = open_on(d.file);
        if (v)                          /* the tab's document, edits and all */
            (ez2_io_export(&v->doc, ed.theme.c_str(), msg, sizeof msg) ? done : failed)++;
        else
            (ez2_io_export(&d, ed.theme.c_str(), msg, sizeof msg) ? done : failed)++;
        ez2_doc_clip_close(&d);
    }
    tree_touch();
    char m[200];
    snprintf(m, sizeof m, "exported %d clips as .str into the theme%s", done, failed ? " (some failed)" : "");
    say(m, failed != 0);
}

void context_menu(const ez2_tree_node *n)
{
    if (!ImGui::BeginPopupContextItem("ctx"))
        return;
    if (!g_sel.count(n) && is_file_row(n)) {
        g_sel.clear();
        g_sel.insert(n);
        g_anchor = n;
    }
    if (ImGui::MenuItem("Open", nullptr, false, openable(n)))
        open_node(n);
    if (n->path && ImGui::MenuItem("Copy the game path"))
        SDL_SetClipboardText(n->path);
    std::vector<std::string> paths = selected_paths();
    int in_theme = theme_count(paths);
    char l[80];
    snprintf(l, sizeof l, "Reset %d to the game's...", in_theme);
    if (ImGui::MenuItem(l, nullptr, false, in_theme > 0))
        g_reset_ask = paths;
    ImGui::EndPopup();
}

/* THREE LINES, ALWAYS: what is selected, then its buttons - so the rows
 * below never move under the pointer (a click that grows the bar turns the
 * next click into one on another row), and the buttons fit the narrow
 * panel */
void batch_bar()
{
    std::vector<std::string> paths = selected_paths();
    const float line = ImGui::GetTextLineHeightWithSpacing();
    auto spot = [](const char *name) { g_spots[name] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); };
    if (paths.empty()) {
        ImGui::TextDisabled("click, Ctrl-click, Shift-click to select");
        if (ImGui::SmallButton("Import textures..."))
            ImGui::OpenPopup("##import");
        spot("tree-import");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("a zip or a folder of <game path>.png, as Export writes them");
        if (ImGui::BeginPopup("##import")) {
            if (ImGui::MenuItem("a zip..."))
                assets_ask_import(false);
            spot("tree-import-zip");
            if (ImGui::MenuItem("a folder..."))
                assets_ask_import(true);
            spot("tree-import-folder");
            ImGui::EndPopup();
        }
        ImGui::Dummy(ImVec2(1, line - ImGui::GetStyle().ItemSpacing.y));
        return;
    }
    int in_theme = theme_count(paths), clips = 0;
    std::vector<std::string> tex, clip_list;
    for (auto &p : paths) {
        clips += ends_ci(p.c_str(), ".str");
        if (ends_ci(p.c_str(), ".str"))
            clip_list.push_back(p);
        else if (ends_ci(p.c_str(), ".abm") || ends_ci(p.c_str(), ".bmp") || ends_ci(p.c_str(), ".dds"))
            tex.push_back(p);
    }
    ImGui::Text("%zu selected", paths.size());
    char l[80];
    snprintf(l, sizeof l, "Reset %d", in_theme);
    ImGui::BeginDisabled(in_theme == 0);
    if (ImGui::SmallButton(l))
        g_reset_ask = paths;
    spot("tree-reset");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("the theme's copies of these (and their backups) deleted:\n"
                          "the game's own files are what plays again");
    ImGui::SameLine();
    ImGui::BeginDisabled(tex.empty() && clip_list.empty());
    if (ImGui::SmallButton("PNGs..."))
        assets_ask_zip_export(tex, clip_list);
    spot("tree-pngs");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("the textures (and every texture of the clips) as <game path>.png in a zip,\n"
                          "with a README - paint them and import the zip back");
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear"))
        clear_selection();
    spot("tree-clear");
    snprintf(l, sizeof l, "Export %d clips as .str", clips);
    ImGui::BeginDisabled(clips == 0 || editor().theme.empty());
    if (ImGui::SmallButton(l))
        export_now(paths);
    spot("tree-export");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("each clip written into the theme as the binary .str a cabinet reads");
}

void reset_modal()
{
    if (!g_reset_ask.empty() && !ImGui::IsPopupOpen("Reset to the game's"))
        ImGui::OpenPopup("Reset to the game's");
    if (!ImGui::BeginPopupModal("Reset to the game's", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    int n = theme_count(g_reset_ask);
    ImGui::Text("The theme stops carrying %d file%s:", n, n == 1 ? "" : "s");
    int shown = 0;
    char copies[8][1024];
    for (auto &p : g_reset_ask)
        if (ez2_tree_theme_copies(g_tree, p.c_str(), copies, 8) > 0 && shown++ < 12)
            ImGui::BulletText("%s", p.c_str());
    if (shown > 12)
        ImGui::TextDisabled("... and %d more", shown - 12);
    ImGui::TextDisabled("Their theme files and backups are deleted; the game's files are not touched.");
    if (ImGui::Button("Reset")) {
        reset_now(g_reset_ask);
        g_reset_ask.clear();
        ImGui::CloseCurrentPopup();
    }
    g_spots["tree-reset-confirm"] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        g_reset_ask.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace

/* =========================================================================
 * the panel
 * ========================================================================= */

void tree_touch()
{
    g_touched = true;
    screen_touch();                          /* a theme write can change any screen's picture */
    themes_touch();
    text_touch();
}

/* the game's files of these extensions whose norm()ed path holds every word
 * of `q`, as the disk spells them with backslashes (a manifest's form),
 * sorted - screens.py's /screen/files */
std::vector<std::string> tree_files(const std::vector<std::string> &exts, const std::string &q, int limit)
{
    std::vector<std::string> out, words;
    std::string w;
    for (char ch : q + " ") {
        if (ch == ' ') {
            if (!w.empty()) words.push_back(w);
            w.clear();
        } else {
            w += (char)tolower((unsigned char)ch);
        }
    }
    int n = ez2_tree_file_count(g_tree);
    for (int i = 0; i < n && (int)out.size() < limit; i++) {
        const char *nm = ez2_tree_file_norm(g_tree, i);
        bool ok = exts.empty();
        for (auto &e : exts)
            ok |= ends_ci(nm, e.c_str());
        for (auto &x : words)
            ok = ok && strstr(nm, x.c_str()) != nullptr;
        if (ok) {
            std::string r = ez2_tree_file_real(g_tree, i);
            for (char &ch : r)
                if (ch == '/') ch = '\\';
            out.push_back(r);
        }
    }
    std::sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) {
        return strcasecmp(a.c_str(), b.c_str()) < 0;
    });
    return out;
}
const ez2_tree_node *tree_focus() { return g_anchor; }
void spot_item(const char *name) { g_spots[name] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); }
void tree_set_trace(const char *path) { g_trace = path ? path : ""; }
void tree_set_screens(const char *dir) { g_screens = dir ? dir : ""; }

bool tree_spot(const std::string &name, ImVec2 *centre)
{
    auto it = g_spots.find(name);
    if (it == g_spots.end())
        return false;
    *centre = it->second.GetCenter();
    return true;
}

int  tree_selected() { return (int)selected_paths().size(); }
int  tree_found() { return g_hits_total; }

int tree_copies(const char *path)
{
    char copies[8][1024];
    return g_tree ? ez2_tree_theme_copies(g_tree, path, copies, 8) : 0;
}

int tree_thumbs()
{
    int n = 0;
    for (auto &t : g_thumbs)
        n += t.second.tex != nullptr;
    return n;
}

/* 1 badged, 0 not, -1 no such row */
int tree_badge(const char *path)
{
    if (!g_tree)
        return -1;
    char np[2048];
    ez2_tree_norm(path, np, sizeof np);
    std::vector<const ez2_tree_node *> st{ g_tree };
    while (!st.empty()) {
        const ez2_tree_node *n = st.back();
        st.pop_back();
        if (n->path && !strcmp(n->path, np))
            return n->theme;
        for (int i = 0; i < n->nkids; i++)
            st.push_back(&n->kids[i]);
    }
    return -1;
}

void panel_tree()
{
    ensure_tree();
    g_spots.clear();
    g_order_last.swap(g_order);
    g_order.clear();
    if (!g_tree) {
        ImGui::TextDisabled("(no game root - Project > Game root...)");
        return;
    }
    ImGui::SeparatorText("Game");
    ImGui::SetNextItemWidth(-60);
    ImGui::InputTextWithHint("##search", "search names and paths", g_query, sizeof g_query);
    g_spots["tree-search"] = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    ImGui::SameLine();
    ImGui::Checkbox("##thumbs", &g_row_thumbs);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a thumbnail on every clip and texture row");
    batch_bar();
    if (ImGui::BeginChild("##tree", ImVec2(0, 0), ImGuiChildFlags_None)) {
        if (g_query[0])
            search_rows();
        else
            for (int i = 0; i < g_tree->nkids; i++)
                row(&g_tree->kids[i], std::to_string(i));
    }
    ImGui::EndChild();
    reset_modal();
    thumbs_frame();
}

void tree_shutdown()
{
    thumbs_drop();
    ez2_tree_free(g_tree);
    g_tree = nullptr;
}
