/* ez2edit --script FILE: the editor driven by a list of actions, headless
 * (EZ2EDIT-ROADMAP.md steps 2 and 9).
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../../../LICENSE.
 *
 * The actions go in as REAL INPUT - ImGui's own event queue, the way the
 * SDL backend feeds it - so a script exercises exactly the code a hand on
 * the mouse does: the hit tests, the drags, the brackets that make an edit
 * one undo step. One action a frame (a press and its release are a frame
 * apart, as they are for a person).
 *
 *   # a comment
 *   frames N                  let N frames pass
 *   move X Y                  the pointer to window pixels X, Y
 *   canvas X Y                ...to canvas pixel X, Y of the Preview
 *   key L F                   ...to layer L's key at frame F on the Timeline
 *   row L F                   ...to layer L's row at frame F (no key needed)
 *   label L                   ...to layer L's label
 *   eye L / solo L            ...to its show / solo toggle
 *   press / release           the left button
 *   click                     press, then release
 *   dclick                    a double click
 *   wheel N                   the wheel, N notches
 *   type KEYS                 a key with modifiers: ctrl+z, shift+left, delete ...
 *   hold MODS / free          modifiers held across the actions between them
 *   open PATH                 open a clip
 *   frame F                   seek
 *   select L                  select layer L (no key)
 *   tlzoom PX                 the timeline at PX pixels a frame (a tick)
 *   drop FILE CX CY           a picture dropped at canvas pixel CX, CY: added
 *   flipbook FILE FILE...     several dropped at once, at the canvas centre
 *   replace FILE FIT          ...replacing the texture the key draws
 *                             (FIT: stretch, contain, cover)
 *   text STRING               characters typed (the rest of the line)
 *   spot NAME                 the pointer to a thing the Tree panel drew:
 *                             row:NAME (a row by its label), tree-search,
 *                             tree-reset, tree-reset-confirm, tree-export
 *   pick FILE...              answer the file dialog a button opened
 *   screen NAME               the composer on a screen
 *   waitshot                  wait (real time) until its shot is taken
 *   sleep MS                  let MS milliseconds of real time pass
 *   screenbox SECTION         the pointer to the centre of that role's box
 *   screendrag DX DY          ...to that point moved by DX, DY picture pixels
 *   textplate REL             the Text panel on a plate
 *   window NAME               a docked panel brought forward (its tab clicked)
 *   livehash                  remember the live frame's pixels (a hash)
 *   livewait N                let the live screen play N frames (real time)
 *   shot FILE                 the window as a BMP
 *   expect WHAT ...           a check - see run_expect; a failure prints FAIL
 *   needs root                the script plays the game's own screens: with
 *                             no game root and EZ2_SKIP_IF_ABSENT it is
 *                             skipped (exit 77), not failed
 *
 * `@THEME@` in a line is the theme being edited, `@SRC@` the script's folder.
 *
 * At the end: "script: N checks, M failed", and the exit status is M != 0.
 */
#include "editor.h"

#include "../core/themes.h"
#include "../core/tween.h"
#include "../../../scene/bga.h"

#include <SDL3/SDL.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace {

std::vector<std::string> g_lines;
size_t g_at = 0;
int    g_wait = 0;
int    g_checks = 0, g_failed = 0;
bool   g_done = false;
int    g_release_next = 0;            /* 1: release the button next frame; 2: then click again */
ImGuiKey g_key_up = ImGuiKey_None;     /* a key to let go of next frame */
int    g_mods_up = 0;
int    g_held_mods = 0;
std::string g_shot;                    /* a shot to take once this frame is drawn */
std::string g_src_dir = ".";           /* the script's own folder: @SRC@ */
unsigned long long g_kept_hash = 0;    /* livehash */
std::string g_focus_window;            /* `window`: focused inside the next frame */
extern "C" int g_screen_relays;        /* tools/ez2play/screens.c */

unsigned long long live_hash()
{
    int w = 0, h = 0;
    unsigned char *px = ezCanvasTargetPixels(live_target(), &w, &h);
    unsigned long long x = 1469598103934665603ull;
    if (!px)
        return 0;
    for (size_t i = 0; i < (size_t)w * h * 4; i++) {
        x ^= px[i];
        x *= 1099511628211ull;
    }
    free(px);
    return x;
}

ImGuiKey key_named(const std::string &n)
{
    static const struct { const char *name; ImGuiKey key; } keys[] = {
        { "left", ImGuiKey_LeftArrow }, { "right", ImGuiKey_RightArrow }, { "up", ImGuiKey_UpArrow },
        { "down", ImGuiKey_DownArrow }, { "delete", ImGuiKey_Delete }, { "space", ImGuiKey_Space },
        { "home", ImGuiKey_Home }, { "end", ImGuiKey_End }, { "enter", ImGuiKey_Enter },
        { "escape", ImGuiKey_Escape }, { "tab", ImGuiKey_Tab },
    };
    for (auto &k : keys)
        if (n == k.name)
            return k.key;
    if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z')
        return (ImGuiKey)(ImGuiKey_A + (n[0] - 'a'));
    if (n.size() == 1 && n[0] >= '0' && n[0] <= '9')
        return (ImGuiKey)(ImGuiKey_0 + (n[0] - '0'));
    return ImGuiKey_None;
}

int mods_named(const std::string &spec, std::string *rest)
{
    int m = 0;
    std::string s = spec;
    size_t p;
    while ((p = s.find('+')) != std::string::npos) {
        std::string mod = s.substr(0, p);
        if (mod == "ctrl") m |= ImGuiMod_Ctrl;
        else if (mod == "shift") m |= ImGuiMod_Shift;
        else if (mod == "alt") m |= ImGuiMod_Alt;
        s = s.substr(p + 1);
    }
    if (rest)
        *rest = s;
    return m;
}

void set_mods(int m, bool down)
{
    ImGuiIO &io = ImGui::GetIO();
    if (m & ImGuiMod_Ctrl)  io.AddKeyEvent(ImGuiMod_Ctrl, down);
    if (m & ImGuiMod_Shift) io.AddKeyEvent(ImGuiMod_Shift, down);
    if (m & ImGuiMod_Alt)   io.AddKeyEvent(ImGuiMod_Alt, down);
}

void check(bool ok, size_t line, const std::string &what)
{
    g_checks++;
    if (!ok) {
        g_failed++;
        printf("FAIL: script line %zu: %s\n", line + 1, what.c_str());
    } else {
        printf("ok:   %s\n", what.c_str());
    }
}

/* expect ...
 *   layers N                  the clip has N layers
 *   poses L N                 layer L has N poses
 *   pose L F                  layer L has a pose at frame F
 *   nopose L F                ...and not
 *   pos L F X Y               that pose is at X, Y (to a hundredth)
 *   quad L F I X Y            its corner I is at X, Y
 *   rotation L F R
 *   color L F R G B A
 *   kind L F none|hold|linear|custom
 *   undo N                    N commands can be undone
 *   dirty 0|1
 *   frame F                   the playhead
 *   layer L                   the selected layer
 *   file-exists PATH
 *   saved PATH                PATH reads back as the document
 *   textures L N              layer L names N textures
 *   anim L F TYPE SPEED       the delta of layer L's pose at F cycles cells so
 *   canvas-pixel X Y R G B    the frame shown, drawn by the port, has that
 *                             colour at canvas pixel X, Y (within 12)
 * and for a scene:
 *   events N                  N records
 *   event-at S T TYPE [NAME]  a record in section S at tick T (TYPE: stop,
 *                             clip, loop, flag, cloth)
 *   section-count S N         section S holds N records
 *   selected-event I / selected-section S
 *   selected-in-force         the selected record is the one its section
 *                             plays at the frame shown
 *   docs N                    N documents are open
 * and for the game tree (no document needed):
 *   tree-selected N           the selection covers N game files
 *   tree-found N              the search found at least N
 *   tree-badge PATH 0|1       the row of game path PATH has the theme badge
 *   tree-copies PATH N        the theme holds N files standing for PATH
 *   tree-thumbs N             at least N thumbnails are made
 *   file-exists PATH / file-absent PATH
 *   asset-playing 0|1         the Asset panel's sound is playing
 *   asset-frames N            ...its flipbook has N frames
 * and for the screen composer:
 *   screen-boxes N            at least N roles drawn in its shot
 *   screen-selected SECTION
 *   screen-xy SECTION X Y     the role's x / y (the theme's or the manifest's)
 *   screen-xy-near SECTION X Y TOL   ...within TOL - a drag on a picture
 *                             drawn below 1:1 moves in window pixels
 *   screen-theme-key SECTION KEY 0|1   the theme's copy sets KEY for it
 *   screen-theme-has 0|1      the theme has a copy of the manifest
 *   screen-original 0|1       the original (no theme) has been shot
 *   live-frame N              the live session is at frame N
 *   live-running 0|1
 *   live-name NAME            the screen the session was started on
 *   live-hash-same 0|1        its frame's pixels are (not) the ones livehash kept
 *   live-relays N             the screen has re-laid itself from its manifest N times
 * and for step 8:
 *   text-dirty 0|1 / text-theme-has 0|1 / text-differs 0|1   the plate edited,
 *                             restyled by the theme, its preview unlike the port's
 *   theme-editing FOLDER      the theme the editor writes into
 *   theme-playlist A,B,...    settings.ini's Themes (empty: none)
 *   theme-card-version V      the current theme's card says Version = V */
void run_expect(ClipView *v, std::istringstream &in, size_t line)
{
    std::string what;
    in >> what;
    std::ostringstream d;
    d << "expect " << what;
    if (what == "tree-selected") {
        int n; in >> n; d << " " << n << " (is " << tree_selected() << ")";
        check(tree_selected() == n, line, d.str());
        return;
    }
    if (what == "tree-found") {
        int n; in >> n; d << " " << n << " (is " << tree_found() << ")";
        check(tree_found() >= n, line, d.str());
        return;
    }
    if (what == "tree-badge") {
        std::string p; int b; in >> p >> b;
        int is = tree_badge(p.c_str());
        d << " " << p << " " << b << " (is " << is << ")";
        check(is == b, line, d.str());
        return;
    }
    if (what == "tree-copies") {
        std::string p; int n; in >> p >> n;
        int is = tree_copies(p.c_str());
        d << " " << p << " " << n << " (is " << is << ")";
        check(is == n, line, d.str());
        return;
    }
    if (what == "tree-thumbs") {
        int n; in >> n; d << " " << n << " (is " << tree_thumbs() << ")";
        check(tree_thumbs() >= n, line, d.str());
        return;
    }
    if (what == "docs") {
        int n; in >> n; d << " " << n << " (is " << editor().docs.size() << ")";
        check((int)editor().docs.size() == n, line, d.str());
        return;
    }
    if (what == "file-exists" || what == "file-absent") {
        std::string p; in >> p; d << " " << p;
        FILE *f = fopen(p.c_str(), "rb");
        check((f != nullptr) == (what == "file-exists"), line, d.str());
        if (f) fclose(f);
        return;
    }
    if (what == "live-frame") {
        int n; in >> n; d << " " << n << " (is " << live_frame() << ")";
        check(live_frame() == n, line, d.str());
        return;
    }
    if (what == "text-dirty" || what == "text-theme-has" || what == "text-differs") {
        int n; in >> n;
        int is = what == "text-dirty" ? text_dirty() : what == "text-theme-has" ? text_theme_has() : text_differs();
        d << " " << n << " (is " << is << ")";
        check(is == n, line, d.str());
        return;
    }
    if (what == "theme-editing") {
        std::string n; in >> n;
        std::string t = editor().theme, leaf = t.substr(t.find_last_of("/\\") + 1);
        d << " " << n << " (is " << leaf << ")";
        check(leaf == n, line, d.str());
        return;
    }
    if (what == "theme-playlist") {
        std::string n; in >> n;
        char l[64][256];
        int k = ez2_theme_playlist(editor().theme.c_str(), l, 64);
        std::string is;
        for (int i = 0; i < k; i++) is += (i ? "," : "") + std::string(l[i]);
        d << " " << n << " (is " << is << ")";
        check(is == n, line, d.str());
        return;
    }
    if (what == "theme-card-version") {
        std::string n; in >> n;
        ez2_theme_card c;
        ez2_theme_read_card(editor().theme.c_str(), &c);
        d << " " << n << " (is " << c.version << ")";
        check(n == c.version, line, d.str());
        return;
    }
    if (what == "live-relays") {
        int n; in >> n; d << " " << n << " (is " << g_screen_relays << ")";
        check(g_screen_relays == n, line, d.str());
        return;
    }
    if (what == "live-name") {
        std::string n; in >> n; d << " " << n << " (is " << live_name() << ")";
        check(live_name() == n, line, d.str());
        return;
    }
    if (what == "live-running") {
        int n; in >> n; d << " " << n << " (is " << live_running() << ")";
        check((int)live_running() == n, line, d.str());
        return;
    }
    if (what == "live-hash-same") {
        int n; in >> n;
        unsigned long long h = live_hash();
        d << " " << n << " (kept " << std::hex << g_kept_hash << ", now " << h << std::dec << ")";
        check((h == g_kept_hash) == (n != 0) && h != 0, line, d.str());
        return;
    }
    if (what == "screen-boxes") {
        int n; in >> n; d << " " << n << " (is " << screen_boxes() << ")";
        if (screen_error()[0]) d << " - " << screen_error();
        check(screen_boxes() >= n, line, d.str());
        return;
    }
    if (what == "screen-selected") {
        std::string sname; in >> sname; d << " " << sname << " (is " << screen_selected() << ")";
        check(sname == screen_selected(), line, d.str());
        return;
    }
    if (what == "screen-xy") {
        std::string sname; double x, y, ix = 0, iy = 0; in >> sname >> x >> y;
        int has = screen_role_xy(sname.c_str(), &ix, &iy);
        d << " " << sname << " " << x << " " << y << " (is " << (has ? std::to_string((int)ix) + " " + std::to_string((int)iy) : "unset") << ")";
        check(has && ix == x && iy == y, line, d.str());
        return;
    }
    if (what == "screen-xy-near") {
        std::string sname; double x, y, tol, ix = 0, iy = 0; in >> sname >> x >> y >> tol;
        int has = screen_role_xy(sname.c_str(), &ix, &iy);
        d << " " << sname << " " << x << " " << y << " +-" << tol << " (is "
          << (has ? std::to_string((int)ix) + " " + std::to_string((int)iy) : "unset") << ")";
        check(has && std::fabs(ix - x) <= tol && std::fabs(iy - y) <= tol, line, d.str());
        return;
    }
    if (what == "screen-theme-key") {
        std::string sname, k; int b; in >> sname >> k >> b;
        d << " " << sname << " " << k << " " << b;
        check(screen_theme_key(sname.c_str(), k.c_str()) == b, line, d.str());
        return;
    }
    if (what == "screen-theme-has") {
        int b; in >> b; d << " " << b << " (is " << screen_theme_has() << ")";
        check(screen_theme_has() == b, line, d.str());
        return;
    }
    if (what == "screen-original") {
        int b; in >> b; d << " " << b << " (is " << screen_has_original() << ")";
        check(screen_has_original() == b, line, d.str());
        return;
    }
    if (what == "asset-playing") {
        int n; in >> n; d << " " << n << " (is " << assets_playing() << ")";
        check(assets_playing() == n, line, d.str());
        return;
    }
    if (what == "asset-frames") {
        int n; in >> n; d << " " << n << " (is " << assets_run_frames() << ")";
        check(assets_run_frames() == n, line, d.str());
        return;
    }
    if (!v) {
        check(false, line, d.str() + ": no clip open");
        return;
    }
    if (v->is_scene) {
        ez2_scr &sc = v->scn.scr;
        static const char *tn[] = { "?", "stop", "clip", "loop", "flag", "cloth" };
        if (what == "events") {
            int n; in >> n; d << " " << n << " (is " << sc.count << ")";
            check(sc.count == n, line, d.str());
        } else if (what == "event-at") {
            int S, T; std::string type, name; in >> S >> T >> type; in >> name;
            d << " " << S << " " << T << " " << type << " " << name;
            bool ok = false;
            for (int i = 0; i < sc.count; i++) {
                const ez2_scr_event &e = sc.events[i];
                if (e.section == S && (int)e.tick == T && e.type <= 5 && type == tn[e.type] &&
                    (name.empty() || name == e.name))
                    ok = true;
            }
            if (!ok) {
                d << " (section " << S << " holds:";
                for (int i = 0; i < sc.count; i++)
                    if (sc.events[i].section == S)
                        d << " [" << i << ": " << sc.events[i].tick << " " << tn[sc.events[i].type <= 5 ? sc.events[i].type : 0]
                          << " " << sc.events[i].name << "]";
                d << ")";
            }
            check(ok, line, d.str());
        } else if (what == "section-count") {
            int S, n; in >> S >> n; d << " " << S << " " << n << " (is " << sc.section_count[S] << ")";
            check(S >= 0 && S < EZ2_SCR_SECTIONS && sc.section_count[S] == n, line, d.str());
        } else if (what == "selected-event") {
            int i; in >> i; d << " " << i << " (is " << v->event << ")";
            check(v->event == i, line, d.str());
        } else if (what == "selected-section") {
            int S; in >> S;
            int is = v->event >= 0 && v->event < sc.count ? sc.events[v->event].section : -1;
            d << " " << S << " (is " << is << ")";
            check(is == S, line, d.str());
        } else if (what == "selected-in-force") {
            bool ok = v->event >= 0 && v->event < sc.count && (int)sc.events[v->event].tick <= v->frame;
            if (ok)
                for (int i = 0; i < sc.count; i++)
                    if (i != v->event && sc.events[i].section == sc.events[v->event].section &&
                        sc.events[i].tick > sc.events[v->event].tick && (int)sc.events[i].tick <= v->frame)
                        ok = false;
            if (v->event >= 0 && v->event < sc.count)
                d << " (record " << v->event << ", section " << sc.events[v->event].section << " at "
                  << sc.events[v->event].tick << " " << sc.events[v->event].name << ")";
            check(ok, line, d.str());
        } else if (what == "undo") {
            int n; in >> n; d << " " << n << " (is " << v->scn.nundo << ")";
            check(v->scn.nundo == n, line, d.str());
        } else if (what == "dirty") {
            int n; in >> n; d << " " << n;
            check(v->scn.dirty == n, line, d.str());
        } else if (what == "frame") {
            int f; in >> f; d << " " << f << " (is " << v->frame << ")";
            check(v->frame == f, line, d.str());
        } else if (what == "saved") {
            std::string p; in >> p; d << " " << p;
            ez2_doc_scene o;
            char err[600];
            bool ok = ez2_doc_scene_open(&o, "", p.c_str(), err, sizeof err) && ez2_scr_equal(&o.scr, &sc);
            ez2_doc_scene_close(&o);
            check(ok, line, d.str());
        } else {
            check(false, line, d.str() + ": not a scene expectation");
        }
        return;
    }
    ez2_str &s = v->doc.str;
    auto pose = [&](int L, int F) -> ez2_str_key * {
        if (L < 0 || L >= s.layer_count) return nullptr;
        int p = ez2_tween_pose_at(&s.layers[L], F);
        return p >= 0 ? &s.layers[L].keys[p] : nullptr;
    };
    auto near = [](double a, double b) { return std::fabs(a - b) < 0.005; };
    if (what == "layers") {
        int n; in >> n; d << " " << n << " (is " << s.layer_count << ")";
        check(s.layer_count == n, line, d.str());
    } else if (what == "poses") {
        int L, n; in >> L >> n;
        int have = L >= 0 && L < s.layer_count ? ez2_tween_pose_count(&s.layers[L]) : -1;
        d << " " << L << " " << n << " (is " << have << ")";
        check(have == n, line, d.str());
    } else if (what == "pose" || what == "nopose") {
        int L, F; in >> L >> F; d << " " << L << " " << F;
        check((pose(L, F) != nullptr) == (what == "pose"), line, d.str());
    } else if (what == "pos") {
        int L, F; double x, y; in >> L >> F >> x >> y;
        ez2_str_key *k = pose(L, F);
        d << " " << L << " " << F << " " << x << " " << y;
        if (k) d << " (is " << k->pos[0] << " " << k->pos[1] << ")";
        check(k && near(k->pos[0], x) && near(k->pos[1], y), line, d.str());
    } else if (what == "quad") {
        int L, F, i; double x, y; in >> L >> F >> i >> x >> y;
        ez2_str_key *k = pose(L, F);
        d << " " << L << " " << F << " " << i << " " << x << " " << y;
        if (k) d << " (is " << k->quad[i] << " " << k->quad[4 + i] << ")";
        check(k && i >= 0 && i < 4 && near(k->quad[i], x) && near(k->quad[4 + i], y), line, d.str());
    } else if (what == "rotation") {
        int L, F; double r; in >> L >> F >> r;
        ez2_str_key *k = pose(L, F);
        d << " " << L << " " << F << " " << r;
        if (k) d << " (is " << k->rotation << ")";
        check(k && near(k->rotation, r), line, d.str());
    } else if (what == "color") {
        int L, F; double c[4]; in >> L >> F >> c[0] >> c[1] >> c[2] >> c[3];
        ez2_str_key *k = pose(L, F);
        d << " " << L << " " << F;
        check(k && near(k->color[0], c[0]) && near(k->color[1], c[1]) && near(k->color[2], c[2]) &&
              near(k->color[3], c[3]), line, d.str());
    } else if (what == "kind") {
        int L, F; std::string kn; in >> L >> F >> kn;
        static const char *names[] = { "none", "hold", "linear", "custom" };
        int p = L >= 0 && L < s.layer_count ? ez2_tween_pose_at(&s.layers[L], F) : -1;
        int k = p >= 0 ? (int)ez2_tween_kind_of(&s.layers[L], p) : -1;
        d << " " << L << " " << F << " " << kn << " (is " << (k >= 0 ? names[k] : "no pose") << ")";
        check(k >= 0 && kn == names[k], line, d.str());
    } else if (what == "undo") {
        int n; in >> n; d << " " << n << " (is " << v->doc.cmd.nundo << ")";
        check(v->doc.cmd.nundo == n, line, d.str());
    } else if (what == "dirty") {
        int n; in >> n; d << " " << n;
        check(v->doc.dirty == n, line, d.str());
    } else if (what == "frame") {
        int f; in >> f; d << " " << f << " (is " << v->frame << ")";
        check(v->frame == f, line, d.str());
    } else if (what == "layer") {
        int L; in >> L; d << " " << L << " (is " << v->layer << ")";
        check(v->layer == L, line, d.str());
    } else if (what == "textures") {
        int L, n; in >> L >> n;
        int have = L >= 0 && L < s.layer_count ? s.layers[L].texture_count : -1;
        d << " " << L << " " << n << " (is " << have << ")";
        check(have == n, line, d.str());
    } else if (what == "anim") {
        int L, F, type; double speed; in >> L >> F >> type >> speed;
        int p = L >= 0 && L < s.layer_count ? ez2_tween_pose_at(&s.layers[L], F) : -1;
        int di = p >= 0 ? ez2_tween_delta_of(&s.layers[L], p) : -1;
        d << " " << L << " " << F << " " << type << " " << speed;
        check(di >= 0 && s.layers[L].keys[di].anim_type == type &&
              near(s.layers[L].keys[di].anim_delta, speed), line, d.str());
    } else if (what == "canvas-pixel") {
        int x, y, r, g, b; in >> x >> y >> r >> g >> b;
        d << " " << x << " " << y << " " << r << " " << g << " " << b;
        /* the frame drawn by the port into a canvas of its own, read back */
        EzCanvasTarget *t = ezCanvasTargetNew();
        int cw = 640, ch = 480;
        ezGetCanvas(&cw, &ch);
        bool ok = false;
        std::string tmp = "ez2edit_pixel.bmp";
        if (ezCanvasTargetBegin(t, cw, ch)) {
            ez2_bga_clip_draw(draw_clip(v), v->frame);
            ok = ezScreenShot(tmp.c_str()) != 0;
            ezCanvasTargetEnd();
        }
        ezCanvasTargetFree(t);
        SDL_Surface *bmp = ok ? SDL_LoadBMP(tmp.c_str()) : nullptr;
        remove(tmp.c_str());
        if (bmp) {
            Uint8 pr = 0, pg = 0, pb = 0, pa = 0;
            SDL_ReadSurfacePixel(bmp, x, y, &pr, &pg, &pb, &pa);
            SDL_DestroySurface(bmp);
            d << " (is " << (int)pr << " " << (int)pg << " " << (int)pb << ")";
            ok = std::abs(pr - r) <= 12 && std::abs(pg - g) <= 12 && std::abs(pb - b) <= 12;
        }
        check(ok, line, d.str());
    } else if (what == "saved") {
        std::string p; in >> p; d << " " << p;
        ez2_doc_clip o;
        char err[512];
        bool ok = ez2_doc_clip_open(&o, "", p.c_str(), err, sizeof err) && ez2_str_equal(&o.str, &s);
        ez2_doc_clip_close(&o);
        check(ok, line, d.str());
    } else {
        check(false, line, d.str() + ": unknown expectation");
    }
}

} // namespace

bool script_load(const char *path)
{
    std::string p = path;
    size_t cut = p.find_last_of("/\\");
    g_src_dir = cut == std::string::npos ? std::string(".") : p.substr(0, cut);
    std::ifstream f(path);
    if (!f)
        return false;
    std::string l;
    while (std::getline(f, l))
        g_lines.push_back(l);
    return true;
}

bool script_active() { return !g_lines.empty() && !g_done; }

bool script_needs_root()
{
    for (const std::string &l : g_lines) {
        std::istringstream in(l);
        std::string a, b;
        in >> a >> b;
        if (a == "needs" && b == "root")
            return true;
    }
    return false;
}

void script_in_frame()
{
    if (!g_focus_window.empty()) {
        ImGui::SetWindowFocus(g_focus_window.c_str());
        g_focus_window.clear();
    }
}

void script_after_render()
{
    if (g_shot.empty())
        return;
    printf("ez2edit: shot %s %s\n", g_shot.c_str(), ezScreenShot(g_shot.c_str()) ? "written" : "FAILED");
    g_shot.clear();
}
bool script_done() { return g_done; }
int  script_failed() { return g_failed; }

/* Before ImGui::NewFrame: the next action's input into ImGui's queue. */
void script_frame()
{
    if (g_lines.empty() || g_done)
        return;
    ImGuiIO &io = ImGui::GetIO();
    ClipView *v = editor().current();

    if (g_key_up != ImGuiKey_None) {
        io.AddKeyEvent(g_key_up, false);
        set_mods(g_mods_up & ~g_held_mods, false);
        g_key_up = ImGuiKey_None;
        return;
    }
    if (g_release_next) {
        io.AddMouseButtonEvent(0, false);
        g_release_next = 0;
        return;
    }
    if (g_wait > 0) {
        g_wait--;
        return;
    }
    while (g_at < g_lines.size()) {
        size_t line = g_at++;
        std::string text = g_lines[line];
        for (size_t at; (at = text.find("@THEME@")) != std::string::npos;)
            text.replace(at, 7, editor().theme);
        for (size_t at; (at = text.find("@SRC@")) != std::string::npos;)
            text.replace(at, 5, g_src_dir);
        std::istringstream in(text);
        std::string cmd;
        if (!(in >> cmd) || cmd[0] == '#')
            continue;
        if (cmd == "frames") {
            in >> g_wait;
            if (g_wait > 0) g_wait--;
        } else if (cmd == "move") {
            float x, y; in >> x >> y;
            io.AddMousePosEvent(x, y);
        } else if (cmd == "canvas" && v) {
            float x, y; in >> x >> y;
            io.AddMousePosEvent(v->canvas_p0.x + x * v->canvas_zoom, v->canvas_p0.y + y * v->canvas_zoom);
        } else if ((cmd == "key" || cmd == "row") && v) {
            int L, F; in >> L >> F;
            io.AddMousePosEvent(v->tl_origin.x + v->tl_label_w + F * v->tl_px,
                                v->tl_origin.y + v->tl_ruler_h + (L + 0.5f) * v->tl_row_h);
        } else if (cmd == "label" && v) {
            int L; in >> L;
            io.AddMousePosEvent(v->tl_origin.x + 30.0f,
                                v->tl_origin.y + v->tl_ruler_h + (L + 0.5f) * v->tl_row_h);
        } else if ((cmd == "eye" || cmd == "solo") && v) {
            int L; in >> L;
            io.AddMousePosEvent(v->tl_origin.x + v->tl_label_w - (cmd == "eye" ? 34.0f : 12.0f),
                                v->tl_origin.y + v->tl_ruler_h + (L + 0.5f) * v->tl_row_h);
        } else if (cmd == "press") {
            io.AddMouseButtonEvent(0, true);
        } else if (cmd == "release") {
            io.AddMouseButtonEvent(0, false);
        } else if (cmd == "click") {
            io.AddMouseButtonEvent(0, true);
            g_release_next = 1;
        } else if (cmd == "dclick") {
            /* two clicks a frame apart, however long the frame takes: ImGui's 0.3 s
             * is of real time, and a busy machine's picture can be longer */
            io.MouseDoubleClickTime = 60.0f;
            io.AddMouseButtonEvent(0, true);
            g_lines.insert(g_lines.begin() + (long)g_at, { "click", "dclick-end" });
            g_release_next = 1;
        } else if (cmd == "dclick-end") {
            io.MouseDoubleClickTime = 0.3f;
        } else if (cmd == "wheel") {
            float n; in >> n;
            io.AddMouseWheelEvent(0.0f, n);
        } else if (cmd == "type") {
            std::string spec, rest; in >> spec;
            int m = mods_named(spec, &rest) | g_held_mods;
            ImGuiKey k = key_named(rest);
            set_mods(m, true);
            io.AddKeyEvent(k, true);
            g_key_up = k;
            g_mods_up = m;
        } else if (cmd == "hold") {
            std::string spec; in >> spec;
            g_held_mods = mods_named(spec + "+", nullptr);
            set_mods(g_held_mods, true);
        } else if (cmd == "free") {
            set_mods(g_held_mods, false);
            g_held_mods = 0;
        } else if (cmd == "open") {
            std::string p; in >> p;
            open_clip(p.c_str());
        } else if (cmd == "frame" && v) {
            int f; in >> f;
            v->playing = false;
            set_frame(v, f);
        } else if (cmd == "tlzoom" && v) {
            in >> v->tl_px;
        } else if (cmd == "select" && v) {
            in >> v->layer;
            v->key_frame = -1;
        } else if (cmd == "drop" && v) {
            std::string f; float x = 320, y = 240;
            in >> f >> x >> y;
            import_now({ f }, 1, 0, true,
                       ImVec2(v->canvas_p0.x + x * v->canvas_zoom, v->canvas_p0.y + y * v->canvas_zoom));
        } else if (cmd == "flipbook" && v) {
            std::vector<std::string> files;
            for (std::string f; in >> f;)
                files.push_back(f);
            import_now(files, 1, 0, false, ImVec2(0, 0));
        } else if (cmd == "replace" && v) {
            std::string f, fit;
            in >> f >> fit;
            import_now({ f }, 2, fit == "contain" ? 1 : fit == "cover" ? 2 : 0, false, ImVec2(0, 0));
        } else if (cmd == "text") {
            std::string t;
            std::getline(in >> std::ws, t);
            io.AddInputCharactersUTF8(t.c_str());
        } else if (cmd == "spot") {
            std::string name;
            std::getline(in >> std::ws, name);
            ImVec2 c;
            if (tree_spot(name, &c)) {
                io.AddMousePosEvent(c.x, c.y);
            } else {
                printf("FAIL: script line %zu: nothing drawn as %s\n", line + 1, name.c_str());
                g_failed++;
            }
        } else if (cmd == "screen") {
            std::string sname; in >> sname;
            screen_open(sname.c_str());
        } else if (cmd == "waitshot") {
            /* real time: the child ez2play takes seconds; two minutes at most */
            static int waited = 0;
            if (screen_busy() && waited++ < 24000) {
                SDL_Delay(5);
                g_at--;
            } else {
                waited = 0;
            }
        } else if (cmd == "livewait") {
            static int target = -1, guard = 0;
            int n = 0;
            in >> n;
            if (target < 0)
                target = live_frame() + n;
            if (live_running() && live_frame() < target && guard++ < 6000) {
                SDL_Delay(16);           /* the screen plays on the editor's clock */
                g_at--;
            } else {
                target = -1;
                guard = 0;
            }
        } else if (cmd == "window") {
            std::string w;
            std::getline(in >> std::ws, w);
            g_focus_window = w;              /* inside the next frame */
        } else if (cmd == "textplate") {
            std::string r; in >> r;
            text_open(r.c_str());
        } else if (cmd == "livehash") {
            g_kept_hash = live_hash();
            printf("ez2edit: live frame %d hashed %llx\n", live_frame(), g_kept_hash);
        } else if (cmd == "sleep") {
            int ms; in >> ms;
            SDL_Delay((Uint32)ms);
        } else if (cmd == "screenbox" || cmd == "screendrag") {
            static float bx = 0, by = 0;
            ImVec2 at;
            if (cmd == "screenbox") {
                std::string sname; in >> sname;
                if (!screen_box_centre(sname.c_str(), &bx, &by)) {
                    printf("FAIL: script line %zu: %s has no box\n", line + 1, sname.c_str());
                    g_failed++;
                    return;
                }
                screen_point(bx, by, &at);
            } else {
                float dx, dy; in >> dx >> dy;
                screen_point(bx + dx, by + dy, &at);
            }
            io.AddMousePosEvent(at.x, at.y);
        } else if (cmd == "pick") {
            std::vector<std::string> files;
            for (std::string f; in >> f;)
                files.push_back(f);
            if (!assets_pick(files)) {
                printf("FAIL: script line %zu: no file dialog is waiting\n", line + 1);
                g_failed++;
            }
        } else if (cmd == "shot") {
            in >> g_shot;                /* taken after the frame is drawn */
        } else if (cmd == "needs") {
            /* read before the first frame (script_needs_root) */
        } else if (cmd == "expect") {
            run_expect(v, in, line);
            continue;                    /* checks take no frame */
        } else {
            printf("FAIL: script line %zu: unknown action %s\n", line + 1, cmd.c_str());
            g_failed++;
        }
        return;
    }
    g_done = true;
    printf("script: %d checks, %d failed\n", g_checks, g_failed);
}
