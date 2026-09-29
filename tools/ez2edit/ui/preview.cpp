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
        snprintf(label, sizeof label, "%s##tab%p", ez2_doc_clip_name(&ed.docs[i]->doc),
                 (void *)ed.docs[i].get());
        ImGuiTabItemFlags f = (int)i == ed.select ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem(label, &open, f)) {
            ed.cur = (int)i;
            ImGui::EndTabItem();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", ed.docs[i]->doc.file);
        if (!open)
            close = (int)i;
    }
    ed.select = -1;
    ImGui::EndTabBar();
    if (close >= 0)
        close_doc(close);
}

} // namespace

void panel_preview()
{
    Editor &ed = editor();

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

    /* the target at the size shown (in framebuffer pixels), or at canvas size */
    ImVec2 fb = ImGui::GetIO().DisplayFramebufferScale;
    int tw = v->pixels ? cw : (int)std::lround(size.x * fb.x);
    int th = v->pixels ? ch : (int)std::lround(size.y * fb.y);
    if (tw > 4096) { th = th * 4096 / tw; tw = 4096; }
    if (th > 4096) { tw = tw * 4096 / th; th = 4096; }
    if (tw < 16) tw = 16;
    if (th < 12) th = 12;
    ezCanvasTargetFilter(v->target, v->pixels && v->linear);
    if (ezCanvasTargetBegin(v->target, tw, th)) {
        ez2_bga_clip_draw(v->doc.clip, v->frame);
        ezCanvasTargetEnd();
    }

    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool down = ezCanvasTargetTopDown() != 0;
    dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)ezCanvasTargetGL(v->target)), p0, p1,
                 down ? ImVec2(0, 0) : ImVec2(0, 1), down ? ImVec2(1, 1) : ImVec2(1, 0));
    dl->AddRect(ImVec2(p0.x - 1, p0.y - 1), ImVec2(p1.x + 1, p1.y + 1), IM_COL32(90, 90, 90, 255));

    /* ---- the boxes ---- */
    auto to_screen = [&](ImVec2 c) { return ImVec2(p0.x + c.x * v->zoom, p0.y + c.y * v->zoom); };
    int hovered = -1;
    ImVec2 mouse = ImGui::GetIO().MousePos;
    ImVec2 mc((mouse.x - p0.x) / v->zoom, (mouse.y - p0.y) / v->zoom);
    if (v->boxes) {
        /* row 0 is the clear colour, not a sprite (scene/bga.c) */
        for (int L = v->doc.str.layer_count - 1; L >= 1; L--) {
            ImVec2 q[4];
            if (!row_quad(v, L, q))
                continue;
            if (hovered < 0 && ImGui::IsWindowHovered() && in_quad(q, mc))
                hovered = L;
            ImVec2 s[4] = { to_screen(q[0]), to_screen(q[1]), to_screen(q[2]), to_screen(q[3]) };
            ImU32 col = L == v->layer ? IM_COL32(255, 220, 60, 255)
                      : L == hovered ? IM_COL32(120, 200, 255, 220)
                                     : IM_COL32(255, 255, 255, 60);
            /* the corners are in strip order (ax,bx,cx,dx): outline a-b-d-c */
            dl->AddQuad(s[0], s[1], s[3], s[2], col, L == v->layer ? 2.0f : 1.0f);
        }
    }

    /* ---- the mouse: click selects, Ctrl+wheel zooms about the pointer,
     * the middle button pans ---- */
    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##canvasbtn", region, ImGuiButtonFlags_MouseButtonLeft |
                                                  ImGuiButtonFlags_MouseButtonMiddle);
    if (ImGui::IsItemHovered()) {
        if (hovered > 0)
            ImGui::SetTooltip("layer %d", hovered);
        ImGuiIO &io = ImGui::GetIO();
        if (io.MouseWheel != 0.0f && io.KeyCtrl) {
            float z0 = v->zoom, z1 = std::fmax(0.25f, std::fmin(8.0f, z0 * std::pow(1.15f, io.MouseWheel)));
            /* the canvas point under the pointer stays under it: solve the
             * centred placement above for the pan that puts it there */
            ImVec2 c((mouse.x - p0.x) / z0, (mouse.y - p0.y) / z0);
            v->pan.x = mouse.x - c.x * z1 - origin.x - (region.x - cw * z1) * 0.5f;
            v->pan.y = mouse.y - c.y * z1 - origin.y - (region.y - ch * z1) * 0.5f;
            v->fit = false;
            v->zoom = z1;
        }
    }
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
        v->layer = hovered;
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        ImVec2 d = ImGui::GetIO().MouseDelta;
        v->pan.x += d.x;
        v->pan.y += d.y;
        v->fit = false;
    }
    ImGui::EndChild();
    ImGui::End();
}
