/* ez2edit's panels and what they share (EZ2EDIT-ROADMAP.md steps 1-2).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * EVERY EDIT GOES THROUGH ui/edits.cpp, which brackets it as a command on
 * the document (core/doc_clip.h: begin, change, end) so it is one undo
 * step and the picture follows it. A panel never changes a key outside
 * such a bracket.
 */
#ifndef EZ2EDIT_UI_EDITOR_H
#define EZ2EDIT_UI_EDITOR_H

#include "imgui.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../core/doc_clip.h"
#include "../core/doc_scene.h"
#include "../core/tween.h"
#include "../../../platform/platform.h"

struct ez2_bga_clip;
struct SDL_Process;

/* A DOCUMENT: a clip (`doc`) or, when is_scene, a scene (`scn`) - one tab
 * each. The transport and the tabs read either through the view_*
 * accessors below; the panels branch to ui/scene.cpp for a scene. */
struct ClipView {
    bool is_scene = false;
    ez2_doc_scene scn{};
    int  event = -1;             /* a scene's selected record */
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
    int   key_frame = -1;        /* the selected pose of `layer`, by frame; -1 = the one in force */
    std::vector<std::pair<int, int>> keys;   /* more selected poses (layer, frame), for group moves */
    float tl_px = 6.0f;          /* timeline pixels per frame */
    bool  follow = true;         /* the timeline keeps the playhead in view */

    /* the preview only - never saved */
    std::vector<char> hidden;    /* per layer */
    int   solo = -1;
    bool  onion = false;         /* paused: the frames before and after, faintly */
    struct ez2_bga_clip *view_clip = nullptr;   /* the clip with hidden layers left out */
    long  view_rev = -1;
    EzCanvasTarget *onion_t[2] = { nullptr, nullptr };

    /* an edit of pose values in progress (a field, or a drag on the picture) */
    bool  value_open = false;
    int   value_layer = -1;
    ez2_tween_edit tedit{};
    long  changes = 0;           /* bumped on every change: the view clip follows */

    /* where the panels put things last frame, for --script (main.cpp) */
    ImVec2 canvas_p0{0, 0};
    float  canvas_zoom = 1.0f;
    ImVec2 tl_origin{0, 0};
    float  tl_label_w = 0, tl_ruler_h = 0, tl_row_h = 0;

    uint64_t draft_at = 0;       /* when the draft was last written */
    bool  draft_offer = false;   /* a draft newer than the file waits to be restored */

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
    std::string theme;           /* the theme Save writes into */
    std::string exe;             /* the game's executable, for ez2play --exe */
    std::string status;
    bool status_err = false;
    int  confirm_close = -1;     /* a dirty document asked to close */
    bool confirm_quit = false;
    bool quit_now = false;
    SDL_Process *launched = nullptr;

    ClipView *current() { return cur >= 0 && cur < (int)docs.size() ? docs[cur].get() : nullptr; }
};

Editor &editor();

inline int view_frames(const ClipView *v) { return v->is_scene ? v->scn.last_tick : v->doc.frames; }
inline int view_fps(const ClipView *v) { return v->is_scene ? 60 : v->doc.fps; }
inline int view_period(const ClipView *v) { return v->is_scene ? v->scn.last_tick + 1 : v->doc.period; }
inline bool view_dirty(const ClipView *v) { return v->is_scene ? v->scn.dirty != 0 : v->doc.dirty != 0; }
inline const char *view_file(const ClipView *v) { return v->is_scene ? v->scn.file : v->doc.file; }
inline const char *view_name(const ClipView *v)
{
    return v->is_scene ? ez2_doc_scene_name(&v->scn) : ez2_doc_clip_name(&v->doc);
}

/* ---- ui/scene.cpp ---- */
void scene_preview(ClipView *v);
void scene_timeline(ClipView *v);
void scene_properties(ClipView *v);
void scene_keys(ClipView *v);            /* undo, redo, delete for a scene */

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

/* ---- ui/edits.cpp ---- */
void say(const std::string &s, bool err = false);
/* the pose an edit of layer L acts on: the selected one, else the one in
 * force at the frame; -1 when the layer has none */
int  target_pose(ClipView *v, int L);
void edit_begin(ClipView *v, const char *label);
void edit_changed(ClipView *v);
void edit_end(ClipView *v);
/* pose values (fields, the picture): the tween bracket (core/tween.h)
 * rides along, so a LINEAR neighbour follows the change */
void value_begin(ClipView *v, int L, int pose, const char *label);
void value_changed(ClipView *v);
void value_end(ClipView *v);
/* once a frame: an edit left open by a field that is no longer active ends */
void edits_frame();
void edit_keys();                /* undo, redo, copy, paste, delete, save */
void save_doc(ClipView *v);
void export_doc(ClipView *v);
bool request_close(int i);       /* false when it waits on the user */
bool request_quit();
void modals();                   /* close / quit confirmations, the draft offer */
/* the clip the preview draws: the document's, or one with hidden layers out */
struct ez2_bga_clip *draw_clip(ClipView *v);
bool layer_visible(ClipView *v, int L);
/* the screens that use this clip, and ez2play launched on one */
std::vector<std::pair<std::string, std::string>> screens_using(ClipView *v);
void launch_screen(const std::string &name);
void stop_launched();

/* ---- ui/textures.cpp: textures and dropped pictures ---- */
void texture_panel(ClipView *v, int L);
/* files dropped (window pixels where) or picked: handled next frame */
void queue_import(const std::vector<std::string> &files, bool have_at, ImVec2 window_at);
/* decision: 0 ask when the layer already draws a texture, 1 add, 2 replace (fit: ez2_fit) */
void import_now(const std::vector<std::string> &files, int decision, int fit, bool have_at, ImVec2 window_at);
void imports_frame();
void import_modal();
void add_picture_dialog();

/* ---- ui/tree.cpp: the game tree (step 5) ---- */
void panel_tree();
void tree_shutdown();
/* the theme's files changed (a save, an export, an import): badges again */
void tree_touch();
void tree_set_trace(const char *jsonl);      /* a recorded run (EZ2_TRACE_SCENES): rebuilt */
/* for --script: where a named thing was drawn last frame ("row:NAME",
 * "tree-search", "tree-reset", "tree-reset-confirm", "tree-export") */
bool tree_spot(const std::string &name, ImVec2 *centre);
int  tree_selected();                         /* the game files the selection covers */
int  tree_found();                            /* the search's hits */
int  tree_badge(const char *game_path);       /* 1 theme, 0 not, -1 no such row */
int  tree_copies(const char *game_path);      /* the theme's files standing for it */
const struct ez2_tree_node *tree_focus();     /* the row last clicked, or 0 */
void spot_item(const char *name);             /* the last item, for --script's `spot` */
int  tree_thumbs();                           /* thumbnails made */

std::vector<std::string> tree_files(const std::vector<std::string> &exts, const std::string &q, int limit);

/* ---- main.cpp: the project ---- */
/* the editor writes into `dir` from now on: refused while a document has
 * unsaved edits; the live session stopped, the documents opened again */
bool project_switch_theme(const std::string &dir, std::string &why);
/* the port's plates loaded again (after a theme text style was saved) */
void project_text_reload();
/* a file dialog - answered by the OS, or by --script's `pick`:
 * kind 0 open, 1 save, 2 folder */
void ask_path(int kind, const char *what, const char *filter_name, const char *pattern,
              const char *default_name, std::function<void(const std::string &)> then);

/* ---- ui/plates.cpp and ui/themes.cpp (step 8) ---- */
void panel_text();
void text_open(const char *game_path);        /* the Text panel on a plate */
int  text_dirty();
void text_touch();                            /* a theme write: the plate read again */
int  text_theme_has();
int  text_differs();
void panel_themes();
void themes_touch();                          /* the theme's files changed: list them again */

/* ---- ui/live.cpp: a game session in-process (step 7b) ---- */
struct LiveDraw { std::string tex, clip; float xy[8]; };
bool live_start(const std::string &name, bool themed);
void live_stop();
bool live_running();
int  live_frame();                            /* frames shown since the start, -1 before */
const std::string &live_name();
EzCanvasTarget *live_target();
const std::vector<LiveDraw> &live_draws();    /* what the last frame drew */
void live_play(double seconds);               /* 60 frames a second of this */
int  live_step(int frames, double budget_ms); /* now, within a budget (0: all) */
void live_press(int channel, int frames);     /* a button held for some frames */
void live_mute(bool muted);
bool live_muted();
void live_shutdown();

/* ---- ui/screen.cpp: the screen composer (step 7a, live in 7b) ---- */
bool screen_animating();                      /* the loop keeps drawing */
void panel_screen();
void screen_open(const char *name);           /* a screen by ez2play name or manifest stem */
void screen_touch();                          /* the theme changed: shots are stale */
bool screen_contains(ImVec2 window_at);
void screen_drop(const std::vector<std::string> &files, ImVec2 window_at);
bool screen_busy();                           /* a shot is being taken, or due */
/* for --script */
bool screen_point(float x, float y, ImVec2 *window_at);   /* a picture pixel, in the window */
int  screen_boxes();
const char *screen_selected();
int  screen_role_xy(const char *section, double *x, double *y);
const char *screen_error();
int  screen_theme_has();
int  screen_theme_key(const char *section, const char *key);
int  screen_has_original();
bool screen_box_centre(const char *section, float *x, float *y);
void screen_shutdown();

/* ---- ui/asset.cpp: the Asset panel (step 6) ---- */
void panel_asset();
void assets_frame();                          /* a file dialog's answer, on the main thread */
bool assets_pick(const std::vector<std::string> &files);   /* --script answers a dialog */
bool assets_contains(ImVec2 window_at);       /* a drop landed on the panel */
void assets_drop(const std::vector<std::string> &files);
void assets_ask_zip_export(const std::vector<std::string> &paths, const std::vector<std::string> &clips);
void assets_ask_import(bool folder);
int  assets_playing();
int  assets_fit();                            /* the fit the Asset panel is set to */
void assets_written(const char *msg, bool ok);
int  assets_run_frames();
void assets_shutdown();

/* ---- ui/script.cpp: ez2edit --script ---- */
bool script_load(const char *path);
bool script_active();
/* the script names `needs root`: it plays the game's own screens */
bool script_needs_root();
bool script_done();
int  script_failed();
void script_frame();              /* before ImGui::NewFrame */
void script_after_render();       /* after the frame is drawn: a pending shot */
void script_in_frame();           /* after ImGui::NewFrame: what needs a frame (window focus) */

/* names, for the panels */
const char *blend_name(int d3dblend);
const char *anim_name(int anim_type);

#endif
