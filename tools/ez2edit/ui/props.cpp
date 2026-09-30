/* The Properties panel (EZ2EDIT-ROADMAP.md steps 1-2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The clip; the selected layer; and ITS KEY - the one selected on the
 * timeline, else the one in force at the playhead - with every field the
 * reference Str Editor has: frame, tween to next (and ease), position, the
 * four corners, angle (1024 is a turn), colour and alpha (0..255), the
 * blend pair by D3DBLEND name, texture, the cell animation and its delay
 * (on the key's delta), uv, uv of stage 2, stage mode. The fields drag and
 * Ctrl+click types; a drag is one undo step (ui/edits.cpp). The key's
 * numbers are its OWN; what the player draws at the frame - tweened - is
 * below them, read-only.
 */
#include "editor.h"

#include "../../../scene/bga.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace {

const char *kind_name(ez2_tween_kind k)
{
    switch (k) {
    case EZ2_TWEEN_NONE:   return "holds (no delta)";
    case EZ2_TWEEN_HOLD:   return "holds (zero delta)";
    case EZ2_TWEEN_LINEAR: return "moves to the next key";
    default:               return "moves by its own delta (the file's)";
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

/* a labelled field row: the label left, the widget filling the rest */
void label(const char *name)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-1);
}

bool blend_combo(const char *id, int *b)
{
    bool changed = false;
    if (ImGui::BeginCombo(id, blend_name(*b))) {
        for (int i = 0; i < 12; i++)
            if (ImGui::Selectable(blend_name(i), i == *b)) {
                *b = i;
                changed = true;
            }
        ImGui::EndCombo();
    }
    return changed;
}

/* a pose's number changed by a widget: the bracket opens on the first
 * change (the undo copy is the document before it) and stays open while
 * the widget is held (edits_frame closes it) */
struct PoseEdit {
    ClipView *v;
    int L, p;
    ez2_str_key *key() { return &v->doc.str.layers[L].keys[p]; }
    void touch(const char *what)
    {
        value_begin(v, L, p, what);
    }
    void done() { value_changed(v); }
};

void clip_section(ClipView *v)
{
    ez2_doc_clip &d = v->doc;
    ez2_str &s = d.str;

    ImGui::SeparatorText("Clip");
    if (ImGui::Button("Save"))
        save_doc(v);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+S - the JSON edit form, into the theme at the clip's game path");
    ImGui::SameLine();
    if (ImGui::Button("Export .str"))
        export_doc(v);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+E - the binary form, beside the JSON (what a cabinet reads)");
    ImGui::SameLine();
    const char *u = ez2_cmd_undo_label(&d.cmd), *r = ez2_cmd_redo_label(&d.cmd);
    ImGui::BeginDisabled(!u);
    if (ImGui::Button("Undo") && ez2_doc_clip_undo(&d))
        v->changes++;
    if (u && ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+Z: %s", u);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!r);
    if (ImGui::Button("Redo") && ez2_doc_clip_redo(&d))
        v->changes++;
    if (r && ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+Y: %s", r);
    ImGui::EndDisabled();

    if (!begin_table("##clip"))
        return;
    row("game path", "%s", d.game_path[0] ? d.game_path : "(outside the game tree)");
    row("read from", "%s%s", d.from_theme ? "the theme: " : "", d.file);
    label("rate (fps)");
    int fps = s.fps;
    if (ImGui::InputInt("##fps", &fps, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue) && fps > 0 && fps != s.fps) {
        edit_begin(v, "rate");
        s.fps = fps;
        edit_end(v);
    }
    label("frames (header)");
    int fc = s.frame_count;
    if (ImGui::InputInt("##fc", &fc, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue) && fc >= 0 && fc != s.frame_count) {
        edit_begin(v, "frame count");
        s.frame_count = fc;
        edit_end(v);
    }
    row("last key", "frame %d, loops every %d", d.frames, d.period);
    ImGui::EndTable();

    auto screens = screens_using(v);
    if (!screens.empty()) {
        ImGui::TextDisabled("on:");
        for (auto &sc : screens) {
            ImGui::SameLine();
            if (ImGui::SmallButton(sc.second.c_str()))
                launch_screen(sc.first);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("launch ez2play on this screen with the theme");
        }
        if (editor().launched) {
            ImGui::SameLine();
            if (ImGui::SmallButton("stop"))
                stop_launched();
        }
    }
}

void key_section(ClipView *v, int L)
{
    ez2_str &s = v->doc.str;
    ez2_str_layer &la = s.layers[L];
    int p = target_pose(v, L);

    if (p < 0) {
        ImGui::TextDisabled("the layer has no key - double-click its row on the timeline to add one");
        return;
    }
    const bool selected = v->key_frame >= 0 && la.keys[p].framenum == v->key_frame;
    char head[96];
    snprintf(head, sizeof head, "Key at frame %d%s", la.keys[p].framenum,
             selected ? "" : "  (in force at the playhead)");
    ImGui::SeparatorText(head);
    PoseEdit pe{ v, L, p };

    if (!begin_table("##key"))
        return;

    /* the frame: a move in time, one command on Enter */
    label("frame");
    int f = la.keys[p].framenum;
    if (ImGui::InputInt("##frame", &f, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue) &&
        f >= 0 && f != la.keys[p].framenum) {
        edit_begin(v, "move key");
        int np = ez2_tween_move_pose(&s.layers[L], p, f);
        edit_end(v);
        if (np >= 0) {
            v->key_frame = f;
            set_frame(v, f);
        } else {
            say("another key is at frame " + std::to_string(f), true);
        }
        p = target_pose(v, L);
        pe.p = p;
    }

    /* the tween: to the next key, or a hold */
    ez2_tween_kind kind = ez2_tween_kind_of(&la, p);
    bool has_next = ez2_tween_next_pose(&la, p) >= 0;
    label("tween to next");
    bool tw = kind == EZ2_TWEEN_LINEAR;
    ImGui::BeginDisabled(!has_next);
    if (ImGui::Checkbox("##tween", &tw)) {
        edit_begin(v, tw ? "tween" : "hold");
        if (tw)
            ez2_tween_set_linear(&s.layers[L], p);
        else
            ez2_tween_set_hold(&s.layers[L], p);
        edit_end(v);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", kind_name(kind));
    if (has_next) {
        static int pieces = 6;
        label("ease to next");
        ImGui::SetNextItemWidth(60);
        ImGui::InputInt("##pieces", &pieces, 0, 0);
        if (pieces < 2) pieces = 2;
        ImGui::SameLine();
        if (ImGui::Button("ease")) {
            edit_begin(v, "ease");
            int n = ez2_tween_ease(&s.layers[L], p, pieces);
            edit_end(v);
            say("eased to the next key in " + std::to_string(n + 1) + " pieces");
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("the segment to the next key as that many straight pieces on an\n"
                              "ease-in-out curve (the format moves in straight lines)");
    }

    /* the numbers, through the tween bracket */
    ez2_str_key *k = pe.key();
    label("position");
    float pos[2] = { k->pos[0], k->pos[1] };
    if (ImGui::DragFloat2("##pos", pos, 1.0f, -4096, 4096, "%.2f")) {
        pe.touch("position");
        k = pe.key();
        k->pos[0] = pos[0];
        k->pos[1] = pos[1];
        pe.done();
    }
    for (int i = 0; i < 4; i++) {
        char name[16], id[16];
        snprintf(name, sizeof name, "corner P%d", i + 1);
        snprintf(id, sizeof id, "##p%d", i);
        label(name);
        float c[2] = { k->quad[i], k->quad[4 + i] };
        if (ImGui::DragFloat2(id, c, 1.0f, -4096, 4096, "%.1f")) {
            pe.touch("corner");
            k = pe.key();
            k->quad[i] = c[0];
            k->quad[4 + i] = c[1];
            pe.done();
        }
    }
    label("angle");
    float ang = k->rotation;
    if (ImGui::DragFloat("##ang", &ang, 1.0f, -8192, 8192, "%.0f")) {
        pe.touch("angle");
        k = pe.key();
        k->rotation = ang;
        pe.done();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("1024 is a full turn; this is %.1f degrees", k->rotation * 360.0f / 1024.0f);
    label("colour, alpha");
    float col[4] = { k->color[0] / 255.0f, k->color[1] / 255.0f, k->color[2] / 255.0f, k->color[3] / 255.0f };
    if (ImGui::ColorEdit4("##col", col, ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_AlphaBar |
                                         ImGuiColorEditFlags_AlphaPreviewHalf)) {
        pe.touch("colour");
        k = pe.key();
        for (int i = 0; i < 4; i++)
            k->color[i] = std::round(col[i] * 255.0f);
        pe.done();
    }
    label("blend source");
    int sb = k->src_blend, db = k->dst_blend;
    if (blend_combo("##src", &sb)) {
        pe.touch("blend");
        pe.key()->src_blend = sb;
        pe.done();
    }
    label("blend dest");
    if (blend_combo("##dst", &db)) {
        pe.touch("blend");
        pe.key()->dst_blend = db;
        pe.done();
    }
    k = pe.key();
    label("texture");
    int cell = (int)k->texture_id;
    if (ImGui::BeginCombo("##tex", cell >= 0 && cell < la.texture_count ? la.textures[cell] : "(none)")) {
        for (int t = 0; t < la.texture_count; t++) {
            char item[160];
            snprintf(item, sizeof item, "%d  %s", t, la.textures[t]);
            if (ImGui::Selectable(item, t == cell)) {
                pe.touch("texture");
                pe.key()->texture_id = (float)t;
                pe.done();
            }
        }
        ImGui::EndCombo();
    }
    /* the cell animation lives on the key's DELTA (ez2/strplay.c) */
    int di = ez2_tween_delta_of(&la, p);
    label("cells");
    int at = di >= 0 ? la.keys[di].anim_type : 0;
    if (ImGui::BeginCombo("##anim", anim_name(at))) {
        for (int a = 0; a < 6; a++)
            if (ImGui::Selectable(anim_name(a), a == at)) {
                pe.touch("cells");
                int d2 = ez2_tween_ensure_delta(&s.layers[L], p);
                if (d2 >= 0)
                    s.layers[L].keys[d2].anim_type = a;
                pe.done();
            }
        ImGui::EndCombo();
    }
    di = ez2_tween_delta_of(&s.layers[L], p);
    label("cells a frame");
    float sp = di >= 0 && s.layers[L].keys[di].anim_delta <= 100000.0f ? s.layers[L].keys[di].anim_delta : 0.0f;
    if (ImGui::DragFloat("##delay", &sp, 0.01f, 0.0f, 64.0f, sp == 0.0f ? "still" : "%.3f")) {
        pe.touch("cell speed");
        int d2 = ez2_tween_ensure_delta(&s.layers[L], p);
        if (d2 >= 0)
            s.layers[L].keys[d2].anim_delta = sp > 0.0f ? sp : INFINITY;
        pe.done();
    }
    k = pe.key();
    label("uv");
    float uv[4] = { k->uv0[0], k->uv0[1], k->uv0[2], k->uv0[3] };
    if (ImGui::DragFloat4("##uv0", uv, 0.001f, -8.0f, 8.0f, "%.4f")) {
        pe.touch("uv");
        k = pe.key();
        for (int i = 0; i < 4; i++) k->uv0[i] = uv[i];
        pe.done();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("u, v, width, height - an offset and a SIZE, not two corners");
    k = pe.key();
    label("uv, stage 2");
    float uv1[4] = { k->uv1[0], k->uv1[1], k->uv1[2], k->uv1[3] };
    if (ImGui::DragFloat4("##uv1", uv1, 0.001f, -8.0f, 8.0f, "%.4f")) {
        pe.touch("uv stage 2");
        k = pe.key();
        for (int i = 0; i < 4; i++) k->uv1[i] = uv1[i];
        pe.done();
    }
    k = pe.key();
    label("stage mode");
    int sm = k->stage_mode;
    if (ImGui::SliderInt("##stage", &sm, 0, 15, "recipe %d")) {
        pe.touch("stage mode");
        pe.key()->stage_mode = sm;
        pe.done();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("KGraphics::m408130's sixteen texture-stage recipes\n"
                          "(platform/gl/combiner.h); 0 on nearly every key");
    ImGui::EndTable();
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
    clip_section(v);

    ez2_str &s = v->doc.str;
    if (v->layer < 0 || v->layer >= s.layer_count) {
        ImGui::TextDisabled("click a sprite on the picture, or a row of the timeline");
        ImGui::End();
        return;
    }
    const int L = v->layer;
    char head[64];
    snprintf(head, sizeof head, "Layer %d%s", L, L == 0 ? " - the clear colour" : "");
    ImGui::SeparatorText(head);
    if ((int)v->hidden.size() == s.layer_count) {
        bool shown = !v->hidden[L], solo = v->solo == L;
        if (ImGui::Checkbox("shown", &shown)) {
            v->hidden[L] = !shown;
            v->changes++;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("solo", &solo)) {
            v->solo = solo ? L : -1;
            v->changes++;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(the preview only)");
    }
    if (s.layers[L].texture_count > 0 &&
        ImGui::TreeNode("##tex", "Textures (%d)", s.layers[L].texture_count)) {
        for (int t = 0; t < s.layers[L].texture_count; t++)
            ImGui::Text("%3d  %s", t, s.layers[L].textures[t]);
        ImGui::TreePop();
    }

    key_section(v, L);

    if (ImGui::CollapsingHeader("Drawn at this frame (tweened)")) {
        ez2_str_key k;
        int tw = 0, th = 0;
        if (!ez2_bga_clip_row(v->doc.clip, v->frame, L, &k, &tw, &th)) {
            ImGui::TextDisabled("nothing - the row has not started, or has retired");
        } else if (begin_table("##row")) {
            int cell = (int)k.texture_id;
            const ez2_str_layer &la = s.layers[L];
            row("texture", "%d: %s  (%dx%d)", cell,
                cell >= 0 && cell < la.texture_count ? la.textures[cell] : "?", tw, th);
            row("position", "%.2f, %.2f", k.pos[0], k.pos[1]);
            row("corners x", "%.1f  %.1f  %.1f  %.1f", k.quad[0], k.quad[1], k.quad[2], k.quad[3]);
            row("corners y", "%.1f  %.1f  %.1f  %.1f", k.quad[4], k.quad[5], k.quad[6], k.quad[7]);
            row("angle", "%.1f", k.rotation);
            row("colour", "%.0f %.0f %.0f, alpha %.0f", k.color[0], k.color[1], k.color[2], k.color[3]);
            row("uv", "%.4f, %.4f  size %.4f x %.4f", k.uv0[0], k.uv0[1], k.uv0[2], k.uv0[3]);
            row("blend", "%s / %s", blend_name(k.src_blend), blend_name(k.dst_blend));
            ImGui::EndTable();
        }
    }
    ImGui::End();
}
