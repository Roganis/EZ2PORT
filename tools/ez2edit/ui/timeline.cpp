/* The Timeline panel: the transport, and a row per layer (steps 1-2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A row is a layer's POSES (core/tween.h): a dot at each, a bar to the next
 * pose coloured by how the pose moves - grey, it holds (NONE or HOLD);
 * blue, LINEAR to the next; orange, CUSTOM, a delta of the file's own - and
 * a tick at the row's last key, where the player retires it.
 *
 * EDITING: the ruler scrubs. A dot: click selects it and seeks there (Ctrl
 * toggles, Shift adds - a selection may span layers), drag moves every
 * selected key in time (one command; a key that would land on another stays
 * put). An empty row: click seeks and selects the layer, drag draws a box
 * that selects the keys in it, double-click (or Shift+click) adds a key
 * there carrying exactly what the layer shows (ez2_tween_add_pose). The
 * labels: drag one onto another row to reorder (the draw order), the eye
 * hides a layer and S solos it (the preview only), right-click for add /
 * duplicate / delete / move. Delete removes the selected keys, Ctrl+C / V
 * copy and paste one (ui/edits.cpp). Ctrl+wheel zooms the frame axis.
 */
#include "editor.h"

#include "../core/edit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

enum class TlDrag { None, Scrub, Keys, Box, Layer };

struct TimelineDrag {
    TlDrag mode = TlDrag::None;
    ImVec2 start;
    int    start_frame = 0;
    int    moved = 0;                        /* frames the keys have moved so far */
    std::vector<std::pair<int, int>> keys;   /* (layer, frame) at the press */
    int    layer_from = -1;
};
TimelineDrag g_tl;

void transport(ClipView *v)
{
    if (ImGui::Button("|<"))
        set_frame(v, 0);
    ImGui::SameLine();
    if (ImGui::Button("<")) {
        v->playing = false;
        set_frame(v, v->frame - 1);
    }
    ImGui::SameLine();
    if (ImGui::Button(v->playing ? "Pause" : "Play", ImVec2(56, 0)))
        play(v, !v->playing);
    ImGui::SameLine();
    if (ImGui::Button(">")) {
        v->playing = false;
        set_frame(v, v->frame + 1);
    }
    ImGui::SameLine();
    if (ImGui::Button(">|"))
        set_frame(v, view_frames(v));
    ImGui::SameLine();
    ImGui::Checkbox("loop", &v->loop);
    ImGui::SameLine();
    if (v->is_scene)
        ImGui::Text("tick %d / %d   (%.2f s; a tick is a frame at 60 Hz)", v->frame, view_frames(v),
                    v->frame / 60.0);
    else
        ImGui::Text("frame %d / %d   %d fps   loop every %d", v->frame, view_frames(v),
                    view_fps(v), view_period(v));
    ImGui::SameLine();
    ImGui::Checkbox("follow", &v->follow);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("keep the playhead in view while playing");
}

int tick_step(float px)
{
    static const int steps[] = { 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
    for (int s : steps)
        if (s * px >= 48.0f)
            return s;
    return 10000;
}

ImU32 kind_colour(ez2_tween_kind k)
{
    switch (k) {
    case EZ2_TWEEN_LINEAR: return IM_COL32(74, 120, 170, 255);
    case EZ2_TWEEN_CUSTOM: return IM_COL32(190, 120, 50, 255);
    default:               return IM_COL32(85, 85, 85, 255);
    }
}

bool is_selected(ClipView *v, int L, int f)
{
    if (L == v->layer && f == v->key_frame)
        return true;
    return std::find(v->keys.begin(), v->keys.end(), std::make_pair(L, f)) != v->keys.end();
}

void select_only(ClipView *v, int L, int f)
{
    v->layer = L;
    v->key_frame = f;
    v->keys.clear();
}

/* every selected key, the primary included */
std::vector<std::pair<int, int>> selection(ClipView *v)
{
    std::vector<std::pair<int, int>> all = v->keys;
    if (v->layer >= 0 && v->key_frame >= 0 &&
        std::find(all.begin(), all.end(), std::make_pair(v->layer, v->key_frame)) == all.end())
        all.push_back({ v->layer, v->key_frame });
    return all;
}

/* the keys moved `df` frames from where they were at the press: the
 * document is put back as it was (the command's copy) and moved again, so
 * a drag back to where it started changes nothing */
void move_keys(ClipView *v, int df)
{
    ez2_str_free(&v->doc.str);
    ez2_str_copy(&v->doc.cmd.before, &v->doc.str);
    std::vector<std::pair<int, int>> ks = g_tl.keys;
    /* moving right, the rightmost first, so no key lands on one still to move */
    std::sort(ks.begin(), ks.end(), [df](const std::pair<int, int> &a, const std::pair<int, int> &b) {
        return df > 0 ? a.second > b.second : a.second < b.second;
    });
    for (auto &k : ks) {
        if (k.first < 0 || k.first >= v->doc.str.layer_count)
            continue;
        ez2_str_layer *la = &v->doc.str.layers[k.first];
        int p = ez2_tween_pose_at(la, k.second);
        if (p >= 0 && k.second + df >= 0)
            ez2_tween_move_pose(la, p, k.second + df);
    }
    g_tl.moved = df;
    edit_changed(v);
}

void layer_menu(ClipView *v, int L)
{
    ez2_str *s = &v->doc.str;
    if (ImGui::MenuItem("Add a layer below")) {
        edit_begin(v, "add layer");
        int at = ez2_edit_layer_add(s, L + 1);
        edit_end(v);
        select_only(v, at, -1);
    }
    if (ImGui::MenuItem("Duplicate", nullptr, false, L >= 1)) {
        edit_begin(v, "duplicate layer");
        int at = ez2_edit_layer_duplicate(s, L);
        edit_end(v);
        select_only(v, at, -1);
    }
    if (ImGui::MenuItem("Move up", nullptr, false, L >= 2)) {
        edit_begin(v, "move layer");
        ez2_edit_layer_move(s, L, L - 1);
        edit_end(v);
        select_only(v, L - 1, -1);
    }
    if (ImGui::MenuItem("Move down", nullptr, false, L >= 1 && L + 1 < s->layer_count)) {
        edit_begin(v, "move layer");
        ez2_edit_layer_move(s, L, L + 1);
        edit_end(v);
        select_only(v, L + 1, -1);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Delete", nullptr, false, L >= 1)) {
        edit_begin(v, "delete layer");
        ez2_edit_layer_delete(s, L);
        edit_end(v);
        select_only(v, -1, -1);
    }
    if (L == 0)
        ImGui::TextDisabled("layer 0 is the clear colour: it stays first");
}

} // namespace

void panel_timeline()
{
    if (!ImGui::Begin("Timeline")) {
        ImGui::End();
        return;
    }
    ClipView *v = editor().current();
    if (!v) {
        ImGui::TextDisabled("no clip open");
        ImGui::End();
        return;
    }
    transport(v);
    if (v->is_scene) {
        scene_timeline(v);
        ImGui::End();
        return;
    }

    ez2_str &s = v->doc.str;
    if ((int)v->hidden.size() != s.layer_count)
        v->hidden.resize(s.layer_count, 0);
    const float label_w = 190.0f, ruler_h = 22.0f, row_h = 20.0f;
    int total = (v->doc.frames > s.frame_count ? v->doc.frames : s.frame_count) + 30;
    float content_w = label_w + total * v->tl_px + 24.0f;
    float content_h = ruler_h + s.layer_count * row_h + 4.0f;

    ImGui::BeginChild("##tl", ImVec2(0, 0), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    ImVec2 o = ImGui::GetCursorScreenPos();
    float sx = ImGui::GetScrollX();
    ImVec2 view = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    v->tl_origin = o;
    v->tl_label_w = label_w;
    v->tl_ruler_h = ruler_h;
    v->tl_row_h = row_h;
    auto x_of = [&](float f) { return o.x + label_w + f * v->tl_px; };
    auto f_of = [&](float x) { return (int)std::lround((x - o.x - label_w) / v->tl_px); };

    ImGui::InvisibleButton("##tlbtn", ImVec2(content_w, content_h));
    bool hovered = ImGui::IsItemHovered();
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 m = io.MousePos;
    int row = (int)std::floor((m.y - o.y - ruler_h) / row_h);
    bool in_ruler = m.y < o.y + ruler_h;
    bool in_labels = m.x < o.x + sx + label_w;

    /* the key under the pointer */
    int hit_l = -1, hit_f = -1;
    if (!in_ruler && !in_labels && row >= 0 && row < s.layer_count) {
        const ez2_str_layer &la = s.layers[row];
        float best = 6.0f;
        for (int k = 0; k < la.key_count; k++)
            if (ez2_tween_is_pose(&la, k) && std::fabs(x_of((float)la.keys[k].framenum) - m.x) < best) {
                best = std::fabs(x_of((float)la.keys[k].framenum) - m.x);
                hit_l = row;
                hit_f = la.keys[k].framenum;
            }
    }

    /* ---- the press ---- */
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        g_tl = TimelineDrag();
        g_tl.start = m;
        v->playing = false;
        if (in_ruler) {
            g_tl.mode = TlDrag::Scrub;
        } else if (in_labels && row >= 0 && row < s.layer_count) {
            float lx = o.x + sx;
            if (m.x > lx + label_w - 44 && m.x < lx + label_w - 24) {          /* the eye */
                v->hidden[row] = !v->hidden[row];
                v->changes++;
            } else if (m.x >= lx + label_w - 24) {                             /* solo */
                v->solo = v->solo == row ? -1 : row;
                v->changes++;
            } else {
                select_only(v, row, -1);
                g_tl.mode = TlDrag::Layer;
                g_tl.layer_from = row;
            }
        } else if (hit_l >= 0) {
            if (io.KeyCtrl) {
                if (is_selected(v, hit_l, hit_f)) {
                    if (hit_l == v->layer && hit_f == v->key_frame)
                        v->key_frame = -1;
                    v->keys.erase(std::remove(v->keys.begin(), v->keys.end(),
                                              std::make_pair(hit_l, hit_f)), v->keys.end());
                } else {
                    v->keys.push_back({ hit_l, hit_f });
                }
            } else if (io.KeyShift) {
                if (!is_selected(v, hit_l, hit_f))
                    v->keys.push_back({ hit_l, hit_f });
            } else if (!is_selected(v, hit_l, hit_f)) {
                select_only(v, hit_l, hit_f);
            } else {
                /* a click on one of a selection: it becomes the primary */
                if (v->layer >= 0 && v->key_frame >= 0)
                    v->keys.push_back({ v->layer, v->key_frame });
                v->keys.erase(std::remove(v->keys.begin(), v->keys.end(),
                                          std::make_pair(hit_l, hit_f)), v->keys.end());
                v->layer = hit_l;
                v->key_frame = hit_f;
            }
            set_frame(v, hit_f);
            if (!io.KeyCtrl) {
                g_tl.mode = TlDrag::Keys;
                g_tl.keys = selection(v);
                g_tl.start_frame = hit_f;
            }
        } else if (row >= 0 && row < s.layer_count) {
            int f = std::max(0, f_of(m.x));
            if (io.KeyShift || ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                edit_begin(v, "add key");
                int p = ez2_tween_add_pose(&s, row, f, nullptr);
                edit_end(v);
                if (p >= 0)
                    select_only(v, row, f);
                set_frame(v, f);
            } else {
                select_only(v, row, -1);
                set_frame(v, f);
                g_tl.mode = TlDrag::Box;
            }
        }
    }

    /* ---- the drag ---- */
    bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (g_tl.mode == TlDrag::Scrub && held) {
        set_frame(v, f_of(m.x));
    } else if (g_tl.mode == TlDrag::Keys && held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
        int df = (int)std::lround((m.x - g_tl.start.x) / v->tl_px);
        if (!v->doc.cmd.open)
            edit_begin(v, "move keys");
        if (df != g_tl.moved)
            move_keys(v, df);
    }
    if (!held && g_tl.mode != TlDrag::None) {
        if (g_tl.mode == TlDrag::Keys && v->doc.cmd.open) {
            edit_end(v);
            /* the selection follows its keys */
            int df = g_tl.moved;
            if (v->key_frame >= 0)
                v->key_frame += df;
            for (auto &k : v->keys)
                k.second += df;
            set_frame(v, v->frame + df);
        } else if (g_tl.mode == TlDrag::Box &&
                   std::fabs(m.x - g_tl.start.x) + std::fabs(m.y - g_tl.start.y) > 4.0f) {
            float x0 = std::fmin(g_tl.start.x, m.x), x1 = std::fmax(g_tl.start.x, m.x);
            float y0 = std::fmin(g_tl.start.y, m.y), y1 = std::fmax(g_tl.start.y, m.y);
            v->keys.clear();
            v->key_frame = -1;
            for (int L = 0; L < s.layer_count; L++) {
                float yc = o.y + ruler_h + L * row_h + row_h * 0.5f;
                if (yc < y0 || yc > y1)
                    continue;
                for (int k = 0; k < s.layers[L].key_count; k++) {
                    float x = x_of((float)s.layers[L].keys[k].framenum);
                    if (ez2_tween_is_pose(&s.layers[L], k) && x >= x0 && x <= x1)
                        v->keys.push_back({ L, s.layers[L].keys[k].framenum });
                }
            }
            if (!v->keys.empty()) {
                v->layer = v->keys.back().first;
                v->key_frame = v->keys.back().second;
                v->keys.pop_back();
            }
        } else if (g_tl.mode == TlDrag::Layer && row >= 1 && row < s.layer_count &&
                   g_tl.layer_from >= 1 && row != g_tl.layer_from) {
            edit_begin(v, "move layer");
            ez2_edit_layer_move(&s, g_tl.layer_from, row);
            edit_end(v);
            select_only(v, row, -1);
        }
        g_tl.mode = TlDrag::None;
    }
    if (hovered && io.KeyCtrl && io.MouseWheel != 0.0f) {
        float f_at = (m.x - o.x - label_w) / v->tl_px;
        v->tl_px = std::fmax(0.25f, std::fmin(40.0f, v->tl_px * std::pow(1.2f, io.MouseWheel)));
        ImGui::SetScrollX(std::fmax(0.0f, label_w + f_at * v->tl_px - (m.x - o.x - sx)));
    }
    if (hovered && in_labels && row >= 0 && row < s.layer_count && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        select_only(v, row, -1);
        ImGui::OpenPopup("##layermenu");
    }
    if (ImGui::BeginPopup("##layermenu")) {
        if (v->layer >= 0 && v->layer < s.layer_count)
            layer_menu(v, v->layer);
        ImGui::EndPopup();
    }

    /* ---- the ruler ---- */
    int step = tick_step(v->tl_px);
    float vis0 = sx - label_w, vis1 = sx + view.x;
    int f0 = (int)std::fmax(0.0f, std::floor(vis0 / v->tl_px / step) * step);
    for (int f = f0; f <= total && label_w + f * v->tl_px <= vis1 + step * v->tl_px; f += step) {
        float x = x_of((float)f);
        dl->AddLine(ImVec2(x, o.y + ruler_h - 6), ImVec2(x, o.y + content_h), IM_COL32(45, 45, 45, 255));
        char t[16];
        snprintf(t, sizeof t, "%d", f);
        dl->AddText(ImVec2(x + 2, o.y + 3), IM_COL32(140, 140, 140, 255), t);
    }

    /* ---- the rows ---- */
    for (int L = 0; L < s.layer_count; L++) {
        const ez2_str_layer &la = s.layers[L];
        float y = o.y + ruler_h + L * row_h, yc = y + row_h * 0.5f;
        bool vis = layer_visible(v, L);
        dl->AddRectFilled(ImVec2(o.x + label_w, y + 1), ImVec2(o.x + content_w, y + row_h - 1),
                          L == v->layer ? IM_COL32(34, 42, 56, 255) : IM_COL32(24, 24, 24, 255));
        int last = -1;
        for (int k = 0; k < la.key_count; k++)
            if (la.keys[k].framenum > last)
                last = la.keys[k].framenum;
        for (int k = 0; k < la.key_count; k++) {
            if (!ez2_tween_is_pose(&la, k))
                continue;
            int n = ez2_tween_next_pose(&la, k);
            float xa = x_of((float)la.keys[k].framenum);
            float xb = x_of((float)(n >= 0 ? la.keys[n].framenum : last));
            ImU32 bar = kind_colour(ez2_tween_kind_of(&la, k));
            if (!vis)
                bar = (bar & 0x00ffffff) | 0x60000000;
            dl->AddRectFilled(ImVec2(xa, yc - 4), ImVec2(std::fmax(xb, xa + 2), yc + 4), bar);
            bool sel = is_selected(v, L, la.keys[k].framenum);
            bool primary = L == v->layer && la.keys[k].framenum == v->key_frame;
            dl->AddCircleFilled(ImVec2(xa, yc), sel ? 5.0f : 3.5f,
                                primary ? IM_COL32(255, 230, 120, 255)
                                : sel ? IM_COL32(255, 170, 60, 255) : IM_COL32(220, 220, 220, 255));
        }
        if (last >= 0) {
            float xl = x_of((float)last);
            dl->AddLine(ImVec2(xl, yc - 7), ImVec2(xl, yc + 7), IM_COL32(200, 90, 90, 255), 2.0f);
        }
    }

    /* ---- the box being drawn, the layer being dragged ---- */
    if (g_tl.mode == TlDrag::Box && held)
        dl->AddRect(g_tl.start, m, IM_COL32(255, 200, 80, 200));
    if (g_tl.mode == TlDrag::Layer && held && row >= 1 && row < s.layer_count && row != g_tl.layer_from) {
        float y = o.y + ruler_h + row * row_h;
        dl->AddLine(ImVec2(o.x + sx, y), ImVec2(o.x + sx + view.x, y), IM_COL32(120, 200, 255, 255), 2.0f);
    }

    /* ---- the playhead ---- */
    float xp = x_of((float)v->frame);
    dl->AddLine(ImVec2(xp, o.y), ImVec2(xp, o.y + content_h), IM_COL32(255, 80, 80, 255), 1.5f);

    /* ---- the labels, pinned to the left edge as it scrolls ---- */
    float lx = o.x + sx;
    dl->AddRectFilled(ImVec2(lx, o.y), ImVec2(lx + label_w, o.y + content_h), IM_COL32(18, 18, 18, 255));
    for (int L = 0; L < s.layer_count; L++) {
        float y = o.y + ruler_h + L * row_h;
        char t[96];
        if (L == 0)
            snprintf(t, sizeof t, "0  clear colour");
        else
            snprintf(t, sizeof t, "%d  %d tex, %d poses", L, s.layers[L].texture_count,
                     ez2_tween_pose_count(&s.layers[L]));
        dl->AddText(ImVec2(lx + 6, y + 3),
                    L == v->layer ? IM_COL32(255, 230, 120, 255) : IM_COL32(170, 170, 170, 255), t);
        /* the eye and solo */
        dl->AddText(ImVec2(lx + label_w - 40, y + 3),
                    v->hidden[L] ? IM_COL32(90, 90, 90, 255) : IM_COL32(170, 200, 170, 255),
                    v->hidden[L] ? "--" : "()");
        dl->AddText(ImVec2(lx + label_w - 18, y + 3),
                    v->solo == L ? IM_COL32(255, 210, 80, 255) : IM_COL32(90, 90, 90, 255), "S");
    }
    if (hovered && in_labels && row >= 0 && row < s.layer_count && g_tl.mode == TlDrag::None) {
        float lxm = m.x - lx;
        if (lxm > label_w - 44 && lxm < label_w - 24)
            ImGui::SetTooltip("show / hide in the preview (never saved)");
        else if (lxm >= label_w - 24)
            ImGui::SetTooltip("solo in the preview (never saved)");
        else
            ImGui::SetTooltip("drag onto another row to reorder; right-click for more");
    }

    /* ---- keep the playhead in view while playing ---- */
    if (v->playing && v->follow) {
        float rel = xp - o.x;
        if (rel < sx + label_w || rel > sx + view.x - 40.0f)
            ImGui::SetScrollX(std::fmax(0.0f, rel - label_w - 20.0f));
    }
    ImGui::EndChild();
    ImGui::End();
}
