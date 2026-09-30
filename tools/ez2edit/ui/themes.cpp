/* The Themes panel: themes as objects (EZ2EDIT-ROADMAP.md step 8).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The themes folder (core/themes.c): which one the editor writes into -
 * switched here without a restart (project_switch_theme) - and which ones
 * the game plays, in order (settings.ini's Themes =, first wins): ticked
 * on and off, moved up and down. A theme made, renamed, exported as a zip
 * or imported from one. The current theme's card (name, version, author,
 * description, the GameVersion the port checks against the data's). And
 * what it changes: every file with what it stands in for, the orphans
 * (they change nothing - a mistyped folder) marked, a file removed with
 * its backups, a backup put back.
 */
#include "editor.h"

#include "../core/themes.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<ez2_theme_row> g_rows;
std::vector<ez2_theme_file> g_files;
long long g_total = 0;
int g_orphans = 0;
bool g_stale = true;
std::string g_listed_for;
ez2_theme_card g_card{};
bool g_card_dirty = false;
int g_data_version = 0;
char g_new[128];
char g_rename[128];
std::string g_rename_dir;
bool g_replace = false;

std::string exe_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

void reload()
{
    Editor &ed = editor();
    if (!g_stale && g_listed_for == ed.theme)
        return;
    g_stale = false;
    g_listed_for = ed.theme;
    ez2_theme_row *r = nullptr;
    int n = ez2_themes_list(ed.theme.c_str(), &r);
    g_rows.assign(r, r + n);
    free(r);
    ez2_theme_file *f = nullptr;
    n = ez2_theme_diff(ed.theme.c_str(), ed.root.c_str(), (exe_dir() + "screens").c_str(), &f, &g_total, &g_orphans);
    g_files.assign(f, f + n);
    free(f);
    if (!g_card_dirty)
        ez2_theme_read_card(ed.theme.c_str(), &g_card);
    g_data_version = ez2_theme_data_version(ed.root.c_str(), ed.exe.c_str());
}

/* the play list as it stands, for editing */
std::vector<std::string> playlist()
{
    char l[64][256];
    int n = ez2_theme_playlist(editor().theme.c_str(), l, 64);
    return std::vector<std::string>(l, l + n);
}

void set_playlist(const std::vector<std::string> &names)
{
    std::vector<const char *> p;
    for (auto &n : names) p.push_back(n.c_str());
    char err[600];
    if (ez2_theme_set_playlist(editor().theme.c_str(), p.data(), (int)p.size(), err, sizeof err))
        say("the game plays: " + (names.empty() ? std::string("no theme") : names[0] + (names.size() > 1 ? " first" : "")));
    else
        say(err, true);
    g_stale = true;
}

void switch_to(const std::string &dir)
{
    std::string why;
    if (!project_switch_theme(dir, why))
        say(why, true);
    g_card_dirty = false;
    g_stale = true;
}

void themes_table()
{
    /* a block per theme, two short lines: the panel is narrow */
    std::vector<std::string> play = playlist();
    for (size_t i = 0; i < g_rows.size(); i++) {
        const ez2_theme_row &r = g_rows[i];
        std::string folder = r.folder;
        ImGui::PushID((int)i);
        ImGui::Separator();
        if (r.current)
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1), "%s  (editing)", r.card.name);
        else
            ImGui::TextUnformatted(r.card.name);
        ImGui::SameLine();
        ImGui::TextDisabled("%s%s%s%s%s", r.card.version, r.card.author[0] ? "  by " : "", r.card.author,
                            strcmp(r.card.name, r.folder) ? "  - " : "", strcmp(r.card.name, r.folder) ? r.folder : "");
        bool on = r.playing > 0;
        if (ImGui::Checkbox("played", &on)) {
            std::vector<std::string> p = play;
            if (on)
                p.insert(p.begin(), folder);          /* a theme turned on plays first */
            else
                p.erase(std::remove(p.begin(), p.end(), folder), p.end());
            set_playlist(p);
        }
        spot_item(("theme-play:" + folder).c_str());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("played by the game (settings.ini Themes =) - the first wins where two change one file");
        if (on) {
            ImGui::SameLine();
            ImGui::Text("#%d", r.playing);
            int at = r.playing - 1;
            ImGui::SameLine();
            ImGui::BeginDisabled(at <= 0);
            if (ImGui::ArrowButton("##up", ImGuiDir_Up) && at > 0) {
                std::vector<std::string> p = play;
                std::swap(p[at], p[at - 1]);
                set_playlist(p);
            }
            spot_item(("theme-up:" + folder).c_str());
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(at + 1 >= (int)play.size());
            if (ImGui::ArrowButton("##down", ImGuiDir_Down) && at + 1 < (int)play.size()) {
                std::vector<std::string> p = play;
                std::swap(p[at], p[at + 1]);
                set_playlist(p);
            }
            spot_item(("theme-down:" + folder).c_str());
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(r.current != 0);
        if (ImGui::SmallButton("Edit this one"))
            switch_to(r.dir);
        spot_item(("theme-edit:" + folder).c_str());
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton("Rename")) {
            g_rename_dir = r.dir;
            snprintf(g_rename, sizeof g_rename, "%s", r.folder);
            ImGui::OpenPopup("##rename");
        }
        spot_item(("theme-rename:" + folder).c_str());
        if (ImGui::BeginPopup("##rename")) {
            ImGui::SetNextItemWidth(200);
            if (ImGui::IsWindowAppearing())
                ImGui::SetKeyboardFocusHere();
            bool go = ImGui::InputText("##rn", g_rename, sizeof g_rename, ImGuiInputTextFlags_EnterReturnsTrue);
            spot_item("theme-rename-name");
            ImGui::SameLine();
            go |= ImGui::Button("Rename##go");
            spot_item("theme-rename-go");
            if (go) {
                char out[2400], err[600];
                bool was_current = g_rename_dir == editor().theme;
                if (was_current) {
                    /* the editor lets go of it first, and takes it back renamed */
                    std::string why;
                    for (auto &d : editor().docs)
                        if (view_dirty(d.get()))
                            why = "a document has unsaved edits - save or close it first";
                    if (!why.empty()) {
                        say(why, true);
                        ImGui::CloseCurrentPopup();
                        ImGui::EndPopup();
                        ImGui::PopID();
                        continue;
                    }
                    live_stop();
                }
                if (ez2_theme_rename(g_rename_dir.c_str(), g_rename, out, sizeof out, err, sizeof err)) {
                    if (was_current)
                        switch_to(out);
                    say(std::string("renamed to ") + out);
                } else {
                    say(err, true);
                }
                g_stale = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
}

void card_editor()
{
    Editor &ed = editor();
    struct { const char *label; char *buf; size_t n; } f[] = {
        { "name", g_card.name, sizeof g_card.name }, { "version", g_card.version, sizeof g_card.version },
        { "author", g_card.author, sizeof g_card.author }, { "game version", g_card.game_version, sizeof g_card.game_version },
    };
    for (auto &x : f) {
        ImGui::SetNextItemWidth(260);
        if (ImGui::InputText(x.label, x.buf, x.n))
            g_card_dirty = true;
        spot_item((std::string("card-") + x.label).c_str());
    }
    ImGui::SameLine();
    if (g_data_version) {
        ImGui::TextDisabled("the data is %d", g_data_version);
        if (strcmp(g_card.game_version, std::to_string(g_data_version).c_str())) {
            ImGui::SameLine();
            if (ImGui::SmallButton("use it")) {
                snprintf(g_card.game_version, sizeof g_card.game_version, "%d", g_data_version);
                g_card_dirty = true;
            }
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a card naming another GameVersion than the data's is refused by the port");
    if (ImGui::InputTextMultiline("description", g_card.description, sizeof g_card.description, ImVec2(360, 50)))
        g_card_dirty = true;
    ImGui::BeginDisabled(!g_card_dirty);
    if (ImGui::Button("Save the card")) {
        bool num = true;
        for (const char *c = g_card.game_version; *c; c++)
            num &= *c >= '0' && *c <= '9';
        if (!num) {
            say("GameVersion is a number (or empty)", true);
        } else if (ez2_theme_write_card(ed.theme.c_str(), &g_card)) {
            g_card_dirty = false;
            g_stale = true;
            say("the card of " + ed.theme + " saved");
        } else {
            say("cannot write the card", true);
        }
    }
    spot_item("card-save");
    ImGui::EndDisabled();
}

void files_table()
{
    Editor &ed = editor();
    ImGui::Text("%zu files, %.1f KB", g_files.size(), g_total / 1024.0);
    if (g_orphans) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "%d orphan%s - they stand for no game file and change nothing",
                           g_orphans, g_orphans == 1 ? "" : "s");
    }
    if (!ImGui::BeginTable("##files", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                           ImVec2(0, 0)))
        return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("file", ImGuiTableColumnFlags_WidthStretch, 2);
    ImGui::TableSetupColumn("what", ImGuiTableColumnFlags_WidthFixed, 110);
    ImGui::TableSetupColumn("stands for", ImGuiTableColumnFlags_WidthStretch, 2);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 110);
    ImGui::TableHeadersRow();
    std::string act_remove, act_restore;
    for (size_t i = 0; i < g_files.size(); i++) {
        const ez2_theme_file &f = g_files[i];
        bool orphan = !strcmp(f.kind, "orphan");
        ImGui::PushID((int)i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (orphan)
            ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "%s", f.path);
        else
            ImGui::TextUnformatted(f.path);
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", f.kind);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(f.has_for ? f.stands_for : "");
        ImGui::TableNextColumn();
        if (!strcmp(f.kind, "backup")) {
            if (ImGui::SmallButton("Restore"))
                act_restore = f.path;
            spot_item((std::string("theme-restore:") + f.path).c_str());
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("put back over %s (which is kept as a backup)", f.stands_for);
            ImGui::SameLine();
        }
        if (strcmp(f.kind, "card")) {
            if (ImGui::SmallButton("Remove"))
                act_remove = f.path;
            spot_item((std::string("theme-remove:") + f.path).c_str());
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    char err[700];
    if (!act_remove.empty()) {
        if (ez2_theme_remove(ed.theme.c_str(), act_remove.c_str(), err, sizeof err))
            assets_written(("removed " + act_remove + " from the theme").c_str(), true);
        else
            say(err, true);
        g_stale = true;
    }
    if (!act_restore.empty()) {
        if (ez2_theme_restore(ed.theme.c_str(), act_restore.c_str(), err, sizeof err))
            assets_written(("restored " + act_restore).c_str(), true);
        else
            say(err, true);
        g_stale = true;
    }
}

} // namespace

void themes_touch() { g_stale = true; }

void panel_themes()
{
    if (!ImGui::Begin("Themes", nullptr, ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::End();
        return;
    }
    Editor &ed = editor();
    reload();
    if (ImGui::SmallButton("Refresh"))
        g_stale = true;
    ImGui::SameLine();
    ImGui::TextDisabled("editing %s", ed.theme.c_str());
    bool open_list = ImGui::CollapsingHeader("The themes", ImGuiTreeNodeFlags_DefaultOpen);
    spot_item("themes-list-header");
    if (open_list) {
        themes_table();
        ImGui::SetNextItemWidth(180);
        ImGui::InputTextWithHint("##new", "a new theme's name", g_new, sizeof g_new);
        spot_item("theme-new-name");
        ImGui::SameLine();
        ImGui::BeginDisabled(!g_new[0]);
        if (ImGui::Button("New")) {
            char out[2400], err[600];
            if (ez2_theme_new(ed.theme.c_str(), g_new, ed.root.c_str(), ed.exe.c_str(), out, sizeof out, err, sizeof err)) {
                g_new[0] = 0;
                switch_to(out);
            } else {
                say(err, true);
            }
            g_stale = true;
        }
        spot_item("theme-new");
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Export zip...")) {
            std::string leaf = ed.theme.substr(ed.theme.find_last_of("/\\") + 1);
            ask_path(1, "a theme zip to write", "Zip", "zip", (leaf + ".zip").c_str(), [](const std::string &z) {
                char msg[700];
                bool ok = ez2_theme_export(editor().theme.c_str(), z.c_str(), msg, sizeof msg);
                say(msg, !ok);
            });
        }
        spot_item("theme-export");
        ImGui::SameLine();
        if (ImGui::Button("Import zip...")) {
            ask_path(0, "a theme zip", "Zip", "zip", nullptr, [](const std::string &z) {
                char msg[700], out[2400];
                bool ok = ez2_theme_import(editor().theme.c_str(), z.c_str(), g_replace, out, sizeof out, msg, sizeof msg);
                say(msg, !ok);
                g_stale = true;
            });
        }
        spot_item("theme-import");
        ImGui::SameLine();
        ImGui::Checkbox("replace", &g_replace);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("an import over a theme folder of the same name (never the one being edited)");
    }
    bool open_card = ImGui::CollapsingHeader("Its card", ImGuiTreeNodeFlags_DefaultOpen);
    spot_item("themes-card-header");
    if (open_card)
        card_editor();
    bool open_files = ImGui::CollapsingHeader("What it changes", ImGuiTreeNodeFlags_DefaultOpen);
    spot_item("themes-files-header");
    if (open_files)
        files_table();
    ImGui::End();
}
