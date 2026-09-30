/* The open documents and the transport (EZ2EDIT-ROADMAP.md step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE. */
#include "editor.h"

#include "../core/io.h"
#include "../../../scene/bga.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <strings.h>

Editor &editor()
{
    static Editor e;
    return e;
}

ClipView::~ClipView()
{
    ezCanvasTargetFree(target);
    ezCanvasTargetFree(onion_t[0]);
    ezCanvasTargetFree(onion_t[1]);
    if (view_clip)
        ez2_bga_clip_free(view_clip);
    if (is_scene)
        ez2_doc_scene_close(&scn);
    else
        ez2_doc_clip_close(&doc);
}

static bool is_scene_path(const char *p)
{
    size_t n = strlen(p);
    auto ends = [&](const char *t) { size_t m = strlen(t); return n >= m && !strcasecmp(p + n - m, t); };
    return ends(".scr") || ends(".scr.json");
}

static bool open_scene(const char *path)
{
    Editor &ed = editor();
    char err[600];
    std::unique_ptr<ClipView> v(new ClipView());
    v->is_scene = true;
    if (!ez2_doc_scene_open(&v->scn, ed.root.c_str(), path, err, sizeof err)) {
        say(err, true);
        return false;
    }
    for (size_t i = 0; i < ed.docs.size(); i++)
        if (!strcmp(view_file(ed.docs[i].get()), v->scn.file)) {
            ed.select = (int)i;
            return true;
        }
    v->target = ezCanvasTargetNew();
    v->fit = true;
    v->tl_px = 0.25f;                    /* ticks: a scene runs for minutes */
    printf("ez2edit: opened %s - a scene, %d records, the last at tick %d%s\n", v->scn.file,
           v->scn.scr.count, v->scn.last_tick, v->scn.from_theme ? ", from the theme" : "");
    say(std::string("opened ") + (v->scn.game_path[0] ? v->scn.game_path : v->scn.file) + " - a scene");
    ed.docs.push_back(std::move(v));
    ed.select = (int)ed.docs.size() - 1;
    return true;
}

bool open_clip(const char *path)
{
    Editor &ed = editor();
    char err[512];
    if (is_scene_path(path))
        return open_scene(path);
    std::unique_ptr<ClipView> v(new ClipView());

    if (!ez2_doc_clip_open(&v->doc, ed.root.c_str(), path, err, sizeof err)) {
        ed.status = err;
        ed.status_err = true;
        return false;
    }
    for (size_t i = 0; i < ed.docs.size(); i++)
        if (!strcmp(view_file(ed.docs[i].get()), v->doc.file)) {
            ed.select = (int)i;
            ed.status = std::string("already open: ") + v->doc.file;
            ed.status_err = false;
            return true;
        }
    v->target = ezCanvasTargetNew();
    v->hidden.assign(v->doc.str.layer_count, 0);
    {
        /* unsaved edits from last time, newer than the file: offered back */
        ez2_str draft;
        if (ez2_io_draft_read(&v->doc, &draft)) {
            v->draft_offer = true;
            ez2_str_free(&draft);
        }
    }
    ed.status = std::string("opened ") + (v->doc.game_path[0] ? v->doc.game_path : v->doc.file) +
                (v->doc.from_theme ? " (the theme's copy)" : "");
    ed.status_err = false;
    printf("ez2edit: opened %s - %d layers, %d frames, loop %d, %d fps%s\n", v->doc.file,
           v->doc.str.layer_count, v->doc.frames, v->doc.period, v->doc.fps,
           v->doc.from_theme ? ", from the theme" : "");
    ed.docs.push_back(std::move(v));
    ed.select = (int)ed.docs.size() - 1;
    return true;
}

void close_doc(int i)
{
    Editor &ed = editor();
    if (i < 0 || i >= (int)ed.docs.size())
        return;
    ed.docs.erase(ed.docs.begin() + i);
    if (ed.cur >= (int)ed.docs.size())
        ed.cur = (int)ed.docs.size() - 1;
}

/* ---- the transport --------------------------------------------------------- */

static int last_frame(const ClipView *v)
{
    int m = v->is_scene ? v->scn.last_tick
          : (v->doc.frames > v->doc.str.frame_count ? v->doc.frames : v->doc.str.frame_count);
    return m > 0 ? m : 0;
}

void set_frame(ClipView *v, int f)
{
    int last = last_frame(v);
    if (f < 0) f = 0;
    if (f > last) f = last;
    v->frame = f;
    if (v->playing) {                       /* a seek while playing plays on from there */
        v->play_t0 = SDL_GetTicksNS();
        v->play_f0 = f;
    }
}

void play(ClipView *v, bool on)
{
    if (!v)
        return;
    if (on && !v->loop && v->frame >= view_frames(v))
        v->frame = 0;                       /* a one-shot at its end starts over */
    v->playing = on;
    v->play_t0 = SDL_GetTicksNS();
    v->play_f0 = v->frame;
}

bool transport_tick()
{
    ClipView *v = editor().current();
    if (!v || !v->playing)
        return false;
    /* THE DISPLAY CLOCK paces it: the frame is where the clock says, so a
     * slow frame is skipped rather than queued behind */
    uint64_t now = SDL_GetTicksNS();
    long long f = v->play_f0 + (long long)((now - v->play_t0) * (double)view_fps(v) / 1e9);
    if (v->loop) {
        /* THE LOOP IS ONE FRAME LONGER THAN THE CLIP (scene/bga.h
         * ez2_bga_clip_period): a looping caller draws frame % period */
        int p = view_period(v) > 0 ? view_period(v) : 1;
        v->frame = (int)(f % p);
    } else if (f >= view_frames(v)) {
        v->frame = view_frames(v);
        v->playing = false;
    } else {
        v->frame = (int)f;
    }
    return true;
}

void transport_keys()
{
    ClipView *v = editor().current();
    if (!v)
        return;
    const ImGuiInputFlags g = ImGuiInputFlags_RouteGlobal;
    if (ImGui::Shortcut(ImGuiKey_Space, g))
        play(v, !v->playing);
    if (ImGui::Shortcut(ImGuiKey_LeftArrow, g | ImGuiInputFlags_Repeat)) {
        v->playing = false;
        set_frame(v, v->frame - 1);
    }
    if (ImGui::Shortcut(ImGuiKey_RightArrow, g | ImGuiInputFlags_Repeat)) {
        v->playing = false;
        set_frame(v, v->frame + 1);
    }
    if (ImGui::Shortcut(ImGuiKey_Home, g)) set_frame(v, 0);
    if (ImGui::Shortcut(ImGuiKey_End, g))  set_frame(v, view_frames(v));
}

/* ---- the list, in the Tree panel -------------------------------------------- */

void panel_documents()
{
    Editor &ed = editor();
    if (ed.docs.empty())
        return;
    ImGui::SeparatorText("Open");
    for (size_t i = 0; i < ed.docs.size(); i++) {
        const ClipView *d = ed.docs[i].get();
        char label[600];
        snprintf(label, sizeof label, "%s%s%s##doc%zu", view_name(d), d->is_scene ? "  (scene)" : "",
                 (d->is_scene ? d->scn.from_theme : d->doc.from_theme) ? "  (theme)" : "", i);
        if (ImGui::Selectable(label, (int)i == ed.cur))
            ed.select = (int)i;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", view_file(d));
    }
}

/* ---- names ------------------------------------------------------------------ */

const char *blend_name(int b)
{
    static const char *const names[] = {
        "(default)", "Zero", "One", "SrcColor", "InvSrcColor", "SrcAlpha", "InvSrcAlpha",
        "DestAlpha", "InvDestAlpha", "DestColor", "InvDestColor", "SrcAlphaSat"
    };
    return b >= 0 && b < 12 ? names[b] : "?";
}

const char *anim_name(int a)
{
    static const char *const names[] = {
        "still", "step by texture_id", "forward, stop at last", "forward, loop",
        "backward, loop", "ping-pong"
    };
    return a >= 0 && a < 6 ? names[a] : "?";
}
