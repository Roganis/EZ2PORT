/* Textures and pictures dropped on the editor (EZ2EDIT-ROADMAP.md step 3).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * THE LAYER'S TEXTURES, in Properties: a thumbnail of each (the file the
 * clip player would draw from - core/doc_clip.c), where it comes from (the
 * game, or the theme's replacement), and a click to make it the key's.
 * The picker lists the clip's folder, the game's pictures and the theme's.
 *
 * A PICTURE DROPPED on the window (or chosen with Add picture...) is read
 * by core/picture.c - an .abm, a .dds, or through ffmpeg a PNG, JPEG, BMP,
 * WebP or a video's first frame - and written as an .abm into the theme at
 * the clip's folder, 32-bit when its alpha varies. Then either:
 *
 *   ADD it as a new texture of the selected layer (a new layer when none
 *   is selected), the key in force drawing it - or, when the layer has no
 *   key, a new key at the playhead, the picture's size, centred where it
 *   was dropped. Several pictures at once are a flipbook: all added, the
 *   key cycling through them a cell a frame.
 *
 *   REPLACE the texture the key draws: written under that texture's name
 *   into the theme, so every clip that names it draws the new picture. A
 *   picture of another size is fitted - stretch, contain or cover.
 *
 * With a layer that already draws a texture, the editor asks which.
 */
#include "editor.h"

#include "../core/edit.h"
#include "../core/picture.h"
#include "../../../ez2/scr.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <strings.h>
#include <map>
#include <mutex>

namespace {

std::map<std::string, EzTexture *> g_thumbs;

EzTexture *thumb(const std::string &path)
{
    auto it = g_thumbs.find(path);
    if (it != g_thumbs.end())
        return it->second;
    EzTexture *t = ezTextureLoad(path.c_str());
    g_thumbs[path] = t;
    return t;
}

void forget(const std::string &path)
{
    auto it = g_thumbs.find(path);
    if (it != g_thumbs.end()) {
        if (it->second)
            ezTextureFree(it->second);
        g_thumbs.erase(it);
    }
}

bool thumb_image(EzTexture *t, float size)
{
    if (!t) {
        ImGui::Dummy(ImVec2(size, size));
        return false;
    }
    int w = 1, h = 1;
    float u0, v0, u1, v1;
    ezTextureSize(t, &w, &h);
    ezTextureUV(t, &u0, &v0, &u1, &v1);
    float s = size / (float)std::max(w, h);
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + size, at.y + size), IM_COL32(40, 40, 40, 255));
    ImGui::SetCursorScreenPos(ImVec2(at.x + (size - w * s) * 0.5f, at.y + (size - h * s) * 0.5f));
    ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(t)), ImVec2(w * s, h * s),
                 ImVec2(u0, v0), ImVec2(u1, v1));
    ImGui::SetCursorScreenPos(ImVec2(at.x + size + 6, at.y));
    return true;
}

/* ---- the queue: drops and the dialog (which answers on its own thread) ---- */

struct Pending {
    std::vector<std::string> files;
    bool   have_at = false;
    ImVec2 at;                   /* window pixels */
};
std::mutex g_mu;
std::vector<Pending> g_queue;

/* the one waiting on the user's answer */
struct Asking {
    bool   open = false;
    std::string file;
    ez2_image img{};
    bool   have_at = false;
    ImVec2 canvas_at;
    int    layer = -1, cell = -1;
    int    tw = 0, th = 0;       /* the texture it would replace */
    int    fit = EZ2_FIT_STRETCH;
};
Asking g_ask;

std::string base_name(const std::string &path)
{
    size_t s = path.find_last_of("/\\");
    std::string b = s == std::string::npos ? path : path.substr(s + 1);
    size_t d = b.find_last_of('.');
    if (d != std::string::npos && d > 0)
        b = b.substr(0, d);
    for (char &c : b)
        if (!std::isalnum((unsigned char)c) && c != '_' && c != '-')
            c = '_';
    return b.empty() ? std::string("picture") : b;
}

bool file_exists(const std::string &p)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (f) fclose(f);
    return f != nullptr;
}

/* a new texture's name in the clip's folder of the theme, not taken */
std::string fresh_name(ClipView *v, const std::string &dir, const std::string &base)
{
    for (int i = 1; i < 1000; i++) {
        std::string n = base + (i > 1 ? "_" + std::to_string(i) : std::string()) + ".abm";
        bool used = file_exists(dir + "/" + n);
        for (int L = 0; L < v->doc.str.layer_count && !used; L++)
            for (int t = 0; t < v->doc.str.layers[L].texture_count; t++)
                if (!strcasecmp(v->doc.str.layers[L].textures[t], n.c_str()))
                    used = true;
        if (!used)
            return n;
    }
    return base + ".abm";
}

ImVec2 to_canvas(ClipView *v, ImVec2 window)
{
    int cw = 640, ch = 480;
    ezGetCanvas(&cw, &ch);
    ImVec2 c((window.x - v->canvas_p0.x) / v->canvas_zoom, (window.y - v->canvas_p0.y) / v->canvas_zoom);
    if (c.x < 0 || c.y < 0 || c.x > cw || c.y > ch)
        return ImVec2(cw * 0.5f, ch * 0.5f);
    return c;
}

void after_files_changed(ClipView *v)
{
    ez2_doc_clip_reopen(&v->doc);        /* every texture read again */
    v->changes++;
    v->view_rev = -1;
    tree_touch();
}

/* ADD: the pictures written as new textures of layer L (a new layer when
 * L is not a sprite layer), the key in force drawing the first */
void add_pictures(ClipView *v, int L, std::vector<ez2_image> &imgs,
                  const std::vector<std::string> &files, ImVec2 at)
{
    char dir[2200];
    ez2_doc_clip_texture_dir(&v->doc, editor().theme.c_str(), dir, sizeof dir);
    std::vector<std::string> names;
    std::string report;
    for (size_t i = 0; i < imgs.size(); i++) {
        /* AN .abm ALREADY IN THE CLIP'S FOLDER of the theme is used by its
         * name, not copied beside itself */
        std::string src = files[i];
        size_t cut = src.find_last_of("/\\");
        std::string src_dir = cut == std::string::npos ? "." : src.substr(0, cut);
        std::string src_leaf = cut == std::string::npos ? src : src.substr(cut + 1);
        if (src_dir == dir && src_leaf.size() > 4 &&
            !strcasecmp(src_leaf.c_str() + src_leaf.size() - 4, ".abm")) {
            names.push_back(src_leaf);
            if (i == 0)
                report = src_leaf + " (already in the theme)";
            continue;
        }
        std::string n = fresh_name(v, dir, base_name(files[i]));
        std::string path = std::string(dir) + "/" + n;
        int bits = ez2_picture_write_abm(&imgs[i], path.c_str());
        if (!bits) {
            say("cannot write " + path, true);
            return;
        }
        forget(path);
        names.push_back(n);
        if (i == 0)
            report = n + " (" + std::to_string(bits) + "-bit, " + std::to_string(imgs[i].width) + "x" +
                     std::to_string(imgs[i].height) + ")";
    }
    ez2_str &s = v->doc.str;
    edit_begin(v, imgs.size() > 1 ? "add flipbook" : "add picture");
    if (L <= 0 || L >= s.layer_count)
        L = ez2_edit_layer_add(&s, s.layer_count);
    int first = -1;
    for (const std::string &n : names) {
        int t = ez2_edit_texture_index(&s, L, n.c_str());
        if (first < 0)
            first = t;
    }
    int p = target_pose(v, L);
    if (p < 0 || v->layer != L) {
        p = ez2_tween_active(&s.layers[L], v->frame);
    }
    if (p < 0) {
        /* a new key at the playhead: the picture's size, centred where it
         * was dropped */
        ez2_str_key k;
        memset(&k, 0, sizeof k);
        float w = (float)imgs[0].width, h = (float)imgs[0].height;
        k.pos[0] = std::round(at.x);
        k.pos[1] = std::round(at.y);
        k.quad[0] = -w / 2; k.quad[1] = w / 2; k.quad[2] = w / 2; k.quad[3] = -w / 2;
        k.quad[4] = -h / 2; k.quad[5] = -h / 2; k.quad[6] = h / 2; k.quad[7] = h / 2;
        k.uv0[2] = k.uv0[3] = 1;
        k.uv1[2] = k.uv1[3] = 1;
        for (int c = 0; c < 4; c++) k.color[c] = 255;
        k.src_blend = 5;
        k.dst_blend = 6;
        k.anim_delta = INFINITY;
        k.texture_id = (float)first;
        p = ez2_tween_add_pose(&s, L, v->frame, &k);
    } else {
        s.layers[L].keys[p].texture_id = (float)first;
    }
    if (p >= 0 && names.size() > 1) {
        /* a flipbook: forward, looping, a cell a frame */
        int d = ez2_tween_ensure_delta(&s.layers[L], p);
        if (d >= 0) {
            s.layers[L].keys[d].anim_type = 3;
            s.layers[L].keys[d].anim_delta = 1.0f;
        }
    }
    edit_end(v);
    after_files_changed(v);
    v->layer = L;
    v->key_frame = p >= 0 ? s.layers[L].keys[p].framenum : -1;
    say("added " + report + (names.size() > 1 ? " and " + std::to_string(names.size() - 1) + " more, a flipbook," : "") +
        " to layer " + std::to_string(L) + " - written in the theme");
}

/* REPLACE: the picture written under the name of the texture layer L's key
 * draws, into the theme - fitted to that texture's size */
void replace_texture(ClipView *v, int L, int cell, const ez2_image &img, int fit)
{
    ez2_str_layer &la = v->doc.str.layers[L];
    char dir[2200], alt[EZ2_STR_NAME + 8];
    ez2_doc_clip_texture_dir(&v->doc, editor().theme.c_str(), dir, sizeof dir);
    /* a .bmp name is read as its .abm (the game's loader): written as that */
    if (!ez2_scr_asset_name(la.textures[cell], ".abm", alt, sizeof alt))
        snprintf(alt, sizeof alt, "%s", la.textures[cell]);
    std::string path = std::string(dir) + "/" + alt;
    ez2_image fitted{};
    const ez2_image *out = &img;
    int tw = g_ask.tw, th = g_ask.th;
    if (tw > 0 && th > 0 && (tw != img.width || th != img.height)) {
        if (!ez2_picture_fit(&img, tw, th, (ez2_fit)fit, &fitted)) {
            say("cannot fit the picture", true);
            return;
        }
        out = &fitted;
    }
    int bits = ez2_picture_write_abm(out, path.c_str());
    if (fitted.rgba)
        ez2_image_free(&fitted);
    if (!bits) {
        say("cannot write " + path, true);
        return;
    }
    forget(path);
    after_files_changed(v);
    say("replaced " + std::string(la.textures[cell]) + " in the theme (" + std::to_string(bits) + "-bit, " +
        std::to_string(out == &img ? img.width : tw) + "x" + std::to_string(out == &img ? img.height : th) +
        "); the file it replaced, if the theme had one, is its .bak1");
}

/* the texture layer L's key draws, and its size: -1 when none */
int current_cell(ClipView *v, int L, int *w, int *h)
{
    if (L <= 0 || L >= v->doc.str.layer_count)
        return -1;
    int p = target_pose(v, L);
    const ez2_str_layer &la = v->doc.str.layers[L];
    int cell = p >= 0 ? (int)la.keys[p].texture_id : -1;
    if (cell < 0 || cell >= la.texture_count)
        return -1;
    char file[2200];
    ez2_image im;
    char err[256];
    *w = *h = 0;
    if (ez2_doc_clip_texture_file(&v->doc, la.textures[cell], file, sizeof file) &&
        ez2_picture_load(file, &im, err, sizeof err)) {
        *w = im.width;
        *h = im.height;
        ez2_image_free(&im);
    }
    return cell;
}

bool is_clip_file(const std::string &f)
{
    std::string l = f;
    for (char &c : l) c = (char)std::tolower((unsigned char)c);
    auto ends = [&](const char *t) { size_t n = strlen(t); return l.size() >= n && l.compare(l.size() - n, n, t) == 0; };
    return ends(".str") || ends(".str.json");
}

} // namespace

/* decision: 0 ask when it matters, 1 add, 2 replace (with `fit`) */
void import_now(const std::vector<std::string> &files, int decision, int fit, bool have_at, ImVec2 window_at)
{
    std::vector<std::string> pics;
    for (const std::string &f : files) {
        if (is_clip_file(f))
            open_clip(f.c_str());
        else
            pics.push_back(f);
    }
    if (pics.empty())
        return;
    ClipView *v = editor().current();
    if (!v) {
        say("open a clip first, then drop pictures on it", true);
        return;
    }
    std::vector<ez2_image> imgs;
    std::vector<std::string> ok;
    for (const std::string &f : pics) {
        ez2_image im;
        char err[600];
        if (ez2_picture_load(f.c_str(), &im, err, sizeof err)) {
            imgs.push_back(im);
            ok.push_back(f);
        } else {
            say(err, true);
        }
    }
    if (imgs.empty())
        return;
    ImVec2 at = have_at ? to_canvas(v, window_at) : ImVec2(320, 240);
    int tw = 0, th = 0;
    int cell = imgs.size() == 1 ? current_cell(v, v->layer, &tw, &th) : -1;
    if (cell >= 0 && decision == 0) {
        g_ask = Asking();
        g_ask.open = true;
        g_ask.file = ok[0];
        g_ask.img = imgs[0];
        g_ask.have_at = have_at;
        g_ask.canvas_at = at;
        g_ask.layer = v->layer;
        g_ask.cell = cell;
        g_ask.tw = tw;
        g_ask.th = th;
        return;                          /* import_modal asks */
    }
    if (decision == 2 && cell >= 0) {
        g_ask.tw = tw;
        g_ask.th = th;
        replace_texture(v, v->layer, cell, imgs[0], fit);
    } else {
        add_pictures(v, v->layer, imgs, ok, at);
    }
    for (ez2_image &im : imgs)
        ez2_image_free(&im);
}

void queue_import(const std::vector<std::string> &files, bool have_at, ImVec2 window_at)
{
    std::lock_guard<std::mutex> lock(g_mu);
    Pending p;
    p.files = files;
    p.have_at = have_at;
    p.at = window_at;
    g_queue.push_back(p);
}

void imports_frame()
{
    std::vector<Pending> q;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        q.swap(g_queue);
    }
    for (Pending &p : q)
        import_now(p.files, 0, EZ2_FIT_STRETCH, p.have_at, p.at);
}

void import_modal()
{
    if (g_ask.open && !ImGui::IsPopupOpen("Picture"))
        ImGui::OpenPopup("Picture");
    if (!ImGui::BeginPopupModal("Picture", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ClipView *v = editor().current();
    bool close = false;
    if (!v || g_ask.layer >= v->doc.str.layer_count) {
        close = true;
    } else {
        const char *name = v->doc.str.layers[g_ask.layer].textures[g_ask.cell];
        ImGui::Text("%s  (%dx%d)", g_ask.file.c_str(), g_ask.img.width, g_ask.img.height);
        ImGui::Separator();
        if (ImGui::Button("Add it as a new texture of this layer")) {
            std::vector<ez2_image> one = { g_ask.img };
            add_pictures(v, g_ask.layer, one, { g_ask.file }, g_ask.canvas_at);
            close = true;
        }
        ImGui::Spacing();
        ImGui::Text("or replace %s (%dx%d) in the theme - every clip that names it", name, g_ask.tw, g_ask.th);
        bool differ = g_ask.tw > 0 && (g_ask.tw != g_ask.img.width || g_ask.th != g_ask.img.height);
        if (differ) {
            ImGui::TextDisabled("the sizes differ:");
            ImGui::RadioButton("stretch", &g_ask.fit, EZ2_FIT_STRETCH);
            ImGui::SameLine();
            ImGui::RadioButton("contain", &g_ask.fit, EZ2_FIT_CONTAIN);
            ImGui::SameLine();
            ImGui::RadioButton("cover", &g_ask.fit, EZ2_FIT_COVER);
        }
        if (ImGui::Button("Replace it")) {
            replace_texture(v, g_ask.layer, g_ask.cell, g_ask.img, g_ask.fit);
            close = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
            close = true;
    }
    if (close) {
        ez2_image_free(&g_ask.img);
        g_ask.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void SDLCALL on_pictures_picked(void *, const char *const *files, int)
{
    std::vector<std::string> f;
    for (int i = 0; files && files[i]; i++)
        f.push_back(files[i]);
    if (!f.empty())
        queue_import(f, false, ImVec2(0, 0));
}

void add_picture_dialog()
{
    static const SDL_DialogFileFilter filters[] = {
        { "Pictures", "png;jpg;jpeg;bmp;webp;gif;tga;abm;dds" },
        { "Video (its first frame)", "mp4;webm;mkv;avi;mov;wmv;asf" },
        { "All files", "*" },
    };
    SDL_ShowOpenFileDialog(on_pictures_picked, nullptr,
                           static_cast<SDL_Window *>(ezPlatformWindow()), filters, 3, nullptr, true);
}

void texture_panel(ClipView *v, int L)
{
    ez2_str &s = v->doc.str;
    ez2_str_layer &la = s.layers[L];
    char head[64];
    snprintf(head, sizeof head, "Textures (%d)", la.texture_count);
    if (!ImGui::TreeNodeEx("##texs", ImGuiTreeNodeFlags_DefaultOpen, "%s", head))
        return;
    if (ImGui::SmallButton("Add picture..."))
        add_picture_dialog();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("or drop pictures on the window: several at once are a flipbook");
    ImGui::SameLine();
    if (ImGui::SmallButton("From the folder..."))
        ImGui::OpenPopup("##folder");
    if (ImGui::BeginPopup("##folder")) {
        static char names[512][128];
        static int flags[512];
        int n = ez2_doc_clip_folder(&v->doc, editor().root.c_str(), editor().theme.c_str(), names, flags, 512);
        if (n == 0)
            ImGui::TextDisabled("no pictures in the clip's folder");
        ImGui::BeginChild("##fl", ImVec2(360, std::min(400.0f, n * 22.0f + 8)), ImGuiChildFlags_None);
        for (int i = 0; i < n; i++) {
            char label[200];
            snprintf(label, sizeof label, "%s%s", names[i], flags[i] ? "   (theme)" : "");
            if (ImGui::Selectable(label)) {
                int p = target_pose(v, L);
                edit_begin(v, "texture");
                int t = ez2_edit_texture_index(&s, L, names[i]);
                if (p >= 0 && t >= 0)
                    s.layers[L].keys[p].texture_id = (float)t;
                edit_end(v);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndChild();
        ImGui::EndPopup();
    }
    int p = target_pose(v, L);
    int cell = p >= 0 ? (int)la.keys[p].texture_id : -1;
    for (int t = 0; t < la.texture_count; t++) {
        ImGui::PushID(t);
        char file[2200];
        bool found = ez2_doc_clip_texture_file(&v->doc, la.textures[t], file, sizeof file);
        ImVec2 row0 = ImGui::GetCursorScreenPos();
        thumb_image(found ? thumb(file) : nullptr, 36.0f);
        ImGui::BeginGroup();
        ImGui::Text("%d  %s%s", t, la.textures[t], t == cell ? "   <- the key's" : "");
        if (!found) {
            ImGui::TextColored(ImVec4(1, 0.5f, 0.5f, 1), "missing");
        } else {
            /* THE TEXTURE LOADER ASKS THE THEMES for any path under the game
             * root (ezPathHdResolve - a replacement is drawn at the original's
             * size), so the file found beside the clip may not be the one
             * drawn: say which is */
            char themed[2200];
            bool own = !editor().theme.empty() && strncmp(file, editor().theme.c_str(), editor().theme.size()) == 0;
            bool over = !own && ezPathHdResolve(file, themed, (int)sizeof themed);
            int w = 0, h = 0;
            if (EzTexture *tx = thumb(file))
                ezTextureSize(tx, &w, &h);
            ImGui::TextDisabled("%dx%d, %s", w, h, own ? "the theme's" : over ? "the theme's, over the game's" : "the game's");
        }
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(row0);
        if (ImGui::InvisibleButton("##use", ImVec2(ImGui::GetContentRegionAvail().x, 38)) && p >= 0 && t != cell) {
            value_begin(v, L, p, "texture");
            v->doc.str.layers[L].keys[p].texture_id = (float)t;
            value_changed(v);
            value_end(v);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\nclick: the key draws this one", found ? file : "not found");
        ImGui::PopID();
    }
    ImGui::TreePop();
}
