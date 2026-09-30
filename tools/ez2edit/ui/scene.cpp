/* Scene mode: a `.scr` in the Preview, the Timeline and Properties
 * (EZ2EDIT-ROADMAP.md step 4).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A scene is ten sections played at once (ez2/scr.h), each a list of
 * records on a 60 Hz tick axis: a clip, one-shot or looping; a stop; the
 * waving flag; the cloth mesh. The Preview is the port's scene
 * (ez2_bga_draw) at the tick, and its quads come from the draw list (P6),
 * tagged by the scene with the record that drew them - so a click selects
 * that record and a double-click opens its clip in a tab of its own. The
 * Timeline is a row per section: drag a record in time or onto another
 * section, double-click a row for a new record, drop a clip from the
 * picker onto a row. Properties edits the record: its tick, section, type
 * and name, and a flag's or cloth's decoration words by what they mean.
 * Every edit is one undo step (core/doc_scene.h).
 */
#include "editor.h"

#include "../../../scene/bga.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <strings.h>

namespace {

const char *type_name(unsigned t)
{
    switch (t) {
    case EZ2_SCR_CONTROL: return "stop";
    case EZ2_SCR_CLIP:    return "clip (once)";
    case EZ2_SCR_LOOP:    return "clip (looping)";
    case EZ2_SCR_FLAG:    return "flag";
    case EZ2_SCR_CLOTH:   return "cloth";
    default:              return "?";
    }
}

ImU32 type_colour(unsigned t, int alpha = 255)
{
    switch (t) {
    case EZ2_SCR_CONTROL: return IM_COL32(200, 90, 90, alpha);
    case EZ2_SCR_CLIP:    return IM_COL32(100, 190, 140, alpha);
    case EZ2_SCR_LOOP:    return IM_COL32(100, 170, 230, alpha);
    case EZ2_SCR_FLAG:    return IM_COL32(230, 190, 90, alpha);
    case EZ2_SCR_CLOTH:   return IM_COL32(190, 140, 230, alpha);
    default:              return IM_COL32(150, 150, 150, alpha);
    }
}

void begin(ClipView *v, const char *label) { ez2_doc_scene_begin(&v->scn, label); }
void end(ClipView *v)
{
    ez2_doc_scene_end(&v->scn);
    v->changes++;
    if (v->event >= v->scn.scr.count)
        v->event = v->scn.scr.count - 1;
}

/* ---- the clip picker's thumbnails: a frame a third of the way in ---- */
std::map<std::string, EzCanvasTarget *> g_thumbs;
int g_thumb_budget = 0;

EzCanvasTarget *clip_thumb(const std::string &file)
{
    auto it = g_thumbs.find(file);
    if (it != g_thumbs.end())
        return it->second;
    if (g_thumb_budget <= 0)
        return nullptr;                  /* a few a frame, so the editor never stalls */
    g_thumb_budget--;
    EzCanvasTarget *t = ezCanvasTargetNew();
    ez2_bga_clip *c = ez2_bga_clip_open(file.c_str());
    if (c && ezCanvasTargetBegin(t, 96, 72)) {
        ez2_bga_clip_draw(c, ez2_bga_clip_frames(c) / 3);
        ezCanvasTargetEnd();
    }
    if (c)
        ez2_bga_clip_free(c);
    g_thumbs[file] = t;
    return t;
}

void show_target(EzCanvasTarget *t, ImVec2 size)
{
    bool down = ezCanvasTargetTopDown() != 0;
    if (!t || !ezCanvasTargetGL(t)) {
        ImGui::Dummy(size);
        return;
    }
    ImGui::Image(ImTextureRef((ImTextureID)(intptr_t)ezCanvasTargetGL(t)), size,
                 down ? ImVec2(0, 0) : ImVec2(0, 1), down ? ImVec2(1, 1) : ImVec2(1, 0));
}

/* the record a draw-list tag names: "scr:SECTION:RECORD:NAME" */
int tag_record(const char *tag, int *section)
{
    int s = -1, r = -1;
    if (sscanf(tag, "scr:%d:%d:", &s, &r) != 2)
        return -1;
    if (section) *section = s;
    return r;
}

bool in_poly(const float *xy, ImVec2 p)
{
    /* the corners may come as a strip or in outline order: try both
     * triangulations of the four */
    auto tri = [](ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 q) {
        float d1 = (q.x - b.x) * (a.y - b.y) - (a.x - b.x) * (q.y - b.y);
        float d2 = (q.x - c.x) * (b.y - c.y) - (b.x - c.x) * (q.y - c.y);
        float d3 = (q.x - a.x) * (c.y - a.y) - (c.x - a.x) * (q.y - a.y);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
        return !(neg && pos);
    };
    ImVec2 c[4] = { { xy[0], xy[1] }, { xy[2], xy[3] }, { xy[4], xy[5] }, { xy[6], xy[7] } };
    return tri(c[0], c[1], c[2], p) || tri(c[0], c[2], c[3], p) || tri(c[0], c[1], c[3], p) ||
           tri(c[1], c[2], c[3], p);
}

void open_record_clip(ClipView *v, int i)
{
    if (i < 0 || i >= v->scn.scr.count)
        return;
    const ez2_scr_event &e = v->scn.scr.events[i];
    if (e.type != EZ2_SCR_CLIP && e.type != EZ2_SCR_LOOP) {
        say(std::string("record ") + std::to_string(i) + " is a " + type_name(e.type) + ", not a clip", true);
        return;
    }
    char file[2200];
    if (ez2_doc_scene_clip_file(&v->scn, e.name, file, sizeof file))
        open_clip(file);
    else
        say(std::string(e.name) + " is not beside the scene, nor in the game at the same place", true);
}

/* the timeline's drag of a record */
struct SceneDrag {
    bool active = false, moved = false;
    int  index = -1;              /* at the press */
    int  section0 = 0;
    unsigned tick0 = 0;
    ImVec2 start;
};
SceneDrag g_sd;

std::string g_pick;               /* the picker's selected clip name */

} // namespace

static void scene_delete_record(ClipView *v)
{
    if (v->event < 0 || v->event >= v->scn.scr.count)
        return;
    begin(v, "delete record");
    ez2_scene_remove(&v->scn.scr, v->event);
    end(v);
    say("deleted record " + std::to_string(v->event));
    v->event = -1;
}

void scene_keys(ClipView *v)
{
    const ImGuiInputFlags g = ImGuiInputFlags_RouteGlobal;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, g))
        save_doc(v);
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_E, g))
        export_doc(v);
    if (ImGui::GetIO().WantTextInput)
        return;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, g | ImGuiInputFlags_Repeat) && ez2_doc_scene_undo(&v->scn)) {
        v->changes++;
        say("undone");
    }
    if ((ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, g | ImGuiInputFlags_Repeat) ||
         ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, g | ImGuiInputFlags_Repeat)) &&
        ez2_doc_scene_redo(&v->scn)) {
        v->changes++;
        say("redone");
    }
    if (ImGui::Shortcut(ImGuiKey_Delete, g))
        scene_delete_record(v);
    if (v->event >= v->scn.scr.count)
        v->event = -1;
}

/* ---- the Preview ------------------------------------------------------------ */

void scene_preview(ClipView *v)
{
    int cw = 640, ch = 480;
    ezGetCanvas(&cw, &ch);
    if (ImGui::Button("Fit"))
        v->fit = true;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    float pct = v->zoom * 100.0f;
    if (ImGui::SliderFloat("##zoom", &pct, 25.0f, 800.0f, "%.0f%%", ImGuiSliderFlags_Logarithmic)) {
        v->zoom = pct / 100.0f;
        v->fit = false;
    }
    ImGui::SameLine();
    ImGui::Checkbox("boxes", &v->boxes);
    ImGui::SameLine();
    ImGui::TextDisabled("tick %d, %.2f s", v->frame, v->frame / 60.0);

    ImGui::BeginChild("##scanvas", ImVec2(0, 0), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 region = ImGui::GetContentRegionAvail(), origin = ImGui::GetCursorScreenPos();
    if (region.x < 8 || region.y < 8) {
        ImGui::EndChild();
        return;
    }
    if (v->fit)
        v->zoom = std::fmin(region.x / cw, region.y / ch);
    ImVec2 size(cw * v->zoom, ch * v->zoom);
    ImVec2 p0(std::floor(origin.x + (region.x - size.x) * 0.5f), std::floor(origin.y + (region.y - size.y) * 0.5f));
    ImVec2 p1(p0.x + size.x, p0.y + size.y);
    v->canvas_p0 = p0;
    v->canvas_zoom = v->zoom;
    ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    int tw = std::max(16, std::min(4096, (int)std::lround(size.x * fb.x)));
    int th = std::max(12, std::min(4096, (int)std::lround(size.y * fb.y)));

    /* the scene at the tick, and what it drew - the draw list is this pass's */
    std::vector<EzDrawNote> notes;
    ezDrawListEnable(1);
    if (ezCanvasTargetBegin(v->target, tw, th)) {
        ezDrawListClear();
        ez2_bga_draw(v->scn.bga, v->frame / 60.0);
        const EzDrawNote *d = nullptr;
        int n = ezDrawListGet(&d);
        notes.assign(d, d + n);
        ezCanvasTargetEnd();
    }
    ezDrawListEnable(0);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool down = ezCanvasTargetTopDown() != 0;
    dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)ezCanvasTargetGL(v->target)), p0, p1,
                 down ? ImVec2(0, 0) : ImVec2(0, 1), down ? ImVec2(1, 1) : ImVec2(1, 0));
    dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(90, 90, 90, 255));

    ImVec2 m = ImGui::GetIO().MousePos;
    ImVec2 mc((m.x - p0.x) / v->zoom, (m.y - p0.y) / v->zoom);
    int hovered = -1;
    for (int i = (int)notes.size() - 1; i >= 0 && hovered < 0; i--)
        if (ImGui::IsWindowHovered() && in_poly(notes[i].xy, mc))
            hovered = tag_record(notes[i].clip, nullptr);
    if (v->boxes) {
        for (const EzDrawNote &n : notes) {
            int r = tag_record(n.clip, nullptr);
            if (r < 0)
                continue;
            ImVec2 c[4];
            for (int k = 0; k < 4; k++)
                c[k] = ImVec2(p0.x + n.xy[k * 2] * v->zoom, p0.y + n.xy[k * 2 + 1] * v->zoom);
            /* the corners' outline, whichever order they came in */
            ImVec2 mid((c[0].x + c[1].x + c[2].x + c[3].x) / 4, (c[0].y + c[1].y + c[2].y + c[3].y) / 4);
            std::sort(c, c + 4, [&](ImVec2 a, ImVec2 b) {
                return std::atan2(a.y - mid.y, a.x - mid.x) < std::atan2(b.y - mid.y, b.x - mid.x);
            });
            ImU32 col = r == v->event ? IM_COL32(255, 220, 60, 255)
                      : r == hovered ? IM_COL32(120, 200, 255, 220) : IM_COL32(255, 255, 255, 40);
            dl->AddQuad(c[0], c[1], c[2], c[3], col, r == v->event ? 2.0f : 1.0f);
        }
    }

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##sbtn", region);
    if (ImGui::IsItemHovered() && hovered >= 0 && hovered < v->scn.scr.count) {
        const ez2_scr_event &e = v->scn.scr.events[hovered];
        ImGui::SetTooltip("record %d - section %d, tick %u, %s %s\ndouble-click: open the clip",
                          hovered, e.section, e.tick, type_name(e.type), e.name);
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        v->event = hovered;
        if (hovered >= 0 && hovered < v->scn.scr.count)
            v->layer = v->scn.scr.events[hovered].section;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hovered >= 0)
        open_record_clip(v, hovered);
    ImGui::EndChild();
}

/* ---- the Timeline ----------------------------------------------------------- */

void scene_timeline(ClipView *v)
{
    ez2_scr &s = v->scn.scr;
    /* 16 px rows: all ten sections fit the default Timeline, above its scrollbar */
    const float label_w = 110.0f, ruler_h = 20.0f, row_h = 16.0f;
    const int rows = EZ2_SCR_SECTIONS;
    int total = v->scn.last_tick + 600;
    float content_w = label_w + total * v->tl_px + 24.0f;
    float content_h = ruler_h + rows * row_h + 4.0f;

    ImGui::BeginChild("##stl", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImVec2 o = ImGui::GetCursorScreenPos();
    float sx = ImGui::GetScrollX();
    ImVec2 view = ImGui::GetWindowSize();
    v->tl_origin = o;
    v->tl_label_w = label_w;
    v->tl_ruler_h = ruler_h;
    v->tl_row_h = row_h;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    auto x_of = [&](float t) { return o.x + label_w + t * v->tl_px; };
    auto t_of = [&](float x) { return std::max(0, (int)std::lround((x - o.x - label_w) / v->tl_px)); };

    ImGui::InvisibleButton("##stlbtn", ImVec2(content_w, content_h));
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 m = io.MousePos;
    int row = (int)std::floor((m.y - o.y - ruler_h) / row_h);
    bool in_ruler = m.y < o.y + ruler_h, in_labels = m.x < o.x + sx + label_w;
    bool hovered = ImGui::IsItemHovered();

    /* a clip dropped from the picker: a record at that section and tick */
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *pl = ImGui::AcceptDragDropPayload("EZ2_SCENE_CLIP")) {
            std::string name((const char *)pl->Data, pl->DataSize);
            if (row >= 0 && row < rows) {
                begin(v, "add record");
                v->event = ez2_scene_add(&s, row, (unsigned)t_of(m.x), EZ2_SCR_CLIP, name.c_str());
                end(v);
                v->layer = row;
            }
        }
        ImGui::EndDragDropTarget();
    }

    /* the record under the pointer */
    int hit = -1;
    if (!in_ruler && !in_labels && row >= 0 && row < rows) {
        float best = 6.0f;
        for (int i = 0; i < s.count; i++)
            if (s.events[i].section == row && std::fabs(x_of((float)s.events[i].tick) - m.x) < best) {
                best = std::fabs(x_of((float)s.events[i].tick) - m.x);
                hit = i;
            }
    }

    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        v->playing = false;
        if (in_ruler) {
            set_frame(v, t_of(m.x));
        } else if (hit >= 0) {
            v->event = hit;
            v->layer = s.events[hit].section;
            set_frame(v, (int)s.events[hit].tick);
            g_sd = SceneDrag();
            g_sd.active = true;
            g_sd.index = hit;
            g_sd.section0 = s.events[hit].section;
            g_sd.tick0 = s.events[hit].tick;
            g_sd.start = m;
        } else if (row >= 0 && row < rows) {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || io.KeyShift) {
                /* a new record: the picker's clip, or a stop when none is picked */
                begin(v, "add record");
                v->event = ez2_scene_add(&s, row, (unsigned)t_of(m.x),
                                         g_pick.empty() ? EZ2_SCR_CONTROL : EZ2_SCR_CLIP, g_pick.c_str());
                end(v);
            } else {
                v->event = -1;
            }
            v->layer = row;
            set_frame(v, t_of(m.x));
        }
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && in_ruler && !g_sd.active)
        set_frame(v, t_of(m.x));
    /* the drag: from the scene as it was at the press, moved again each frame */
    if (g_sd.active) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
                if (!v->scn.open)
                    begin(v, "move record");
                int dt = (int)std::lround((m.x - g_sd.start.x) / v->tl_px);
                int sec = std::max(0, std::min(rows - 1, row));
                ez2_scr_free(&s);
                ez2_scr_copy(&v->scn.before, &s);
                int tick = std::max(0, (int)g_sd.tick0 + dt);
                v->event = ez2_scene_move(&s, g_sd.index, sec, (unsigned)tick);
                v->layer = sec;
                g_sd.moved = true;
            }
        } else {
            if (g_sd.moved && v->scn.open) {
                end(v);
                if (v->event >= 0)
                    set_frame(v, (int)s.events[v->event].tick);
            }
            g_sd = SceneDrag();
        }
    }
    if (hovered && io.KeyCtrl && io.MouseWheel != 0.0f) {
        float t_at = (m.x - o.x - label_w) / v->tl_px;
        v->tl_px = std::fmax(0.02f, std::fmin(20.0f, v->tl_px * std::pow(1.2f, io.MouseWheel)));
        ImGui::SetScrollX(std::fmax(0.0f, label_w + t_at * v->tl_px - (m.x - o.x - sx)));
    }
    if (hovered && hit >= 0 && !g_sd.moved)
        ImGui::SetTooltip("record %d: tick %u, %s %s", hit, s.events[hit].tick, type_name(s.events[hit].type),
                          s.events[hit].name);

    /* ---- the ruler, in seconds as well as ticks ---- */
    static const int steps[] = { 1, 5, 10, 30, 60, 120, 300, 600, 1200, 3000, 6000 };
    int step = 6000;
    for (int st : steps)
        if (st * v->tl_px >= 60.0f) { step = st; break; }
    float vis1 = sx + view.x;
    for (int t = std::max(0, (int)((sx - label_w) / v->tl_px) / step * step); t <= total && label_w + t * v->tl_px <= vis1 + step * v->tl_px; t += step) {
        float x = x_of((float)t);
        dl->AddLine(ImVec2(x, o.y + ruler_h - 6), ImVec2(x, o.y + content_h), IM_COL32(45, 45, 45, 255));
        char txt[32];
        snprintf(txt, sizeof txt, t % 60 == 0 ? "%d  %ds" : "%d", t, t / 60);
        dl->AddText(ImVec2(x + 2, o.y + 3), IM_COL32(140, 140, 140, 255), txt);
    }

    /* ---- the sections ---- */
    for (int r = 0; r < rows; r++) {
        float y = o.y + ruler_h + r * row_h, yc = y + row_h * 0.5f;
        dl->AddRectFilled(ImVec2(o.x + label_w, y + 1), ImVec2(o.x + content_w, y + row_h - 1),
                          r == v->layer ? IM_COL32(34, 42, 56, 255) : IM_COL32(24, 24, 24, 255));
        /* each record plays until the section's next one */
        for (int i = 0; i < s.count; i++) {
            if (s.events[i].section != r)
                continue;
            int next = -1;
            for (int j = i + 1; j < s.count && next < 0; j++)
                if (s.events[j].section == r)
                    next = j;
            float xa = x_of((float)s.events[i].tick);
            float xb = next >= 0 ? x_of((float)s.events[next].tick) : x_of((float)total);
            if (s.events[i].type != EZ2_SCR_CONTROL)
                dl->AddRectFilled(ImVec2(xa, yc - 3), ImVec2(std::fmax(xb, xa + 2), yc + 3),
                                  type_colour(s.events[i].type, 90));
            bool sel = i == v->event;
            dl->AddCircleFilled(ImVec2(xa, yc), sel ? 6.0f : 4.5f,
                                sel ? IM_COL32(255, 230, 120, 255) : type_colour(s.events[i].type));
            if (v->tl_px * 60.0f > 40.0f && s.events[i].name[0])
                dl->AddText(ImVec2(xa + 6, y), IM_COL32(170, 170, 170, 200), s.events[i].name);
        }
    }
    float xp = x_of((float)v->frame);
    dl->AddLine(ImVec2(xp, o.y), ImVec2(xp, o.y + content_h), IM_COL32(255, 80, 80, 255), 1.5f);
    float lx = o.x + sx;
    dl->AddRectFilled(ImVec2(lx, o.y), ImVec2(lx + label_w, o.y + content_h), IM_COL32(18, 18, 18, 255));
    for (int r = 0; r < rows; r++) {
        char t[48];
        snprintf(t, sizeof t, "section %d  (%d)", r, s.section_count[r]);
        dl->AddText(ImVec2(lx + 6, o.y + ruler_h + r * row_h + 1),
                    r == v->layer ? IM_COL32(255, 230, 120, 255) : IM_COL32(170, 170, 170, 255), t);
    }
    if (v->playing && v->follow) {
        float rel = xp - o.x;
        if (rel < sx + label_w || rel > sx + view.x - 40.0f)
            ImGui::SetScrollX(std::fmax(0.0f, rel - label_w - 20.0f));
    }
    ImGui::EndChild();
}

/* ---- Properties ------------------------------------------------------------- */

namespace {

/* a decoration word, read and written as the type means it */
bool deco_float(ez2_scr_event &e, int word, const char *name)
{
    float f;
    memcpy(&f, e.deco + word * 4, 4);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-1);
    char id[16];
    snprintf(id, sizeof id, "##w%d", word);
    if (ImGui::InputFloat(id, &f, 0, 0, "%g", ImGuiInputTextFlags_EnterReturnsTrue)) {
        memcpy(e.deco + word * 4, &f, 4);
        return true;
    }
    return false;
}

bool deco_int(ez2_scr_event &e, int word, const char *name)
{
    int i;
    memcpy(&i, e.deco + word * 4, 4);
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-1);
    char id[16];
    snprintf(id, sizeof id, "##w%d", word);
    if (word == 4 || word == 5) {
        bool changed = false;
        if (ImGui::BeginCombo(id, blend_name(i))) {
            for (int b = 0; b < 12; b++)
                if (ImGui::Selectable(blend_name(b), b == i)) {
                    i = b;
                    changed = true;
                }
            ImGui::EndCombo();
        }
        if (changed)
            memcpy(e.deco + word * 4, &i, 4);
        return changed;
    }
    if (ImGui::InputInt(id, &i, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue)) {
        memcpy(e.deco + word * 4, &i, 4);
        return true;
    }
    return false;
}

} // namespace

void scene_properties(ClipView *v)
{
    ez2_doc_scene &d = v->scn;
    ez2_scr &s = d.scr;

    ImGui::SeparatorText("Scene");
    if (ImGui::Button("Save"))
        save_doc(v);
    ImGui::SameLine();
    if (ImGui::Button("Export .scr"))
        export_doc(v);
    ImGui::SameLine();
    const char *u = ez2_doc_scene_undo_label(&d), *r = ez2_doc_scene_redo_label(&d);
    ImGui::BeginDisabled(!u);
    if (ImGui::Button("Undo") && ez2_doc_scene_undo(&d))
        v->changes++;
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!r);
    if (ImGui::Button("Redo") && ez2_doc_scene_redo(&d))
        v->changes++;
    ImGui::EndDisabled();
    ImGui::TextWrapped("%s", d.game_path[0] ? d.game_path : d.file);
    ImGui::TextDisabled("%s%d records, the last at tick %d (%.1f s)%s", d.from_theme ? "the theme's; " : "",
                        s.count, d.last_tick, d.last_tick / 60.0, s.is_vcqf ? "; a DJMAX VCQF scene" : "");

    if (v->event >= 0 && v->event < s.count) {
        ez2_scr_event &e = s.events[v->event];
        char head[64];
        snprintf(head, sizeof head, "Record %d", v->event);
        ImGui::SeparatorText(head);
        if (ImGui::BeginTable("##rec", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
            auto label = [](const char *n) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", n);
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-1);
            };
            label("tick");
            int tick = (int)e.tick;
            if (ImGui::InputInt("##tick", &tick, 1, 60, ImGuiInputTextFlags_EnterReturnsTrue) && tick >= 0) {
                begin(v, "tick");
                v->event = ez2_scene_move(&s, v->event, e.section, (unsigned)tick);
                end(v);
            }
            if (v->event < 0 || v->event >= s.count) { ImGui::EndTable(); return; }
            ez2_scr_event &e2 = s.events[v->event];
            label("section");
            int sec = e2.section;
            if (ImGui::SliderInt("##sec", &sec, 0, EZ2_SCR_SECTIONS - 1) && sec != e2.section) {
                begin(v, "section");
                v->event = ez2_scene_move(&s, v->event, sec, e2.tick);
                end(v);
                v->layer = sec;
            }
            if (v->event < 0 || v->event >= s.count) { ImGui::EndTable(); return; }
            ez2_scr_event &e3 = s.events[v->event];
            label("type");
            if (ImGui::BeginCombo("##type", type_name(e3.type))) {
                for (unsigned t = 1; t <= 5; t++)
                    if (ImGui::Selectable(type_name(t), t == e3.type) && t != e3.type) {
                        begin(v, "type");
                        e3.type = t;
                        if (t == EZ2_SCR_CONTROL)
                            memset(e3.name, 0, sizeof e3.name);
                        if (t != EZ2_SCR_FLAG && t != EZ2_SCR_CLOTH)
                            memset(e3.deco, 0, sizeof e3.deco);
                        end(v);
                    }
                ImGui::EndCombo();
            }
            if (e3.type != EZ2_SCR_CONTROL) {
                label(e3.type == EZ2_SCR_FLAG || e3.type == EZ2_SCR_CLOTH ? "texture" : "clip");
                char name[EZ2_SCR_NAME];
                memcpy(name, e3.name, sizeof name);
                if (ImGui::InputText("##name", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue) &&
                    strcmp(name, e3.name) != 0) {
                    begin(v, "name");
                    memset(e3.name, 0, sizeof e3.name);
                    snprintf(e3.name, sizeof e3.name, "%s", name);
                    end(v);
                }
            }
            ez2_scr_event &e4 = s.events[v->event];
            bool changed = false;
            ez2_scr_event edit = e4;
            if (e4.type == EZ2_SCR_FLAG) {
                changed |= deco_float(edit, 0, "turn a frame");
                changed |= deco_float(edit, 1, "swing step");
                changed |= deco_float(edit, 2, "cloth constant");
                changed |= deco_float(edit, 3, "cloth constant 2");
                changed |= deco_int(edit, 4, "blend source");
                changed |= deco_int(edit, 5, "blend dest");
            } else if (e4.type == EZ2_SCR_CLOTH) {
                changed |= deco_int(edit, 0, "segments");
                changed |= deco_float(edit, 1, "shape");
                changed |= deco_float(edit, 2, "shape 2");
                changed |= deco_int(edit, 3, "path (1 circle)");
                changed |= deco_int(edit, 4, "blend source");
                changed |= deco_int(edit, 5, "blend dest");
            }
            if (changed) {
                begin(v, "decoration");
                s.events[v->event] = edit;
                end(v);
            }
            ImGui::EndTable();
        }
        ez2_scr_event &ef = s.events[v->event];
        if (ef.type == EZ2_SCR_CLIP || ef.type == EZ2_SCR_LOOP) {
            char file[2200];
            bool found = ez2_doc_scene_clip_file(&d, ef.name, file, sizeof file);
            if (ImGui::Button("Open this clip"))
                open_record_clip(v, v->event);
            ImGui::SameLine();
            ImGui::TextDisabled("%s", found ? "double-click it on the picture too" : "not found");
            if (!g_pick.empty() && strcasecmp(g_pick.c_str(), ef.name) != 0 &&
                ImGui::Button(("Use " + g_pick).c_str())) {
                begin(v, "clip");
                memset(ef.name, 0, sizeof ef.name);
                snprintf(ef.name, sizeof ef.name, "%s", g_pick.c_str());
                end(v);
            }
        }
        if (ImGui::Button("Delete record"))
            scene_delete_record(v);
    } else {
        ImGui::TextDisabled("click a record on the timeline or on the picture");
    }

    /* ---- the picker: the scene folder's clips ---- */
    ImGui::SeparatorText("Clips in the scene's folder");
    ImGui::TextDisabled("drag one onto a section; double-click a section row adds the picked one");
    static char names[512][128];
    int n = ez2_doc_scene_folder(&d, editor().root.c_str(), editor().theme.c_str(), names, 512);
    g_thumb_budget = 3;
    char dir[2200];
    snprintf(dir, sizeof dir, "%s", d.file);
    if (char *cut = strrchr(dir, '/'))
        *cut = 0;
    ImGui::BeginChild("##picker", ImVec2(0, 0), ImGuiChildFlags_None);
    for (int i = 0; i < n; i++) {
        ImGui::PushID(i);
        char file[2200];
        bool found = ez2_doc_scene_clip_file(&d, names[i], file, sizeof file);
        show_target(found ? clip_thumb(file) : nullptr, ImVec2(64, 48));
        ImGui::SameLine();
        bool picked = g_pick == names[i];
        if (ImGui::Selectable(names[i], picked, 0, ImVec2(0, 48)))
            g_pick = names[i];
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("EZ2_SCENE_CLIP", names[i], strlen(names[i]));
            ImGui::Text("%s", names[i]);
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}
