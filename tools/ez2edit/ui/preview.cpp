/* The Preview panel: the clip drawn by the port (EZ2EDIT-ROADMAP.md step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The frame is ez2_bga_clip_draw into the document's offscreen canvas (P2)
 * - the port's code, combiners and all - and shown as an image. By default
 * the canvas is drawn at the size it is shown, as the game draws into a
 * window of that size; "1:1 pixels" draws it at canvas size and scales the
 * picture, nearest or linear. The layers' quads come from
 * ez2_bga_clip_row, the tweened key the player draws, so a box sits exactly
 * where the port puts the sprite.
 */
#include "editor.h"

#include "../../../scene/bga.h"

#include <cmath>
#include <cstdio>

namespace {

/* a row's four corners in canvas pixels, as ez2bga's `boxes` computes them */
bool row_quad(ClipView *v, int layer, ImVec2 out[4])
{
    ez2_str_key k;
    int tw = 0, th = 0;
    if (!ez2_bga_clip_row(v->doc.clip, v->frame, layer, &k, &tw, &th))
        return false;
    int a = (int)k.rotation;
    float s, c;
    const double turn = 2.0 * 3.14159265358979323846 / 1024.0;
    if (a < 0) {
        s = -(float)std::sin(((-a) & 0x3ff) * turn);
        a = -a;
    } else {
        s = (float)std::sin((a & 0x3ff) * turn);
    }
    c = (float)std::cos((a & 0x3ff) * turn);
    for (int i = 0; i < 4; i++) {
        float qx = k.quad[i], qy = k.quad[4 + i];
        out[i] = ImVec2(qx * c - qy * s + k.pos[0], qx * s + qy * c + k.pos[1]);
    }
    return true;
}

bool in_quad(const ImVec2 q[4], ImVec2 p)
{
    /* the corners run ax,bx,cx,dx - a quad, maybe crossed; test both triangles */
    auto tri = [](ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 p) {
        float d1 = (p.x - b.x) * (a.y - b.y) - (a.x - b.x) * (p.y - b.y);
        float d2 = (p.x - c.x) * (b.y - c.y) - (b.x - c.x) * (p.y - c.y);
        float d3 = (p.x - a.x) * (c.y - a.y) - (c.x - a.x) * (p.y - a.y);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
        return !(neg && pos);
    };
    return tri(q[0], q[1], q[2], p) || tri(q[0], q[2], q[3], p) ||
           tri(q[0], q[1], q[3], p) || tri(q[1], q[2], q[3], p);
}

void tabs()
{
    Editor &ed = editor();
    int close = -1;
    if (!ImGui::BeginTabBar("##docs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll))
        return;
    for (size_t i = 0; i < ed.docs.size(); i++) {
        bool open = true;
        char label[600];
        snprintf(label, sizeof label, "%s##tab%p", view_name(ed.docs[i].get()),
                 (void *)ed.docs[i].get());
        ImGuiTabItemFlags f = (int)i == ed.select ? ImGuiTabItemFlags_SetSelected : 0;
        if (view_dirty(ed.docs[i].get()))
            f |= ImGuiTabItemFlags_UnsavedDocument;
        if (ImGui::BeginTabItem(label, &open, f)) {
            ed.cur = (int)i;
            ImGui::EndTabItem();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", view_file(ed.docs[i].get()));
        if (!open)
            close = (int)i;
    }
    ed.select = -1;
    ImGui::EndTabBar();
    if (close >= 0)
        request_close(close);
}


/* ---- editing on the picture ------------------------------------------------ */

enum class Drag { None, Move, Scale, Rotate };

struct PictureDrag {
    Drag mode = Drag::None;
    int  layer = -1;
    ImVec2 start;                /* the mouse at the press, canvas pixels */
    std::vector<std::pair<int, ez2_str_key>> orig;   /* (pose frame, the pose as it was) */
    ImVec2 pivot;                /* scale: the quad's centre; rotate: the pose position */
    float  a0 = 0, d0 = 1;       /* the pointer's angle / distance from it at the press */
    ImVec2 box0[2];              /* the layer's drawn box at the press (snapping) */
    float  guide_x = -1, guide_y = -1;
};
PictureDrag g_drag;

ImVec2 bbox_min(const ImVec2 q[4])
{
    return ImVec2(std::fmin(std::fmin(q[0].x, q[1].x), std::fmin(q[2].x, q[3].x)),
                  std::fmin(std::fmin(q[0].y, q[1].y), std::fmin(q[2].y, q[3].y)));
}
ImVec2 bbox_max(const ImVec2 q[4])
{
    return ImVec2(std::fmax(std::fmax(q[0].x, q[1].x), std::fmax(q[2].x, q[3].x)),
                  std::fmax(std::fmax(q[0].y, q[1].y), std::fmax(q[2].y, q[3].y)));
}

/* the poses a picture edit of layer L acts on: the one in force (or
 * selected), or with Shift every pose of the layer */
void take_originals(ClipView *v, int L, bool all)
{
    g_drag.orig.clear();
    const ez2_str_layer *la = &v->doc.str.layers[L];
    int one = target_pose(v, L);
    for (int k = 0; k < la->key_count; k++)
        if (ez2_tween_is_pose(la, k) && (all || k == one))
            g_drag.orig.push_back({ la->keys[k].framenum, la->keys[k] });
}

ez2_str_key *pose_by_frame(ClipView *v, int L, int frame)
{
    int p = ez2_tween_pose_at(&v->doc.str.layers[L], frame);
    return p >= 0 ? &v->doc.str.layers[L].keys[p] : nullptr;
}

void begin_drag(ClipView *v, Drag mode, int L, ImVec2 mc, const ImVec2 q[4], bool all)
{
    int p = target_pose(v, L);
    if (p < 0)
        return;
    g_drag = PictureDrag();
    g_drag.mode = mode;
    g_drag.layer = L;
    g_drag.start = mc;
    take_originals(v, L, all);
    const ez2_str_key &k = v->doc.str.layers[L].keys[p];
    if (mode == Drag::Rotate) {
        g_drag.pivot = ImVec2(k.pos[0], k.pos[1]);
    } else {
        g_drag.pivot = ImVec2((q[0].x + q[1].x + q[2].x + q[3].x) * 0.25f,
                              (q[0].y + q[1].y + q[2].y + q[3].y) * 0.25f);
    }
    g_drag.a0 = std::atan2(mc.y - g_drag.pivot.y, mc.x - g_drag.pivot.x);
    g_drag.d0 = std::fmax(1.0f, std::hypot(mc.x - g_drag.pivot.x, mc.y - g_drag.pivot.y));
    g_drag.box0[0] = bbox_min(q);
    g_drag.box0[1] = bbox_max(q);
    value_begin(v, L, p, mode == Drag::Move ? "move" : mode == Drag::Scale ? "scale" : "rotate");
}

/* snap a moved box's edges and centre to the canvas and the other layers */
ImVec2 snap(ClipView *v, ImVec2 d, float zoom, int cw, int ch)
{
    g_drag.guide_x = g_drag.guide_y = -1;
    if (ImGui::GetIO().KeyAlt)
        return d;
    std::vector<float> xs = { 0.0f, cw * 0.5f, (float)cw }, ys = { 0.0f, ch * 0.5f, (float)ch };
    for (int L = 1; L < v->doc.str.layer_count; L++) {
        ImVec2 q[4];
        if (L == g_drag.layer || !layer_visible(v, L) || !row_quad(v, L, q))
            continue;
        ImVec2 a = bbox_min(q), b = bbox_max(q);
        xs.insert(xs.end(), { a.x, (a.x + b.x) * 0.5f, b.x });
        ys.insert(ys.end(), { a.y, (a.y + b.y) * 0.5f, b.y });
    }
    const float reach = 6.0f / zoom;
    float bx[3] = { g_drag.box0[0].x + d.x, (g_drag.box0[0].x + g_drag.box0[1].x) * 0.5f + d.x, g_drag.box0[1].x + d.x };
    float by[3] = { g_drag.box0[0].y + d.y, (g_drag.box0[0].y + g_drag.box0[1].y) * 0.5f + d.y, g_drag.box0[1].y + d.y };
    float best = reach, fix = 0;
    for (float c : xs) for (float e : bx)
        if (std::fabs(c - e) < best) { best = std::fabs(c - e); fix = c - e; g_drag.guide_x = c; }
    d.x += fix;
    best = reach; fix = 0;
    for (float c : ys) for (float e : by)
        if (std::fabs(c - e) < best) { best = std::fabs(c - e); fix = c - e; g_drag.guide_y = c; }
    d.y += fix;
    return d;
}

void apply_drag(ClipView *v, ImVec2 mc, float zoom, int cw, int ch)
{
    const bool fine = ImGui::GetIO().KeyCtrl;
    for (auto &o : g_drag.orig) {
        ez2_str_key *k = pose_by_frame(v, g_drag.layer, o.first);
        if (!k)
            continue;
        const ez2_str_key &k0 = o.second;
        if (g_drag.mode == Drag::Move) {
            ImVec2 d(mc.x - g_drag.start.x, mc.y - g_drag.start.y);
            if (!fine)
                d = ImVec2(std::round(d.x), std::round(d.y));
            d = snap(v, d, zoom, cw, ch);
            k->pos[0] = k0.pos[0] + d.x;
            k->pos[1] = k0.pos[1] + d.y;
        } else if (g_drag.mode == Drag::Scale) {
            float s = std::hypot(mc.x - g_drag.pivot.x, mc.y - g_drag.pivot.y) / g_drag.d0;
            float cx = (k0.quad[0] + k0.quad[1] + k0.quad[2] + k0.quad[3]) * 0.25f;
            float cy = (k0.quad[4] + k0.quad[5] + k0.quad[6] + k0.quad[7]) * 0.25f;
            for (int i = 0; i < 4; i++) {
                float x = cx + (k0.quad[i] - cx) * s, y = cy + (k0.quad[4 + i] - cy) * s;
                k->quad[i] = fine ? x : std::round(x);
                k->quad[4 + i] = fine ? y : std::round(y);
            }
        } else if (g_drag.mode == Drag::Rotate) {
            float a = std::atan2(mc.y - g_drag.pivot.y, mc.x - g_drag.pivot.x) - g_drag.a0;
            float r = k0.rotation + a * 1024.0f / (2.0f * 3.14159265f);
            r = ImGui::GetIO().KeyShift ? std::round(r / 32.0f) * 32.0f : std::round(r);
            k->rotation = r;
        }
    }
    value_changed(v);
}

} // namespace

void panel_preview()
{
    Editor &ed = editor();

    if (editor().select >= 0)
        ImGui::SetNextWindowFocus();         /* a document opened: its picture comes forward */
    if (!ImGui::Begin("Preview")) {
        ImGui::End();
        return;
    }
    tabs();
    ClipView *v = ed.current();
    if (!v) {
        ImGui::TextDisabled("no clip open - File > Open clip..., or name one on the command line");
        ImGui::End();
        return;
    }
    if (v->is_scene) {
        scene_preview(v);
        ImGui::End();
        return;
    }

    /* ---- the toolbar ---- */
    int cw = 640, ch = 480;
    ezGetCanvas(&cw, &ch);
    if (ImGui::Button("Fit"))
        v->fit = true;
    ImGui::SameLine();
    if (ImGui::Button("1:1")) {
        v->fit = false;
        v->zoom = 1.0f;
        v->pan = ImVec2(0, 0);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    float pct = v->zoom * 100.0f;
    if (ImGui::SliderFloat("##zoom", &pct, 25.0f, 800.0f, "%.0f%%", ImGuiSliderFlags_Logarithmic)) {
        v->zoom = pct / 100.0f;
        v->fit = false;
    }
    ImGui::SameLine();
    ImGui::Checkbox("1:1 pixels", &v->pixels);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("draw the canvas at %dx%d and scale the picture;\n"
                          "off, it is drawn at the size shown, as the game draws into a window",
                          cw, ch);
    if (v->pixels) {
        ImGui::SameLine();
        ImGui::Checkbox("linear", &v->linear);
    }
    ImGui::SameLine();
    ImGui::Checkbox("boxes", &v->boxes);
    ImGui::SameLine();
    ImGui::Checkbox("onion", &v->onion);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("paused: the frames before (red) and after (blue), faintly");

    /* ---- the canvas ---- */
    ImGui::BeginChild("##canvas", ImVec2(0, 0), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 region = ImGui::GetContentRegionAvail(), origin = ImGui::GetCursorScreenPos();
    if (region.x < 8 || region.y < 8) {
        ImGui::EndChild();
        ImGui::End();
        return;
    }
    if (v->fit) {
        v->zoom = std::fmin(region.x / cw, region.y / ch);
        v->pan = ImVec2(0, 0);
    }
    ImVec2 size(cw * v->zoom, ch * v->zoom);
    ImVec2 p0(std::floor(origin.x + (region.x - size.x) * 0.5f + v->pan.x),
              std::floor(origin.y + (region.y - size.y) * 0.5f + v->pan.y));
    ImVec2 p1(p0.x + size.x, p0.y + size.y);
    v->canvas_p0 = p0;
    v->canvas_zoom = v->zoom;

    /* the target at the size shown (in framebuffer pixels), or at canvas size */
    ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    int tw = v->pixels ? cw : (int)std::lround(size.x * fb.x);
    int th = v->pixels ? ch : (int)std::lround(size.y * fb.y);
    if (tw > 4096) { th = th * 4096 / tw; tw = 4096; }
    if (th > 4096) { tw = tw * 4096 / th; th = 4096; }
    if (tw < 16) tw = 16;
    if (th < 12) th = 12;
    ez2_bga_clip *clip = draw_clip(v);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool down = ezCanvasTargetTopDown() != 0;
    ImVec2 uv0 = down ? ImVec2(0, 0) : ImVec2(0, 1), uv1 = down ? ImVec2(1, 1) : ImVec2(1, 0);
    auto show = [&](EzCanvasTarget *t, ImU32 tint) {
        dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)ezCanvasTargetGL(t)), p0, p1, uv0, uv1, tint);
    };
    /* the onion first (the player is left at the frame shown by the draw after) */
    bool onion = v->onion && !v->playing;
    if (onion) {
        for (int i = 0; i < 2; i++) {
            if (!v->onion_t[i])
                v->onion_t[i] = ezCanvasTargetNew();
            int f = v->frame + (i ? 1 : -1);
            if (f >= 0 && ezCanvasTargetBegin(v->onion_t[i], tw, th)) {
                ez2_bga_clip_draw(clip, f);
                ezCanvasTargetEnd();
            }
        }
    }
    ezCanvasTargetFilter(v->target, v->pixels && v->linear);
    if (ezCanvasTargetBegin(v->target, tw, th)) {
        ez2_bga_clip_draw(clip, v->frame);
        ezCanvasTargetEnd();
    }
    show(v->target, IM_COL32_WHITE);
    if (onion) {
        if (v->frame > 0)
            show(v->onion_t[0], IM_COL32(255, 110, 110, 70));
        show(v->onion_t[1], IM_COL32(110, 160, 255, 70));
    }
    dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(90, 90, 90, 255));

    /* ---- the boxes and the selected layer's handles ---- */
    auto to_screen = [&](ImVec2 c) { return ImVec2(p0.x + c.x * v->zoom, p0.y + c.y * v->zoom); };
    ImVec2 mouse = ImGui::GetIO().MousePos;
    ImVec2 mc((mouse.x - p0.x) / v->zoom, (mouse.y - p0.y) / v->zoom);
    int hovered = -1;
    int handle = -1;                    /* 0..3 a corner, 4 the rotation */
    ImVec2 selq[4];
    bool have_sel = v->layer > 0 && layer_visible(v, v->layer) && row_quad(v, v->layer, selq);
    ImVec2 rot_at;
    if (have_sel) {
        ez2_str_key rk;
        int tw2, th2;
        ez2_bga_clip_row(v->doc.clip, v->frame, v->layer, &rk, &tw2, &th2);
        ImVec2 top = bbox_min(selq);
        rot_at = ImVec2(rk.pos[0], top.y - 28.0f / v->zoom);
        for (int i = 0; i < 4; i++)
            if (std::fabs(to_screen(selq[i]).x - mouse.x) <= 5 && std::fabs(to_screen(selq[i]).y - mouse.y) <= 5)
                handle = i;
        ImVec2 rs = to_screen(rot_at);
        if (std::hypot(rs.x - mouse.x, rs.y - mouse.y) <= 7)
            handle = 4;
    }
    if (v->boxes) {
        /* row 0 is the clear colour, not a sprite (scene/bga.c) */
        for (int L = v->doc.str.layer_count - 1; L >= 1; L--) {
            ImVec2 q[4];
            if (!layer_visible(v, L) || !row_quad(v, L, q))
                continue;
            if (hovered < 0 && ImGui::IsWindowHovered() && in_quad(q, mc))
                hovered = L;
            ImVec2 sq[4] = { to_screen(q[0]), to_screen(q[1]), to_screen(q[2]), to_screen(q[3]) };
            ImU32 col = L == v->layer ? IM_COL32(255, 220, 60, 255)
                      : L == hovered ? IM_COL32(120, 200, 255, 220)
                                     : IM_COL32(255, 255, 255, 60);
            /* the corners are in strip order (ax,bx,cx,dx): outline a-b-d-c */
            dl->AddQuad(sq[0], sq[1], sq[3], sq[2], col, L == v->layer ? 2.0f : 1.0f);
        }
    }
    if (have_sel) {
        for (int i = 0; i < 4; i++) {
            ImVec2 c = to_screen(selq[i]);
            dl->AddRectFilled(ImVec2(c.x - 4, c.y - 4), ImVec2(c.x + 4, c.y + 4),
                              handle == i ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 220, 60, 255));
        }
        ImVec2 rs = to_screen(rot_at), top = to_screen(bbox_min(selq));
        dl->AddLine(ImVec2(rs.x, rs.y + 6), ImVec2(rs.x, top.y), IM_COL32(255, 220, 60, 160));
        dl->AddCircle(rs, 6, handle == 4 ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 220, 60, 255), 0, 2.0f);
    }
    if (g_drag.mode == Drag::Move) {
        if (g_drag.guide_x >= 0)
            dl->AddLine(to_screen(ImVec2(g_drag.guide_x, 0)), to_screen(ImVec2(g_drag.guide_x, (float)ch)),
                        IM_COL32(255, 80, 200, 200));
        if (g_drag.guide_y >= 0)
            dl->AddLine(to_screen(ImVec2(0, g_drag.guide_y)), to_screen(ImVec2((float)cw, g_drag.guide_y)),
                        IM_COL32(255, 80, 200, 200));
    }

    /* ---- the mouse: press on a sprite and drag moves its key (Shift: every
     * key of the layer; Ctrl: no rounding), a corner scales it, the circle
     * turns it (Shift: in 32s); the wheel on the selected sprite turns it by
     * 16; Ctrl+wheel zooms about the pointer; the middle button pans ---- */
    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##canvasbtn", region, ImGuiButtonFlags_MouseButtonLeft |
                                                  ImGuiButtonFlags_MouseButtonMiddle);
    ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsItemHovered()) {
        if (hovered > 0 && g_drag.mode == Drag::None)
            ImGui::SetTooltip("layer %d", hovered);
        if (io.MouseWheel != 0.0f && io.KeyCtrl) {
            float z0 = v->zoom, z1 = std::fmax(0.25f, std::fmin(8.0f, z0 * std::pow(1.15f, io.MouseWheel)));
            /* the canvas point under the pointer stays under it: solve the
             * centred placement above for the pan that puts it there */
            ImVec2 c((mouse.x - p0.x) / z0, (mouse.y - p0.y) / z0);
            v->pan.x = mouse.x - c.x * z1 - origin.x - (region.x - cw * z1) * 0.5f;
            v->pan.y = mouse.y - c.y * z1 - origin.y - (region.y - ch * z1) * 0.5f;
            v->fit = false;
            v->zoom = z1;
        } else if (io.MouseWheel != 0.0f && have_sel && in_quad(selq, mc) && g_drag.mode == Drag::None) {
            int p = target_pose(v, v->layer);
            if (p >= 0) {
                value_begin(v, v->layer, p, "turn");
                v->doc.str.layers[v->layer].keys[p].rotation += io.MouseWheel > 0 ? -16.0f : 16.0f;
                value_changed(v);
                value_end(v);
            }
        }
    }
    if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        v->playing = false;
        if (handle >= 0) {
            begin_drag(v, handle == 4 ? Drag::Rotate : Drag::Scale, v->layer, mc, selq, io.KeyShift);
        } else if (hovered > 0) {
            if (hovered != v->layer)
                v->key_frame = -1;
            v->layer = hovered;
            ImVec2 q[4];
            if (row_quad(v, hovered, q))
                begin_drag(v, Drag::Move, hovered, mc, q, io.KeyShift);
        } else {
            v->layer = -1;
            v->key_frame = -1;
        }
    }
    if (g_drag.mode != Drag::None) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f))
                apply_drag(v, mc, v->zoom, cw, ch);
        } else {
            g_drag.mode = Drag::None;
            value_end(v);
        }
    }
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        v->pan.x += io.MouseDelta.x;
        v->pan.y += io.MouseDelta.y;
        v->fit = false;
    }
    ImGui::EndChild();

    /* ---- the arrows nudge the selected sprite by 1 (Shift: 10) while the
     * preview has the focus - they step frames everywhere else ---- */
    if (v->layer > 0 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !io.WantTextInput) {
        static const struct { ImGuiKey key; float dx, dy; } arrows[] = {
            { ImGuiKey_LeftArrow, -1, 0 }, { ImGuiKey_RightArrow, 1, 0 },
            { ImGuiKey_UpArrow, 0, -1 },   { ImGuiKey_DownArrow, 0, 1 },
        };
        for (const auto &a : arrows) {
            bool hit = ImGui::Shortcut(a.key, ImGuiInputFlags_Repeat) ||
                       ImGui::Shortcut(ImGuiMod_Shift | a.key, ImGuiInputFlags_Repeat);
            if (!hit)
                continue;
            int p = target_pose(v, v->layer);
            if (p < 0)
                continue;
            float step = io.KeyShift ? 10.0f : 1.0f;
            value_begin(v, v->layer, p, "nudge");
            v->doc.str.layers[v->layer].keys[p].pos[0] += a.dx * step;
            v->doc.str.layers[v->layer].keys[p].pos[1] += a.dy * step;
            value_changed(v);
            value_end(v);
        }
    }
    ImGui::End();
}
