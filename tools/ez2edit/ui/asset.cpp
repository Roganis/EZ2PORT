/* The Asset panel: the tree's row as a theme sees it (EZ2EDIT-ROADMAP.md
 * step 6).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The row last clicked in the Tree, whatever it is: a TEXTURE (the game's
 * and the theme's side by side; export as PNG, import a picture in the
 * game file's format, reset), a FLIPBOOK (scrub its frames; import frames
 * from pictures, a zip, a folder or a video; a still; reset), a MOVIE
 * (played here, from the theme's .mp4 when it has one; import a video or
 * pictures; reset), a SOUND (auditioned through the port's own mixer;
 * export as WAV, import any audio, reset), a CLIP (its textures out as a
 * zip). The work is core/assets.c; this is the buttons, and the file
 * dialogs - which a --script answers with `pick`, so the scripted test
 * presses the same buttons a hand does. A drop on this panel imports into
 * the row shown.
 */
#include "editor.h"

#include "imgui_internal.h"                 /* ImRect */

#include "../core/assets.h"
#include "../core/tree.h"
#include "../../../ez2/abm.h"
#include "../../../ez2/dds.h"
#include "../../../ez2/file.h"
#include "../../../ez2/textspec.h"
#include "../../../scene/bga.h"
#ifdef EZ2_HAVE_VIDEO
#include "../../../media/video.h"
#endif

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <strings.h>

namespace {

/* =========================================================================
 * file dialogs, answered on the main thread - or by a script
 * ========================================================================= */

using Picked = std::function<void(const std::vector<std::string> &)>;
std::mutex g_dlg_mu;
std::vector<std::vector<std::string>> g_dlg_answers;   /* from the dialog's thread */
Picked g_dlg_then;                                       /* the one waiting */
bool   g_dlg_waiting = false;

void SDLCALL on_picked(void *, const char *const *files, int)
{
    std::vector<std::string> out;
    for (int i = 0; files && files[i]; i++)
        out.push_back(files[i]);
    std::lock_guard<std::mutex> lock(g_dlg_mu);
    g_dlg_answers.push_back(out);
}

enum Ask { ASK_OPEN, ASK_OPEN_MANY, ASK_FOLDER, ASK_SAVE };

void ask(Ask kind, const char *what, const SDL_DialogFileFilter *filters, int nf, const char *name,
         Picked then)
{
    g_dlg_then = then;
    g_dlg_waiting = true;
    if (script_active()) {
        printf("ez2edit: asks for %s (the script picks)\n", what);
        return;
    }
    SDL_Window *w = static_cast<SDL_Window *>(ezPlatformWindow());
    switch (kind) {
    case ASK_OPEN:
    case ASK_OPEN_MANY:
        SDL_ShowOpenFileDialog(on_picked, nullptr, w, filters, nf, nullptr, kind == ASK_OPEN_MANY);
        break;
    case ASK_FOLDER:
        SDL_ShowOpenFolderDialog(on_picked, nullptr, w, nullptr, false);
        break;
    case ASK_SAVE:
        SDL_ShowSaveFileDialog(on_picked, nullptr, w, filters, nf, name);
        break;
    }
}

const SDL_DialogFileFilter F_PICTURES[] = {
    { "Pictures", "png;jpg;jpeg;bmp;webp;tga;tif;tiff;abm;dds" },
    { "All files", "*" },
};
const SDL_DialogFileFilter F_FRAMES[] = {
    { "Pictures, a zip or a video", "png;jpg;jpeg;bmp;webp;tga;abm;dds;zip;gif;mp4;webm;mkv;avi;mov;wmv" },
    { "All files", "*" },
};
const SDL_DialogFileFilter F_VIDEO[] = {
    { "Video or pictures", "mp4;m4v;mov;webm;mkv;avi;wmv;gif;png;jpg;zip" },
    { "All files", "*" },
};
const SDL_DialogFileFilter F_AUDIO[] = {
    { "Audio", "wav;ogg;mp3;flac;m4a;aac;opus" },
    { "All files", "*" },
};
const SDL_DialogFileFilter F_PNG[] = { { "PNG", "png" } };
const SDL_DialogFileFilter F_ZIP[] = { { "Zip", "zip" } };
const SDL_DialogFileFilter F_WAV[] = { { "WAV", "wav" } };

/* =========================================================================
 * what is shown
 * ========================================================================= */

int g_fit = EZ2_ASSET_FIT_NONE;
int g_fps = 60;
ImRect g_panel;                          /* where the panel was, for drops */

struct Shown {
    const ez2_tree_node *node = nullptr;
    std::string path, clip;              /* a run's first frame for a flipbook */
    enum { NONE, TEXTURE, RUN, MOVIE, SOUND, CLIP } kind = NONE;
    /* a texture, or the run's frame on show */
    EzTexture *game = nullptr, *mine = nullptr;
    int gw = 0, gh = 0, gbpp = 0, mw = 0, mh = 0, tkind = 0;
    std::string mine_file;
    /* a flipbook */
    std::vector<std::string> run;
    int frame = 0, frame_shown = -1;
    /* a movie */
#ifdef EZ2_HAVE_VIDEO
    ez2_video *video = nullptr;
#endif
    EzTexture *vtex = nullptr;
    std::string vfile;
    bool vplay = true;
    uint64_t vt0 = 0;
    /* a sound */
    EzSound *sound = nullptr;
    std::string sfile;
    bool stale = true;
};
Shown g_s;

void free_textures()
{
    if (g_s.game) ezTextureFree(g_s.game);
    if (g_s.mine) ezTextureFree(g_s.mine);
    g_s.game = g_s.mine = nullptr;
}

void close_media()
{
#ifdef EZ2_HAVE_VIDEO
    if (g_s.video) ez2_video_close(g_s.video);
    g_s.video = nullptr;
#endif
    if (g_s.vtex) ezTextureFree(g_s.vtex);
    g_s.vtex = nullptr;
    if (g_s.sound) {
        ezSoundStop(g_s.sound);
        ezSoundFree(g_s.sound);
    }
    g_s.sound = nullptr;
}

/* a texture file as the game shows it: 16/24-bit art keyed on black */
EzTexture *load_file(const std::string &file, int *w, int *h, int *bpp)
{
    ez2_image img{};
    if (strcasecmp(file.c_str() + (file.size() > 4 ? file.size() - 4 : 0), ".dds") == 0) {
        if (!ez2_dds_read_rgba(file.c_str(), &img.rgba, &img.width, &img.height))
            return nullptr;
        img.bpp = 32;
    } else {
        size_t n = 0;
        unsigned char *b = ez2_file_read(file.c_str(), &n);
        int rc = b ? ez2_abm_decode(b, n, &img) : -1;
        free(b);
        if (rc != EZ2_ABM_OK)
            return nullptr;
        if (!img.has_alpha)
            ez2_image_punch_key(&img, 0);
    }
    EzTexture *t = ezTextureFromPixels(img.rgba, img.width, img.height);
    if (w) *w = img.width;
    if (h) *h = img.height;
    if (bpp) *bpp = img.bpp;
    ez2_image_free(&img);
    return t;
}

void load_texture(const std::string &rel)
{
    Editor &ed = editor();
    char g[1100], mine[4][1024];
    free_textures();
    g_s.gw = g_s.gh = g_s.gbpp = g_s.mw = g_s.mh = 0;
    g_s.mine_file.clear();
    if (ez2_asset_texture_file(ed.root.c_str(), rel.c_str(), g, sizeof g))
        g_s.game = load_file(g, &g_s.gw, &g_s.gh, &g_s.gbpp);
    int n = ez2_asset_theme_textures(ed.theme.c_str(), rel.c_str(), mine, 4);
    if (n) {
        g_s.mine_file = mine[0];
        g_s.mine = load_file(mine[0], &g_s.mw, &g_s.mh, nullptr);
    }
}

void refresh()
{
    Editor &ed = editor();
    const ez2_tree_node *n = tree_focus();
    if (n != g_s.node) {
        g_s.stale = true;
        g_s.frame = 0;
    }
    if (!g_s.stale)
        return;
    g_s.stale = false;
    free_textures();
    close_media();
    g_s.node = n;
    g_s.kind = Shown::NONE;
    g_s.run.clear();
    g_s.frame_shown = -1;
    if (!n)
        return;
    g_s.path = n->nrun ? n->run[0] : n->path ? n->path : "";
    g_s.clip = n->clip ? n->clip : "";
    const char *p = g_s.path.c_str();
    auto ends = [&](const char *t) { size_t a = strlen(p), b = strlen(t); return a >= b && !strcasecmp(p + a - b, t); };
    if (g_s.path.empty())
        return;
    if (n->nrun) {
        static char run[4096][512];
        int nr = ez2_asset_run(ed.root.c_str(), p, run, 4096);
        for (int i = 0; i < nr; i++)
            g_s.run.push_back(run[i]);
        g_s.kind = Shown::RUN;
        if (g_s.frame >= nr)
            g_s.frame = 0;
    } else if (ends(".abm") || ends(".bmp") || ends(".dds")) {
        g_s.kind = Shown::TEXTURE;
        load_texture(g_s.path);
        g_s.tkind = ez2_asset_texture_kind(ed.root.c_str(), g_s.clip.c_str(), p);
    } else if (ends(".spv") || ends(".mp4")) {
        g_s.kind = Shown::MOVIE;
        char f[1100];
        g_s.vfile = ez2_asset_movie_file(ed.root.c_str(), ed.theme.c_str(), p, f, sizeof f) ? f : "";
#ifdef EZ2_HAVE_VIDEO
        if (!g_s.vfile.empty() && ez2_video_open(g_s.vfile.c_str(), &g_s.video) != 0)
            g_s.video = nullptr;
#endif
        g_s.vt0 = SDL_GetTicksNS();
    } else if (ends(".ssf") || ends(".wav")) {
        g_s.kind = Shown::SOUND;
        char f[1100];
        g_s.sfile = ez2_asset_sound_file(ed.root.c_str(), ed.theme.c_str(), p, f, sizeof f) ? f : "";
    } else if (ends(".str")) {
        g_s.kind = Shown::CLIP;
    }
}

/* =========================================================================
 * after a write: the badges, the open documents, what is shown
 * ========================================================================= */

void written(bool ok, const char *msg)
{
    say(msg, !ok);
    tree_touch();
    g_s.stale = true;
    for (auto &d : editor().docs) {
        ClipView *v = d.get();
        if (v->is_scene) {
            ez2_doc_scene_refresh(&v->scn);
        } else {
            ez2_doc_clip_reopen(&v->doc);    /* every texture read again */
            v->view_rev = -1;
        }
        v->changes++;
    }
}

bool tab_open_on(const std::string &clip)
{
    Editor &ed = editor();
    ez2_doc_clip d;
    char err[600];
    bool open = false;
    if (clip.empty() || !ez2_doc_clip_open(&d, ed.root.c_str(), clip.c_str(), err, sizeof err))
        return false;
    for (auto &v : ed.docs)
        open |= !strcmp(view_file(v.get()), d.file);
    ez2_doc_clip_close(&d);
    return open;
}

/* =========================================================================
 * the buttons
 * ========================================================================= */

void button_spot(const char *name) { spot_item(name); }

bool btn(const char *label, const char *spot, bool enabled = true, const char *tip = nullptr)
{
    ImGui::BeginDisabled(!enabled);
    bool b = ImGui::Button(label);
    ImGui::EndDisabled();
    button_spot(spot);
    if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", tip);
    return b;
}

void fit_combo()
{
    static const char *const names[] = { "no fit", "fit: stretch", "fit: contain", "fit: cover" };
    static const char *const spots[] = { "fit:none", "fit:stretch", "fit:contain", "fit:cover" };
    ImGui::SetNextItemWidth(130);
    if (ImGui::BeginCombo("##fit", names[g_fit + 1])) {
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(names[i], g_fit + 1 == i))
                g_fit = i - 1;
            spot_item(spots[i]);
        }
        ImGui::EndCombo();
    }
    button_spot("asset-fit");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("a picture of the game's size (or twice it, for the pack's .dds) goes in as it is;\n"
                          "another size is scaled this way, or refused");
}

void show_image(EzTexture *t, int w, int h, float maxw)
{
    if (!t || w <= 0 || h <= 0) {
        ImGui::TextDisabled("(nothing)");
        return;
    }
    float s = std::min(1.0f, maxw / (float)w);
    if (s * h > 200.0f)
        s = 200.0f / h;
    ImVec2 p = ImGui::GetCursorScreenPos(), sz((float)w * s, (float)h * s);
    /* a checkerboard shows what is transparent */
    ImDrawList *dl = ImGui::GetWindowDrawList();
    for (float y = 0; y < sz.y; y += 8)
        for (float x = 0; x < sz.x; x += 8)
            dl->AddRectFilled(ImVec2(p.x + x, p.y + y), ImVec2(p.x + std::min(x + 8, sz.x), p.y + std::min(y + 8, sz.y)),
                              ((int)(x / 8) + (int)(y / 8)) & 1 ? IM_COL32(60, 60, 60, 255) : IM_COL32(40, 40, 40, 255));
    ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezTextureGL(t)), sz);
}

void texture_view()
{
    Editor &ed = editor();
    const char *p = g_s.path.c_str();
    if (btn("Export PNG...", "asset-export")) {
        std::string rel = g_s.path, clip = g_s.clip;
        std::string leaf = rel.substr(rel.find_last_of('/') + 1);
        ask(ASK_SAVE, "a PNG to write", F_PNG, 1, (leaf + ".png").c_str(), [rel, clip](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            bool ok = ez2_asset_export_png(editor().root.c_str(), editor().theme.c_str(), rel.c_str(), clip.c_str(),
                                           -1, f[0].c_str(), msg, sizeof msg);
            say(msg, !ok);
        });
    }
    ImGui::SameLine();
    if (btn("Import picture...", "asset-import", !ed.theme.empty())) {
        std::string rel = g_s.path;
        ask(ASK_OPEN, "a picture", F_PICTURES, 2, nullptr, [rel](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            bool ok = ez2_asset_import_texture(editor().root.c_str(), editor().theme.c_str(), rel.c_str(),
                                               f[0].c_str(), g_fit, msg, sizeof msg);
            written(ok, msg);
        });
    }
    if (btn("Reset", "asset-reset", g_s.mine != nullptr, "the theme's copy (and its backups) deleted")) {
        char msg[600];
        written(ez2_asset_reset_texture(ed.theme.c_str(), p, msg, sizeof msg), msg);
    }
    ImGui::SameLine();
    fit_combo();
    if (ez2_textspec_has(p)) {
        if (btn("Edit its text plate", "asset-plate", true,
                "the port draws this texture's words itself (TEXT.md): their font, style and place"))
            text_open(p);
    }
    if (g_s.tkind) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.8f, 0.4f, 1));
        ImGui::TextWrapped("%s", g_s.tkind == 1
            ? "additive: black is its transparency, alpha is ignored - paint on black"
            : "a mask: it decides where the plate beside it shows - keep it black and white");
        ImGui::PopStyleColor();
    }
    float half = (ImGui::GetContentRegionAvail().x - 12) / 2;
    ImGui::BeginGroup();
    ImGui::TextDisabled("the game's");
    ImGui::TextDisabled("%dx%d %d-bit", g_s.gw, g_s.gh, g_s.gbpp);
    show_image(g_s.game, g_s.gw, g_s.gh, half);
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (g_s.mine) {
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "the theme's");
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "%dx%d%s", g_s.mw, g_s.mh,
                           g_s.mw == g_s.gw * 2 ? " (2x .dds)" : "");
        show_image(g_s.mine, g_s.mw, g_s.mh, half);
    } else {
        ImGui::TextDisabled("the theme");
        ImGui::TextDisabled("has no copy");
    }
    ImGui::EndGroup();
}

void run_view()
{
    Editor &ed = editor();
    int nr = (int)g_s.run.size();
    ImGui::Text("a flipbook of %d frames", nr);
    std::string first = g_s.path, clip = g_s.clip;
    auto import_frames = [first](const std::vector<std::string> &f) {
        char msg[2600];
        if (f.empty()) return;
        std::vector<const char *> fs;
        for (auto &x : f) fs.push_back(x.c_str());
        bool ok = ez2_asset_import_run(editor().root.c_str(), editor().theme.c_str(), first.c_str(),
                                       fs.data(), (int)fs.size(), g_fit, msg, sizeof msg);
        written(ok, msg);
    };
    if (btn("Import frames...", "asset-import", !ed.theme.empty(),
            "pictures (in name order), a zip, or a video - resampled to the run's length"))
        ask(ASK_OPEN_MANY, "the frames", F_FRAMES, 2, nullptr, import_frames);
    ImGui::SameLine();
    if (btn("...a folder", "asset-import-folder", !ed.theme.empty()))
        ask(ASK_FOLDER, "a folder of frames", nullptr, 0, nullptr, import_frames);
    bool busy = tab_open_on(clip);
    if (btn("Still...", "asset-still", !ed.theme.empty() && !clip.empty() && !busy,
            clip.empty() ? "the run is not under a clip here - pick it from the clip's texture rows"
            : busy ? "the clip is open in a tab: close it first"
                   : "one picture for the whole run: the clip's layers rewritten to show it")) {
        ask(ASK_OPEN, "the still", F_PICTURES, 2, nullptr, [first, clip](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            bool ok = ez2_asset_still(editor().root.c_str(), editor().theme.c_str(), first.c_str(), clip.c_str(),
                                      f[0].c_str(), g_fit, msg, sizeof msg);
            written(ok, msg);
        });
    }
    ImGui::SameLine();
    if (btn("Export zip...", "asset-export", nr > 0)) {
        std::vector<std::string> run = g_s.run;
        ask(ASK_SAVE, "a zip to write", F_ZIP, 1, "frames.zip", [run](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            std::vector<const char *> ps;
            for (auto &x : run) ps.push_back(x.c_str());
            int n = ez2_asset_export_set(editor().root.c_str(), editor().theme.c_str(), ps.data(), (int)ps.size(),
                                         nullptr, 0, f[0].c_str(), 0, msg, sizeof msg);
            say(msg, n == 0);
        });
    }
    ImGui::SameLine();
    if (btn("Reset", "asset-reset", !busy, busy ? "the clip is open in a tab: close it first"
                                                : "the theme's frames deleted, and a still's clip")) {
        char msg[600];
        written(ez2_asset_reset_run(ed.root.c_str(), ed.theme.c_str(), first.c_str(), clip.c_str(), msg, sizeof msg),
                msg);
    }
    fit_combo();
    if (nr) {
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##frame", &g_s.frame, 0, nr - 1, "frame %d");
        if (g_s.frame != g_s.frame_shown) {
            load_texture(g_s.run[g_s.frame]);
            g_s.frame_shown = g_s.frame;
        }
        float half = (ImGui::GetContentRegionAvail().x - 12) / 2;
        ImGui::BeginGroup();
        ImGui::TextDisabled("the game's");
        ImGui::TextDisabled("%s", g_s.run[g_s.frame].substr(g_s.run[g_s.frame].find_last_of('/') + 1).c_str());
        show_image(g_s.game, g_s.gw, g_s.gh, half);
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        if (g_s.mine) {
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "the theme's");
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "%dx%d", g_s.mw, g_s.mh);
            show_image(g_s.mine, g_s.mw, g_s.mh, half);
        } else {
            ImGui::TextDisabled("the theme");
            ImGui::TextDisabled("has no copy");
        }
        ImGui::EndGroup();
    }
}

void movie_view()
{
    Editor &ed = editor();
    bool mine = !g_s.vfile.empty() && !ed.theme.empty() && g_s.vfile.compare(0, ed.theme.size(), ed.theme) == 0;
    ImGui::TextColored(mine ? ImVec4(0.45f, 0.85f, 0.45f, 1) : ImVec4(0.7f, 0.7f, 0.7f, 1), "%s",
                       mine ? "the theme's movie" : "the game's movie");
    std::string rel = g_s.path;
    if (btn("Import video...", "asset-import", !ed.theme.empty(),
            "any video (copied when it is already h264 / vp9 in yuv420p, else re-encoded by ffmpeg),\n"
            "or pictures, encoded at the rate beside")) {
        ask(ASK_OPEN_MANY, "a video or pictures", F_VIDEO, 2, nullptr, [rel](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            std::vector<const char *> fs;
            for (auto &x : f) fs.push_back(x.c_str());
            bool ok = ez2_asset_import_movie(editor().root.c_str(), editor().theme.c_str(), rel.c_str(),
                                             fs.data(), (int)fs.size(), g_fps, msg, sizeof msg);
            written(ok, msg);
        });
    }
    ImGui::SameLine();
    if (btn("Reset", "asset-reset", mine)) {
        char msg[600];
        close_media();
        written(ez2_asset_reset_movie(ed.root.c_str(), ed.theme.c_str(), rel.c_str(), msg, sizeof msg), msg);
    }
    if (!ez2_asset_have_ffmpeg())
        ImGui::TextColored(ImVec4(1, 0.8f, 0.4f, 1), "no ffmpeg on the PATH: only an h264 .mp4 can go in");
    ImGui::SetNextItemWidth(100);
    ImGui::InputInt("fps for pictures", &g_fps);
    if (g_fps < 1) g_fps = 1;
    if (g_fps > 120) g_fps = 120;
#ifdef EZ2_HAVE_VIDEO
    if (g_s.video) {
        int w = ez2_video_width(g_s.video), h = ez2_video_height(g_s.video);
        if (g_s.vplay) {
            double t = (double)(SDL_GetTicksNS() - g_s.vt0) / 1e9;
            if (ez2_video_advance(g_s.video, t) == 0 && ez2_video_time(g_s.video) >= 0 &&
                t > ez2_video_duration(g_s.video) && ez2_video_duration(g_s.video) > 0) {
                ez2_video_rewind(g_s.video);     /* it loops, as a screen's background does */
                g_s.vt0 = SDL_GetTicksNS();
            }
            if (const unsigned char *px = ez2_video_pixels(g_s.video)) {
                if (!g_s.vtex)
                    g_s.vtex = ezTextureFromPixels(px, w, h);
                else
                    ezTextureUpdate(g_s.vtex, px);
            }
        }
        ImGui::TextDisabled("%dx%d, %s, %.1f s", w, h, ez2_video_codec(g_s.video), ez2_video_duration(g_s.video));
        show_image(g_s.vtex, w, h, ImGui::GetContentRegionAvail().x);
        if (ImGui::SmallButton(g_s.vplay ? "Pause" : "Play")) {
            g_s.vplay = !g_s.vplay;
            if (g_s.vplay) {
                ez2_video_rewind(g_s.video);
                g_s.vt0 = SDL_GetTicksNS();
            }
        }
    } else {
        ImGui::TextDisabled("(cannot be played here)");
    }
#else
    ImGui::TextDisabled("(this build has no ffmpeg to play it with)");
#endif
}

void sound_view()
{
    Editor &ed = editor();
    bool mine = !g_s.sfile.empty() && !ed.theme.empty() && g_s.sfile.compare(0, ed.theme.size(), ed.theme) == 0;
    ImGui::TextColored(mine ? ImVec4(0.45f, 0.85f, 0.45f, 1) : ImVec4(0.7f, 0.7f, 0.7f, 1), "%s",
                       mine ? "the theme's sound" : "the game's sound");
    std::string rel = g_s.path;
    bool playing = g_s.sound && ezSoundPlaying(g_s.sound);
    if (btn(playing ? "Stop" : "Play", "asset-play", !g_s.sfile.empty(), "through the port's own mixer")) {
        if (playing) {
            ezSoundStop(g_s.sound);
        } else {
            if (!g_s.sound)
                g_s.sound = ezSoundLoad(rel.c_str());   /* resolved as the game does: the theme first */
            if (g_s.sound)
                ezSoundPlay(g_s.sound, 0);
            else
                say("the sound cannot be played: " + rel, true);
        }
    }
    ImGui::SameLine();
    if (btn("Export WAV...", "asset-export", !g_s.sfile.empty())) {
        std::string leaf = rel.substr(rel.find_last_of('/') + 1);
        leaf = leaf.substr(0, leaf.find_last_of('.')) + ".wav";
        ask(ASK_SAVE, "a WAV to write", F_WAV, 1, leaf.c_str(), [rel](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            bool ok = ez2_asset_export_wav(editor().root.c_str(), editor().theme.c_str(), rel.c_str(),
                                           f[0].c_str(), msg, sizeof msg);
            say(msg, !ok);
        });
    }
    if (btn("Import sound...", "asset-import", !ed.theme.empty(), "a WAV, or anything ffmpeg reads")) {
        ask(ASK_OPEN, "a sound", F_AUDIO, 2, nullptr, [rel](const std::vector<std::string> &f) {
            char msg[2600];
            if (f.empty()) return;
            close_media();
            bool ok = ez2_asset_import_sound(editor().root.c_str(), editor().theme.c_str(), rel.c_str(),
                                             f[0].c_str(), msg, sizeof msg);
            written(ok, msg);
        });
    }
    ImGui::SameLine();
    if (btn("Reset", "asset-reset", mine)) {
        char msg[600];
        close_media();
        written(ez2_asset_reset_sound(ed.theme.c_str(), rel.c_str(), msg, sizeof msg), msg);
    }
}

void clip_view()
{
    std::string rel = g_s.path;
    ImGui::TextDisabled("a clip: double-click its row to edit it");
    if (btn("Export its textures...", "asset-export", true, "every texture it draws, as <game path>.png in a zip")) {
        std::string leaf = rel.substr(rel.find_last_of('/') + 1);
        ask(ASK_SAVE, "a zip to write", F_ZIP, 1, (leaf.substr(0, leaf.find_last_of('.')) + ".zip").c_str(),
            [rel](const std::vector<std::string> &f) {
                char msg[2600];
                const char *clips[] = { rel.c_str() };
                if (f.empty()) return;
                int n = ez2_asset_export_set(editor().root.c_str(), editor().theme.c_str(), nullptr, 0, clips, 1,
                                             f[0].c_str(), 0, msg, sizeof msg);
                say(msg, n == 0);
            });
    }
}

} // namespace

/* =========================================================================
 * shared with the Tree and the script
 * ========================================================================= */

void assets_frame()
{
    std::vector<std::vector<std::string>> answers;
    {
        std::lock_guard<std::mutex> lock(g_dlg_mu);
        answers.swap(g_dlg_answers);
    }
    for (auto &a : answers)
        if (g_dlg_waiting) {
            g_dlg_waiting = false;
            Picked then = g_dlg_then;
            g_dlg_then = nullptr;
            if (then)
                then(a);
        }
}

bool assets_pick(const std::vector<std::string> &files)
{
    if (!g_dlg_waiting)
        return false;
    std::lock_guard<std::mutex> lock(g_dlg_mu);
    g_dlg_answers.push_back(files);
    return true;
}

void assets_written(const char *msg, bool ok) { written(ok, msg); }

void ask_path(int kind, const char *what, const char *filter_name, const char *pattern,
              const char *default_name, std::function<void(const std::string &)> then)
{
    static SDL_DialogFileFilter f[2];
    static std::string fname, fpat;
    fname = filter_name ? filter_name : "";
    fpat = pattern ? pattern : "";
    f[0] = { fname.c_str(), fpat.c_str() };
    f[1] = { "All files", "*" };
    ask(kind == 0 ? ASK_OPEN : kind == 1 ? ASK_SAVE : ASK_FOLDER, what, pattern ? f : nullptr, pattern ? 2 : 0,
        default_name, [then](const std::vector<std::string> &p) {
            if (!p.empty())
                then(p[0]);
        });
}

void assets_ask_zip_export(const std::vector<std::string> &paths, const std::vector<std::string> &clips)
{
    ask(ASK_SAVE, "a zip to write", F_ZIP, 1, "textures.zip", [paths, clips](const std::vector<std::string> &f) {
        char msg[2600];
        if (f.empty()) return;
        std::vector<const char *> ps, cs;
        for (auto &x : paths) ps.push_back(x.c_str());
        for (auto &x : clips) cs.push_back(x.c_str());
        int n = ez2_asset_export_set(editor().root.c_str(), editor().theme.c_str(), ps.data(), (int)ps.size(),
                                     cs.data(), (int)cs.size(), f[0].c_str(), 0, msg, sizeof msg);
        say(msg, n == 0);
    });
}

void assets_ask_import(bool folder)
{
    const SDL_DialogFileFilter *f = folder ? nullptr : F_ZIP;
    ask(folder ? ASK_FOLDER : ASK_OPEN, folder ? "a folder of textures" : "a zip of textures", f, folder ? 0 : 1,
        nullptr, [](const std::vector<std::string> &p) {
            char msg[2600];
            if (p.empty()) return;
            int n = ez2_asset_import_set(editor().root.c_str(), editor().theme.c_str(), p[0].c_str(), g_fit,
                                         msg, sizeof msg);
            written(n > 0, msg);
        });
}

bool assets_contains(ImVec2 window_at) { return g_panel.Contains(window_at); }

/* a drop on the panel: into the row shown */
void assets_drop(const std::vector<std::string> &files)
{
    Editor &ed = editor();
    char msg[2600];
    std::vector<const char *> fs;
    for (auto &x : files) fs.push_back(x.c_str());
    refresh();
    switch (g_s.kind) {
    case Shown::TEXTURE:
        written(ez2_asset_import_texture(ed.root.c_str(), ed.theme.c_str(), g_s.path.c_str(), fs[0], g_fit, msg,
                                         sizeof msg), msg);
        break;
    case Shown::RUN:
        written(ez2_asset_import_run(ed.root.c_str(), ed.theme.c_str(), g_s.path.c_str(), fs.data(), (int)fs.size(),
                                     g_fit, msg, sizeof msg), msg);
        break;
    case Shown::MOVIE:
        close_media();
        written(ez2_asset_import_movie(ed.root.c_str(), ed.theme.c_str(), g_s.path.c_str(), fs.data(),
                                       (int)fs.size(), g_fps, msg, sizeof msg), msg);
        break;
    case Shown::SOUND:
        close_media();
        written(ez2_asset_import_sound(ed.root.c_str(), ed.theme.c_str(), g_s.path.c_str(), fs[0], msg, sizeof msg),
                msg);
        break;
    default:
        say("drop on a texture, a flipbook, a movie or a sound (pick its row in the Tree first)", true);
    }
}

int assets_fit() { return g_fit; }
int assets_playing() { return g_s.sound && ezSoundPlaying(g_s.sound); }
int assets_run_frames() { return (int)g_s.run.size(); }

void panel_asset()
{
    if (!ImGui::Begin("Asset")) {
        g_panel = ImRect();
        ImGui::End();
        return;
    }
    g_panel = ImRect(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                                                   ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
    refresh();
    if (!g_s.node) {
        ImGui::TextDisabled("click a texture, a flipbook, a movie, a sound or a clip in the Tree");
    } else {
        ImGui::TextUnformatted(g_s.node->name);
        ImGui::TextDisabled("%s", g_s.path.c_str());
        ImGui::Separator();
        switch (g_s.kind) {
        case Shown::TEXTURE: texture_view(); break;
        case Shown::RUN:     run_view(); break;
        case Shown::MOVIE:   movie_view(); break;
        case Shown::SOUND:   sound_view(); break;
        case Shown::CLIP:    clip_view(); break;
        default: ImGui::TextDisabled("nothing a theme replaces here"); break;
        }
        if (g_s.kind != Shown::NONE && g_s.kind != Shown::CLIP)
            ImGui::TextDisabled("or drop files on this panel");
    }
    ImGui::End();
}

void assets_shutdown()
{
    free_textures();
    close_media();
}
