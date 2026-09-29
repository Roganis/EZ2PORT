/* The Timeline panel: the transport, and a row per layer (step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * A row is a layer's POSES (core/tween.h): a dot at each, a bar to the next
 * pose coloured by how the pose moves - grey, it holds (NONE or HOLD);
 * blue, LINEAR to the next; orange, CUSTOM, a delta of the file's own - and
 * a tick at the row's last key, where the player retires it. Click or drag
 * anywhere to seek; click a row to select its layer; Ctrl+wheel zooms the
 * frame axis.
 */
#include "editor.h"

#include "../core/tween.h"

#include <cmath>
#include <cstdio>

namespace {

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
        set_frame(v, v->doc.frames);
    ImGui::SameLine();
    ImGui::Checkbox("loop", &v->loop);
    ImGui::SameLine();
    ImGui::Text("frame %d / %d   %d fps   loop every %d", v->frame, v->doc.frames,
                v->doc.fps, v->doc.period);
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

    const ez2_str &s = v->doc.str;
    const float label_w = 170.0f, ruler_h = 22.0f, row_h = 20.0f;
    int total = (v->doc.frames > s.frame_count ? v->doc.frames : s.frame_count) + 2;
    float content_w = label_w + total * v->tl_px + 24.0f;
    float content_h = ruler_h + s.layer_count * row_h + 4.0f;

    ImGui::BeginChild("##tl", ImVec2(0, 0), ImGuiChildFlags_Borders,
                      ImGuiWindowFlags_HorizontalScrollbar);
    ImVec2 o = ImGui::GetCursorScreenPos();
    float sx = ImGui::GetScrollX();
    ImVec2 view = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    auto x_of = [&](float f) { return o.x + label_w + f * v->tl_px; };

    ImGui::InvisibleButton("##tlbtn", ImVec2(content_w, content_h));
    bool hovered = ImGui::IsItemHovered();
    ImVec2 m = ImGui::GetIO().MousePos;

    /* ---- the mouse ---- */
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        bool in_labels = m.x < o.x + sx + label_w;
        int row = (int)std::floor((m.y - o.y - ruler_h) / row_h);
        if (ImGui::IsItemActivated() && row >= 0 && row < s.layer_count)
            v->layer = row;
        if (!in_labels || !ImGui::IsItemActivated()) {
            int f = (int)std::lround((m.x - o.x - label_w) / v->tl_px);
            v->playing = false;
            set_frame(v, f);
        }
    }
    if (hovered && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f) {
        float f_at = (m.x - o.x - label_w) / v->tl_px;
        v->tl_px = std::fmax(0.25f, std::fmin(40.0f, v->tl_px * std::pow(1.2f, ImGui::GetIO().MouseWheel)));
        ImGui::SetScrollX(std::fmax(0.0f, label_w + f_at * v->tl_px - (m.x - o.x - sx)));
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
            dl->AddRectFilled(ImVec2(xa, yc - 4), ImVec2(std::fmax(xb, xa + 2), yc + 4),
                              kind_colour(ez2_tween_kind_of(&la, k)));
            dl->AddCircleFilled(ImVec2(xa, yc), 3.5f,
                                L == v->layer ? IM_COL32(255, 230, 120, 255) : IM_COL32(220, 220, 220, 255));
        }
        if (last >= 0) {
            float xl = x_of((float)last);
            dl->AddLine(ImVec2(xl, yc - 7), ImVec2(xl, yc + 7), IM_COL32(200, 90, 90, 255), 2.0f);
        }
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
