/* The Text panel: a plate's font, style and placement - never its words
 * (EZ2EDIT-ROADMAP.md step 8, MODDING.md decision 8, TEXT.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The port's native plates (text/manifest*.ini) listed and filtered; the
 * one picked shown twice, rendered by the loader's own code in-process
 * (core/plates.c, ez2/textspec.h): as the port ships it, and with the
 * lines as edited here - re-rendered as a value changes. Each line's
 * position (x, baseline, cap height), face, oblique, colour, halo, align
 * and wrap width are the theme's to change; the words are shown, read
 * only. Save writes the lines that differ from the port's own into the
 * theme's text/manifest.ini; Reset drops the plate from it. The editor's
 * own textures follow (the plates are loaded as the game loads them).
 */
#include "editor.h"

#include "../core/assets.h"
#include "../core/plates.h"
#include "../core/tree.h"
#include "../../../ez2/cfgdir.h"
#include "../../../ez2/textspec.h"
#include "../../../ez2/vfs.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<ez2_plate> g_list;
bool g_listed = false;
char g_filter[128];
std::string g_rel;                          /* the plate picked (its section) */
bool g_open_asked = false;
ez2_plate g_def{}, g_eff{};
bool g_have = false;
int  g_theme_has = 0;
std::vector<ez2_plate_line> g_lines;        /* as edited */
bool g_dirty = false;
int  g_scale = 2;
EzTexture *g_orig = nullptr, *g_edit = nullptr;
int  g_ow = 0, g_oh = 0, g_ew = 0, g_eh = 0;
bool g_stale = true;
std::string g_err;
unsigned long long g_ohash = 0, g_ehash = 0;   /* the two renders' pixels */
bool g_repick = false;
std::string g_picked_theme;

std::string exe_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}
std::string text_dir() { return exe_dir() + "text"; }

std::string lang()
{
    char l[32];
    ez2_plate_lang(editor().theme.c_str(), l, sizeof l);
    return l;
}

void load_list()
{
    if (g_listed)
        return;
    ez2_plate *p = nullptr;
    int n = ez2_plates_list(text_dir().c_str(), &p);
    for (int i = 0; i < n; i++)
        g_list.push_back(p[i]);          /* the lines stay theirs */
    free(p);
    g_listed = true;
}

void pick(const std::string &rel)
{
    if (g_have) {
        ez2_plate_free(&g_def);
        ez2_plate_free(&g_eff);
    }
    g_have = ez2_plate_get(text_dir().c_str(), editor().theme.c_str(), rel.c_str(), &g_def, &g_eff, &g_theme_has) != 0;
    g_rel = g_have ? g_def.section : rel;
    g_lines.assign(g_eff.lines, g_eff.lines + (g_have ? g_eff.nlines : 0));
    g_dirty = false;
    g_stale = true;
    g_err.clear();
    g_picked_theme = editor().theme;
}

/* the texture a `base =` plate is drawn over: the theme's copy, else the game's */
std::string base_file()
{
    char f[1100], mine[4][1024];
    int n = ez2_asset_theme_textures(editor().theme.c_str(), g_rel.c_str(), mine, 4);
    for (int i = 0; i < n; i++)
        if (strcasecmp(mine[i] + strlen(mine[i]) - 4, ".dds"))
            return mine[i];
    return ez2_asset_texture_file(editor().root.c_str(), g_rel.c_str(), f, sizeof f) ? f : "";
}

EzTexture *render(const char *overlay, int *w, int *h, unsigned long long *hash)
{
    char err[600];
    std::string bf = base_file();
    unsigned char *px = ez2_plate_render(text_dir().c_str(), lang().c_str(), overlay, g_rel.c_str(),
                                         bf.empty() ? nullptr : bf.c_str(), g_scale, w, h, err, sizeof err);
    if (!px) {
        g_err = err;
        return nullptr;
    }
    /* a plate carries its ink in the colour (it is drawn additively or
     * keyed); shown on black, as the game draws it */
    EzTexture *t = ezTextureFromPixels(px, *w, *h);
    unsigned long long x = 1469598103934665603ull;
    for (size_t i = 0; i < (size_t)*w * *h * 4; i++) {
        x ^= px[i];
        x *= 1099511628211ull;
    }
    *hash = x;
    free(px);
    return t;
}

std::string scratch_overlay()
{
    const char *cfg = ez2_cfgdir();
    return std::string(cfg ? cfg : ".") + "/ez2edit/tmp/plate-overlay.ini";
}

void refresh()
{
    if (!g_stale || !g_have)
        return;
    g_stale = false;
    g_err.clear();
    if (g_orig) ezTextureFree(g_orig);
    if (g_edit) ezTextureFree(g_edit);
    g_orig = render(nullptr, &g_ow, &g_oh, &g_ohash);
    /* the edited lines as a scratch overlay - only the changed ones */
    std::string ov = scratch_overlay();
    remove(ov.c_str());
    std::vector<ez2_plate_line> changed;
    for (auto &l : g_lines) {
        char a[500], b[500];
        ez2_plate_format_line(&l, a, sizeof a);
        bool same = false;
        for (int i = 0; i < g_def.nlines; i++)
            if (!strcmp(g_def.lines[i].key, l.key) && !strcmp(g_def.lines[i].lit, l.lit)) {
                ez2_plate_format_line(&g_def.lines[i], b, sizeof b);
                same = !strcmp(a, b);
            }
        if (!same)
            changed.push_back(l);
    }
    if (!changed.empty()) {
        ez2_vfs_makedirs(ov.c_str());
        ez2_plate_write_section(ov.c_str(), g_def.section, changed.data(), (int)changed.size());
    }
    g_edit = render(changed.empty() ? nullptr : ov.c_str(), &g_ew, &g_eh, &g_ehash);
    /* the loader's state back to the saved styles: the editor's own
     * textures must not show an edit that is not saved */
    project_text_reload();
}

void show(EzTexture *t, int w, int h, float maxw)
{
    if (!t) {
        ImGui::TextDisabled("(did not render)");
        return;
    }
    float s = std::min(1.0f, maxw / (float)w);
    ImVec2 p = ImGui::GetCursorScreenPos(), sz(w * s, h * s);
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), IM_COL32(0, 0, 0, 255));
    ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(t)), sz);
}

void edited() { g_dirty = true; g_stale = true; }

void line_row(int i)
{
    ez2_plate_line &l = g_lines[i];
    ImGui::PushID(i);
    ImGui::Separator();
    if (l.is_lit)
        ImGui::Text("\"%s\"", l.lit);
    else
        ImGui::TextUnformatted(l.key);
    if (!l.is_lit) {
        const char *w = ez2_plate_word(text_dir().c_str(), lang().c_str(), l.key);
        ImGui::SameLine();
        ImGui::TextDisabled("\"%s\"", w[0] ? w : "(no words)");
    }
    if (l.themed) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.9f, 0.5f, 1), "theme");
    }
    float v[3] = { (float)l.x, (float)l.baseline, (float)l.cap };
    ImGui::SetNextItemWidth(230);
    if (ImGui::InputFloat3("x, baseline, cap##pos", v, "%g")) {
        l.x = v[0];
        l.baseline = v[1];
        l.cap = v[2];
        edited();
    }
    spot_item(("plate-pos:" + std::to_string(i)).c_str());
    static const char *const faces[] = { "bold", "light", "cjk", "cjkbold" };
    int f = 0;
    for (int k = 0; k < 4; k++)
        if (!strcmp(l.face, faces[k])) f = k;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("face##face", &f, faces, 4)) {
        snprintf(l.face, sizeof l.face, "%s", faces[f]);
        edited();
    }
    ImGui::SameLine();
    bool ob = l.oblique != 0;
    if (ImGui::Checkbox("oblique", &ob)) {
        l.oblique = ob;
        edited();
    }
    auto colour = [&](char *hex, const char *id) {
        unsigned v = 0xffffff;
        sscanf(hex, "%6x", &v);
        float c[3] = { ((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f };
        if (ImGui::ColorEdit3(id, c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_DisplayHex)) {
            snprintf(hex, 7, "%02x%02x%02x", (int)(c[0] * 255 + 0.5f), (int)(c[1] * 255 + 0.5f), (int)(c[2] * 255 + 0.5f));
            edited();
        }
    };
    colour(l.colour, "ink##c");
    ImGui::SameLine();
    bool halo = l.halo[0] != 0;
    if (ImGui::Checkbox("halo", &halo)) {
        snprintf(l.halo, sizeof l.halo, "%s", halo ? "000000" : "");
        edited();
    }
    if (halo) {
        ImGui::SameLine();
        colour(l.halo, "##h");
    }
    ImGui::SameLine();
    static const char *const aligns[] = { "left", "center", "right" };
    int a = 0;
    for (int k = 0; k < 3; k++)
        if (!strcmp(l.align, aligns[k])) a = k;
    ImGui::SetNextItemWidth(80);
    if (ImGui::Combo("##align", &a, aligns, 3)) {
        snprintf(l.align, sizeof l.align, "%s", aligns[a]);
        edited();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    if (ImGui::DragInt("##mw", &l.max_width, 1, 0, 4096, l.max_width ? "wrap %d" : "no wrap"))
        edited();
    spot_item(("plate-wrap:" + std::to_string(i)).c_str());
    ImGui::PopID();
}

} // namespace

void text_open(const char *game_path)
{
    char n[512];
    ez2_tree_norm(game_path, n, sizeof n);
    load_list();
    for (auto &p : g_list) {
        char m[512];
        ez2_tree_norm(p.section, m, sizeof m);
        if (!strcmp(m, n)) {
            pick(p.section);
            g_open_asked = true;
            return;
        }
    }
    say(std::string(game_path) + " is not one of the port's text plates", true);
}

/* for --script */
int text_dirty() { return g_dirty; }
int text_theme_has() { return g_theme_has; }
/* a theme write elsewhere, or another theme: the plate read again (an
 * unsaved edit is kept) */
void text_touch() { g_repick = true; }

int text_differs() { return g_orig && g_edit && g_ohash != g_ehash; }
const char *text_plate() { return g_rel.c_str(); }

void panel_text()
{
    if (g_open_asked) {
        ImGui::SetWindowFocus("Text");
        g_open_asked = false;
    }
    if (!ImGui::Begin("Text", nullptr, ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::End();
        return;
    }
    Editor &ed = editor();
    load_list();
    if (g_have && !g_dirty && (g_repick || g_picked_theme != ed.theme))
        pick(g_rel);
    g_repick = false;
    /* the list */
    ImGui::BeginChild("##plates", ImVec2(260, 0), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##pf", "filter plates", g_filter, sizeof g_filter);
    spot_item("plate-filter");
    std::string f = g_filter;
    for (auto &ch : f) ch = (char)tolower((unsigned char)ch);
    int shown = 0;
    for (auto &p : g_list) {
        std::string s = p.section, low = s;
        for (auto &ch : low) ch = (char)tolower((unsigned char)ch);
        if (!f.empty() && low.find(f) == std::string::npos)
            continue;
        if (shown++ > 600)
            break;
        std::string leaf = s.substr(s.find_last_of("/\\") + 1);
        if (ImGui::Selectable((leaf + "##" + s).c_str(), s == g_rel)) {
            if (g_dirty)
                say("the edits to " + g_rel + " were dropped (not saved)", true);
            pick(s);
        }
        spot_item(("plate:" + s).c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", s.c_str());
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (!g_have) {
        ImGui::TextDisabled("pick a plate - the port renders these itself (TEXT.md); a theme may change their");
        ImGui::TextDisabled("font, style and placement, never the words");
    } else {
        refresh();
        ImGui::TextUnformatted(g_rel.c_str());
        ImGui::TextDisabled("%s%s%s", g_def.has_size ? g_def.size : "", g_def.has_base ? "  over its art (base)" : "",
                            g_theme_has ? "  - the theme restyles it" : "");
        ImGui::SetNextItemWidth(80);
        if (ImGui::SliderInt("scale", &g_scale, 1, 4))
            g_stale = true;
        float half = (ImGui::GetContentRegionAvail().x - 10) / 2;
        ImGui::BeginGroup();
        ImGui::TextDisabled("the port's own");
        show(g_orig, g_ow, g_oh, half);
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextColored(g_dirty ? ImVec4(1, 0.8f, 0.4f, 1) : ImVec4(0.6f, 0.6f, 0.6f, 1), "%s",
                           g_dirty ? "edited (not saved)" : g_theme_has ? "with the theme" : "the same");
        show(g_edit, g_ew, g_eh, half);
        ImGui::EndGroup();
        if (!g_err.empty())
            ImGui::TextColored(ImVec4(1, 0.5f, 0.5f, 1), "%s", g_err.c_str());
        ImGui::BeginChild("##lines", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - 4));
        for (int i = 0; i < (int)g_lines.size(); i++)
            line_row(i);
        ImGui::EndChild();
        ImGui::BeginDisabled(ed.theme.empty());
        if (ImGui::Button("Save into the theme")) {
            char err[600];
            if (ez2_plate_save(text_dir().c_str(), ed.theme.c_str(), g_rel.c_str(), g_lines.data(), (int)g_lines.size(),
                               err, sizeof err)) {
                project_text_reload();
                assets_written(("text styles of " + g_rel + " saved").c_str(), true);
                pick(g_rel);
            } else {
                say(err, true);
            }
        }
        spot_item("plate-save");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Revert"))
            pick(g_rel);
        spot_item("plate-revert");
        ImGui::SameLine();
        ImGui::BeginDisabled(!g_theme_has);
        if (ImGui::Button("Reset to the port's")) {
            char err[600];
            ez2_plate_save(text_dir().c_str(), ed.theme.c_str(), g_rel.c_str(), nullptr, -1, err, sizeof err);
            project_text_reload();
            assets_written(("the theme's styles of " + g_rel + " removed").c_str(), true);
            pick(g_rel);
        }
        spot_item("plate-reset");
        ImGui::EndDisabled();
    }
    ImGui::EndGroup();
    ImGui::End();
}
