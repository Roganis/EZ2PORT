/* The Properties panel, read-only in step 1 (EZ2EDIT-ROADMAP.md).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The clip, and for the selected layer: the pose in force at the frame and
 * how it moves (core/tween.h), then what the player draws there - the
 * TWEENED row (ez2_bga_clip_row), not the key as written, so the numbers
 * are the ones on the screen. Editing arrives in step 2.
 */
#include "editor.h"

#include "../core/tween.h"
#include "../../../scene/bga.h"

#include <cstdarg>
#include <cstdio>

namespace {

const char *kind_name(ez2_tween_kind k)
{
    switch (k) {
    case EZ2_TWEEN_NONE:   return "holds (no delta)";
    case EZ2_TWEEN_HOLD:   return "holds (zero delta)";
    case EZ2_TWEEN_LINEAR: return "moves to the next pose";
    default:               return "moves by its own delta (custom)";
    }
}

void row(const char *name, const char *fmt, ...) IM_FMTARGS(2);
void row(const char *name, const char *fmt, ...)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    va_list ap;
    va_start(ap, fmt);
    ImGui::TextWrappedV(fmt, ap);
    va_end(ap);
}

bool begin_table(const char *id)
{
    return ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg);
}

} // namespace

void panel_properties()
{
    if (!ImGui::Begin("Properties")) {
        ImGui::End();
        return;
    }
    ClipView *v = editor().current();
    if (!v) {
        ImGui::TextDisabled("no clip open");
        ImGui::End();
        return;
    }
    const ez2_doc_clip &d = v->doc;
    const ez2_str &s = d.str;

    ImGui::SeparatorText("Clip");
    if (begin_table("##clip")) {
        row("game path", "%s", d.game_path[0] ? d.game_path : "(outside the game tree)");
        row("read from", "%s%s", d.from_theme ? "the theme: " : "", d.file);
        row("frames", "%d (header %d), loop every %d", d.frames, s.frame_count, d.period);
        row("rate", "%d fps", d.fps);
        row("layers", "%d", s.layer_count);
        ImGui::EndTable();
    }

    if (v->layer < 0 || v->layer >= s.layer_count) {
        ImGui::TextDisabled("click a sprite on the picture, or a row of the timeline");
        ImGui::End();
        return;
    }
    const int L = v->layer;
    const ez2_str_layer &la = s.layers[L];
    char head[64];
    snprintf(head, sizeof head, "Layer %d%s", L, L == 0 ? " - the clear colour" : "");
    ImGui::SeparatorText(head);

    int a = ez2_tween_active(&la, v->frame);
    if (begin_table("##pose")) {
        row("keys", "%d, of them %d poses", la.key_count, ez2_tween_pose_count(&la));
        if (a >= 0) {
            int n = ez2_tween_next_pose(&la, a), di = ez2_tween_delta_of(&la, a);
            row("pose in force", "frame %d", la.keys[a].framenum);
            row("it", "%s", kind_name(ez2_tween_kind_of(&la, a)));
            if (n >= 0)
                row("next pose", "frame %d", la.keys[n].framenum);
            if (di >= 0)
                row("cells", "%s, %g a frame", anim_name(la.keys[di].anim_type),
                    la.keys[di].anim_delta <= 100000.0f ? la.keys[di].anim_delta : 0.0f);
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Drawn at this frame");
    ez2_str_key k;
    int tw = 0, th = 0;
    if (!ez2_bga_clip_row(d.clip, v->frame, L, &k, &tw, &th)) {
        ImGui::TextDisabled("nothing - the row has not started, or has retired");
    } else if (begin_table("##row")) {
        int cell = (int)k.texture_id;
        row("texture", "%d: %s  (%dx%d)", cell,
            cell >= 0 && cell < la.texture_count ? la.textures[cell] : "?", tw, th);
        row("position", "%.2f, %.2f", k.pos[0], k.pos[1]);
        row("corners x", "%.1f  %.1f  %.1f  %.1f", k.quad[0], k.quad[1], k.quad[2], k.quad[3]);
        row("corners y", "%.1f  %.1f  %.1f  %.1f", k.quad[4], k.quad[5], k.quad[6], k.quad[7]);
        row("angle", "%.1f  (%.1f deg; 1024 is a turn)", k.rotation, k.rotation * 360.0f / 1024.0f);
        row("colour", "%.0f %.0f %.0f, alpha %.0f", k.color[0], k.color[1], k.color[2], k.color[3]);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::ColorButton("##c", ImVec4(k.color[0] / 255.0f, k.color[1] / 255.0f,
                                         k.color[2] / 255.0f, k.color[3] / 255.0f),
                           ImGuiColorEditFlags_AlphaPreview, ImVec2(60, 14));
        row("uv", "%.4f, %.4f  size %.4f x %.4f", k.uv0[0], k.uv0[1], k.uv0[2], k.uv0[3]);
        row("uv, stage 2", "%.4f, %.4f  size %.4f x %.4f", k.uv1[0], k.uv1[1], k.uv1[2], k.uv1[3]);
        row("blend", "%s / %s", blend_name(k.src_blend), blend_name(k.dst_blend));
        row("stage mode", "%d", k.stage_mode);
        ImGui::EndTable();
    }

    if (la.texture_count > 0 && ImGui::TreeNode("##tex", "Textures (%d)", la.texture_count)) {
        for (int t = 0; t < la.texture_count; t++)
            ImGui::Text("%3d  %s", t, la.textures[t]);
        ImGui::TreePop();
    }
    ImGui::End();
}
