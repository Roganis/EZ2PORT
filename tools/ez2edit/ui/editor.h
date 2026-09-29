/* ez2edit's panels and what they share (EZ2EDIT-ROADMAP.md step 1).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The panels READ the documents and change only view state (the frame
 * shown, zoom, the selected layer). Edits arrive in step 2, as commands on
 * the core's documents, never as panel code touching the struct directly.
 */
#ifndef EZ2EDIT_UI_EDITOR_H
#define EZ2EDIT_UI_EDITOR_H

#include "imgui.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../core/doc_clip.h"
#include "../../../platform/platform.h"

struct ClipView {
    ez2_doc_clip doc{};
    EzCanvasTarget *target = nullptr;

    int  frame = 0;              /* the frame shown */
    bool playing = false;
    bool loop = true;            /* play wraps at the clip's period */
    uint64_t play_t0 = 0;        /* ns when Play was pressed... */
    int  play_f0 = 0;            /* ...and the frame it was pressed on */

    bool  fit = true;            /* the preview fills its panel */
    float zoom = 1.0f;           /* when not fitting: 1 = canvas pixel per screen pixel */
    ImVec2 pan{0, 0};
    bool  pixels = false;        /* draw at canvas size and scale the picture */
    bool  linear = false;        /* ...with linear filtering */
    bool  boxes = true;          /* the layers' drawn quads over the picture */

    int   layer = -1;            /* selected, -1 = none */
    float tl_px = 6.0f;          /* timeline pixels per frame */
    bool  follow = true;         /* the timeline keeps the playhead in view */

    ClipView() = default;
    ClipView(const ClipView &) = delete;
    ClipView &operator=(const ClipView &) = delete;
    ~ClipView();
};

struct Editor {
    std::vector<std::unique_ptr<ClipView>> docs;
    int cur = -1;                /* the document the panels show */
    int select = -1;             /* a tab to bring forward next frame */
    std::string root;            /* the game root documents resolve against */
    std::string status;
    bool status_err = false;

    ClipView *current() { return cur >= 0 && cur < (int)docs.size() ? docs[cur].get() : nullptr; }
};

Editor &editor();

/* Open a clip by game path or file, or bring it forward if already open.
 * Says what happened in editor().status. */
bool open_clip(const char *path);
void close_doc(int i);

/* Advance playback by the display clock (frames are dropped, never
 * queued). True while something is moving, so the loop keeps drawing. */
bool transport_tick();
void transport_keys();
void set_frame(ClipView *v, int f);
void play(ClipView *v, bool on);

void panel_preview();
void panel_timeline();
void panel_properties();
void panel_documents();          /* the open documents, in the Tree panel */

/* names, for the panels */
const char *blend_name(int d3dblend);
const char *anim_name(int anim_type);

#endif
