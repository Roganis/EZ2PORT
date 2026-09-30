/* Edits as commands, saving, and the editor's confirmations (step 2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A panel changes a clip only between edit_begin and edit_end (or the
 * value_* bracket for a pose's numbers), so every edit is one undo step
 * (core/cmd.h) and the preview's player is remade from the document after
 * each change (core/doc_clip.h). A field or a drag that spans frames stays
 * one command: edits_frame ends it once nothing is held any more.
 */
#include "editor.h"

#include "../core/edit.h"
#include "../core/io.h"
#include "../../../scene/bga.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void say(const std::string &s, bool err)
{
    editor().status = s;
    editor().status_err = err;
    printf("ez2edit: %s\n", s.c_str());
}

int target_pose(ClipView *v, int L)
{
    if (!v || L < 0 || L >= v->doc.str.layer_count)
        return -1;
    const ez2_str_layer *la = &v->doc.str.layers[L];
    if (L == v->layer && v->key_frame >= 0) {
        int p = ez2_tween_pose_at(la, v->key_frame);
        if (p >= 0)
            return p;
    }
    return ez2_tween_active(la, v->frame);
}

void edit_begin(ClipView *v, const char *label)
{
    ez2_doc_clip_begin(&v->doc, label);
}

void edit_changed(ClipView *v)
{
    ez2_doc_clip_changed(&v->doc);
    v->changes++;
    v->view_rev = -1;
}

void edit_end(ClipView *v)
{
    ez2_doc_clip_end(&v->doc);
    v->changes++;
    v->view_rev = -1;
    if ((int)v->hidden.size() != v->doc.str.layer_count)
        v->hidden.resize(v->doc.str.layer_count, 0);
}

void value_begin(ClipView *v, int L, int pose, const char *label)
{
    if (v->value_open)
        return;                          /* the same field, still held */
    edit_begin(v, label);
    v->value_open = true;
    v->value_layer = L;
    ez2_tween_edit_begin(&v->doc.str.layers[L], pose, &v->tedit);
}

void value_changed(ClipView *v)
{
    if (!v->value_open)
        return;
    ez2_tween_edit_end(&v->doc.str.layers[v->value_layer], &v->tedit);
    edit_changed(v);
}

void value_end(ClipView *v)
{
    if (!v->value_open)
        return;
    v->value_open = false;
    edit_end(v);
}

/* ---- the frame: open edits, drafts ------------------------------------------- */

void edits_frame()
{
    Editor &ed = editor();
    uint64_t now = SDL_GetTicksNS();

    for (auto &p : ed.docs) {
        ClipView *v = p.get();
        if (v->value_open && !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
            value_end(v);
        /* THE DRAFT: unsaved edits reach the disk every 30 s */
        if (!v->is_scene && v->doc.dirty && now - v->draft_at > 30000000000ull) {
            v->draft_at = now;
            ez2_io_draft_write(&v->doc);
        }
    }
}

/* ---- the keyboard ---------------------------------------------------------- */

static void after_history(ClipView *v)
{
    v->changes++;
    v->view_rev = -1;
    v->hidden.resize(v->doc.str.layer_count, 0);
    if (v->layer >= v->doc.str.layer_count)
        v->layer = v->doc.str.layer_count - 1;
    v->keys.clear();
}

static void delete_selected(ClipView *v)
{
    std::vector<std::pair<int, int>> all = v->keys;
    if (v->layer >= 0 && v->key_frame >= 0)
        all.push_back({ v->layer, v->key_frame });
    if (all.empty()) {
        say("select a key on the timeline to delete it", true);
        return;
    }
    edit_begin(v, "delete keys");
    for (auto &k : all) {
        if (k.first < 0 || k.first >= v->doc.str.layer_count)
            continue;
        int p = ez2_tween_pose_at(&v->doc.str.layers[k.first], k.second);
        if (p >= 0)
            ez2_tween_remove_pose(&v->doc.str.layers[k.first], p);
    }
    edit_end(v);
    v->keys.clear();
    v->key_frame = -1;
    say("deleted " + std::to_string(all.size()) + (all.size() == 1 ? " key" : " keys"));
}

static void copy_key(ClipView *v)
{
    int p = target_pose(v, v->layer);
    if (p < 0) {
        say("select a layer with a key to copy", true);
        return;
    }
    const ez2_str_layer *la = &v->doc.str.layers[v->layer];
    char *text = ez2_edit_copy_pose(&v->doc.str, v->layer, p,
                                    ez2_tween_kind_of(la, p) == EZ2_TWEEN_LINEAR);
    if (text) {
        SDL_SetClipboardText(text);
        free(text);
        say("copied the key at frame " + std::to_string(la->keys[p].framenum) +
            " of layer " + std::to_string(v->layer));
    }
}

static void paste_key(ClipView *v)
{
    char *text = SDL_GetClipboardText();
    if (v->layer < 0) {
        say("select a layer to paste into", true);
    } else if (!text || strncmp(text, "ez2edit-key", 11) != 0) {
        say("the clipboard holds no copied key", true);
    } else {
        edit_begin(v, "paste key");
        int p = ez2_edit_paste_pose(&v->doc.str, v->layer, v->frame, text);
        edit_end(v);
        if (p >= 0) {
            v->key_frame = v->frame;
            say("pasted at frame " + std::to_string(v->frame) + " of layer " + std::to_string(v->layer));
        }
    }
    SDL_free(text);
}

void edit_keys()
{
    ClipView *v = editor().current();
    if (!v)
        return;
    if (v->is_scene) {
        scene_keys(v);
        return;
    }
    const ImGuiInputFlags g = ImGuiInputFlags_RouteGlobal;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, g))
        save_doc(v);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_E, g))
        export_doc(v);
    if (ImGui::GetIO().WantTextInput)
        return;                          /* a field being typed in keeps its keys */
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, g | ImGuiInputFlags_Repeat)) {
        value_end(v);
        if (ez2_doc_clip_undo(&v->doc)) { after_history(v); say("undone"); }
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, g | ImGuiInputFlags_Repeat) ||
        ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, g | ImGuiInputFlags_Repeat)) {
        if (ez2_doc_clip_redo(&v->doc)) { after_history(v); say("redone"); }
    }
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_C, g))
        copy_key(v);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_V, g))
        paste_key(v);
    if (ImGui::Shortcut(ImGuiKey_Delete, g))
        delete_selected(v);
}

/* ---- saving ---------------------------------------------------------------- */

void save_doc(ClipView *v)
{
    char msg[2600];
    if (!v)
        return;
    if (v->is_scene) {
        say(msg, !ez2_doc_scene_save(&v->scn, editor().theme.c_str(), msg, sizeof msg));
        tree_touch();
        return;
    }
    value_end(v);
    if (ez2_io_save(&v->doc, editor().theme.c_str(), msg, sizeof msg)) {
        ez2_doc_clip_saved(&v->doc);
        say(msg);
        tree_touch();
    } else {
        say(msg, true);
    }
}

void export_doc(ClipView *v)
{
    char msg[2600];
    if (!v)
        return;
    if (v->is_scene) {
        say(msg, !ez2_doc_scene_export(&v->scn, editor().theme.c_str(), msg, sizeof msg));
        tree_touch();
        return;
    }
    value_end(v);
    say(msg, !ez2_io_export(&v->doc, editor().theme.c_str(), msg, sizeof msg));
    tree_touch();
}

bool request_close(int i)
{
    Editor &ed = editor();
    if (i < 0 || i >= (int)ed.docs.size())
        return true;
    if (view_dirty(ed.docs[i].get())) {
        ed.confirm_close = i;
        return false;
    }
    close_doc(i);
    return true;
}

bool request_quit()
{
    Editor &ed = editor();
    for (auto &p : ed.docs)
        if (view_dirty(p.get())) {
            ed.confirm_quit = true;
            return false;
        }
    return true;
}

void modals()
{
    Editor &ed = editor();

    import_modal();

    if (ed.confirm_close >= 0 && !ImGui::IsPopupOpen("Unsaved clip"))
        ImGui::OpenPopup("Unsaved clip");
    if (ImGui::BeginPopupModal("Unsaved clip", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        int i = ed.confirm_close;
        if (i >= 0 && i < (int)ed.docs.size()) {
            ImGui::Text("%s has unsaved edits.", view_name(ed.docs[i].get()));
            if (ImGui::Button("Save")) {
                save_doc(ed.docs[i].get());
                if (!view_dirty(ed.docs[i].get()))
                    close_doc(i);
                ed.confirm_close = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard")) {
                close_doc(i);
                ed.confirm_close = -1;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ed.confirm_close = -1;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ed.confirm_quit && !ImGui::IsPopupOpen("Unsaved clips"))
        ImGui::OpenPopup("Unsaved clips");
    if (ImGui::BeginPopupModal("Unsaved clips", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("These clips have unsaved edits:");
        for (auto &p : ed.docs)
            if (view_dirty(p.get()))
                ImGui::BulletText("%s", view_name(p.get()));
        if (ImGui::Button("Save all and quit")) {
            bool ok = true;
            for (auto &p : ed.docs)
                if (view_dirty(p.get())) {
                    save_doc(p.get());
                    ok = ok && !view_dirty(p.get());
                }
            ed.quit_now = ok;
            ed.confirm_quit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Quit without saving")) {
            ed.quit_now = true;
            ed.confirm_quit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ed.confirm_quit = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ClipView *v = ed.current();
    if (v && !v->is_scene && v->draft_offer && !ImGui::IsPopupOpen("Draft"))
        ImGui::OpenPopup("Draft");
    if (ImGui::BeginPopupModal("Draft", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (v) {
            ImGui::Text("%s has an unsaved draft, newer than the file.", ez2_doc_clip_name(&v->doc));
            if (ImGui::Button("Restore it")) {
                ez2_str d;
                if (ez2_io_draft_read(&v->doc, &d)) {
                    edit_begin(v, "restore draft");
                    ez2_str_free(&v->doc.str);
                    v->doc.str = d;
                    edit_changed(v);
                    edit_end(v);
                    say("draft restored - Save writes it to the theme");
                }
                v->draft_offer = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard it")) {
                ez2_io_draft_drop(&v->doc);
                v->draft_offer = false;
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

/* ---- hide and solo: a clip for the preview alone ------------------------------ */

bool layer_visible(ClipView *v, int L)
{
    if (v->solo >= 0)
        return L == v->solo || L == 0;
    return L >= (int)v->hidden.size() || !v->hidden[L];
}

ez2_bga_clip *draw_clip(ClipView *v)
{
    bool any = v->solo >= 0;
    for (char h : v->hidden)
        any = any || h;
    if (!any)
        return v->doc.clip;
    if (v->view_clip && v->view_rev == v->changes)
        return v->view_clip;
    /* A HIDDEN LAYER KEEPS ITS KEYS, with every corner at zero: it draws
     * nothing and still retires on its last key, so the clip ends and
     * loops exactly where the document's does */
    ez2_str copy;
    if (ez2_str_copy(&v->doc.str, &copy) != EZ2_STR_OK)
        return v->doc.clip;
    for (int L = 0; L < copy.layer_count; L++)
        if (!layer_visible(v, L))
            for (int k = 0; k < copy.layers[L].key_count; k++)
                memset(copy.layers[L].keys[k].quad, 0, sizeof copy.layers[L].keys[k].quad);
    if (v->view_clip)
        ez2_bga_clip_free(v->view_clip);
    v->view_clip = ez2_bga_clip_open_str(&copy, v->doc.file);
    ez2_str_free(&copy);
    v->view_rev = v->changes;
    return v->view_clip ? v->view_clip : v->doc.clip;
}

/* ---- the screens that use a clip ---------------------------------------------- */

namespace {

struct ScreenRecipe { const char *manifest, *name, *label; bool session; };
/* tools/theme/review.py SCREENS: the manifest, the name ez2play --start
 * knows it by, and whether it needs a played session instead */
const ScreenRecipe kScreens[] = {
    { "warning", "warning", "warning", false },
    { "warningshort", "warningshort", "short warning", false },
    { "title", "title", "title", false },
    { "modeselect", "mode", "mode select", false },
    { "modeintro", "modeintro", "mode intro", false },
    { "interlude", "interlude", "interlude", false },
    { "select", "select", "song select (an autoplayed session)", true },
    { "result", "result", "result (an autoplayed session)", true },
    { "gameover", "gameover", "game over", false },
    { "ending", "ending", "ending", false },
    { "ranking", "name", "name entry", false },
    { "testmenu", "test", "test menu", false },
    { "tutorial", "tutorial", "tutorial", false },
};

std::string lower_slashes(std::string s)
{
    for (char &c : s)
        c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
    return s;
}

std::string base_dir()
{
    const char *b = SDL_GetBasePath();
    return b ? std::string(b) : std::string("./");
}

} // namespace

std::vector<std::pair<std::string, std::string>> screens_using(ClipView *v)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (!v->doc.game_path[0])
        return out;
    std::string want = lower_slashes(v->doc.game_path);
    if (want.size() > 5 && want.compare(want.size() - 5, 5, ".json") == 0)
        want.resize(want.size() - 5);
    for (const ScreenRecipe &r : kScreens) {
        std::string path = base_dir() + "screens/" + r.manifest + ".ini";
        size_t n = 0;
        char *text = (char *)SDL_LoadFile(path.c_str(), &n);
        if (!text)
            continue;
        std::string t = lower_slashes(std::string(text, n));
        SDL_free(text);
        if (t.find(want) != std::string::npos)
            out.push_back({ r.name, r.label });
    }
    return out;
}

void stop_launched()
{
    Editor &ed = editor();
    if (!ed.launched)
        return;
    /* SIGTERM, and SIGKILL after a few seconds (EDITOR-ROADMAP.md P) */
    SDL_KillProcess(ed.launched, false);
    for (int i = 0; i < 60 && !SDL_WaitProcess(ed.launched, false, nullptr); i++)
        SDL_Delay(50);
    SDL_KillProcess(ed.launched, true);
    SDL_WaitProcess(ed.launched, true, nullptr);
    SDL_DestroyProcess(ed.launched);
    ed.launched = nullptr;
}

void launch_screen(const std::string &name)
{
    Editor &ed = editor();
    stop_launched();
    const ScreenRecipe *r = nullptr;
    for (const ScreenRecipe &s : kScreens)
        if (name == s.name)
            r = &s;
    std::string play = base_dir() + "ez2play";
#ifdef _WIN32
    play += ".exe";
#endif
    std::vector<std::string> args = { play };
    if (!ed.exe.empty()) { args.push_back("--exe"); args.push_back(ed.exe); }
    if (!ed.root.empty()) { args.push_back("--root"); args.push_back(ed.root); }
    args.push_back("--theme");
    args.push_back(ed.theme);
    args.push_back("--windowed");
    if (r && r->session) {
        for (const char *a : { "--select", "--auto", "--mode", "5KeyMix" })
            args.push_back(a);
    } else {
        args.push_back("--start");
        args.push_back(name);
    }
    std::vector<const char *> argv;
    for (const std::string &a : args)
        argv.push_back(a.c_str());
    argv.push_back(nullptr);
    ed.launched = SDL_CreateProcess(argv.data(), false);
    if (ed.launched)
        say("launched ez2play on " + name + " with the theme (save first to see your edits)");
    else
        say(std::string("cannot launch ez2play: ") + SDL_GetError(), true);
}
