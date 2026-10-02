# ez2edit - the native theming editor (roadmap, written 2026-09-29)

What to build, in order, to replace the browser editor (`tools/clipedit.py`
and the pages under `tools/editor/`) with ONE standalone program,
`ez2edit`: a Dear ImGui application linked against the port's own engine
and drawing its previews through the port's own GL renderer, in the same
process. Each step says what to change, where, and how to prove it, so it
can be done without the history behind it.

Read first: MODDING.md section 2.7 (what the clip editor does and the
lessons of building it) and section 5 (the owner's rules a theme obeys -
a theme changes ART, LAYOUT, CLIPS and SOUNDS, never timers, flow, rules
or words; JSON is the edit form, the original formats are the runtime
form). EDITOR-ROADMAP.md is the feature inventory this plan has to reach
parity with; its status table stays the record of the browser editor.

## Status (kept current as steps land)

| step | state |
|---|---|
| P. port-side prerequisites (P1-P6) | DONE 2026-09-29 (tests/test_canvastarget.c, test_clipmem.c, test_tween.c, test_abm.c) |
| 0. the shell | DONE 2026-09-29 but the UI font and the Windows shortcut (tests: editor_project, ez2edit_shell) |
| 1. clip viewer | DONE 2026-09-29 (tests: editor_docclip, ez2edit_viewer; the 60 s title-loop run by hand) |
| 2. clip editing, parity with clip.html | DONE 2026-09-29 (tests: editor_edits, ez2edit_step2) |
| 3. textures and drops | DONE 2026-09-30 but SVG (tests: editor_picture, ez2edit_step3) |
| 4. scene mode | DONE 2026-09-30 (tests: editor_scene, ez2edit_step4) |
| 5. the game tree | DONE 2026-09-30 (tests: editor_tree, ez2edit_step5) |
| 6. texture round-trip, flipbooks, movies, sounds | DONE 2026-09-30 (tests: editor_assets, ez2edit_step6) |
| 7a. screen composer (child ez2play) | DONE 2026-09-30 (tests: editor_screens, ez2edit_step7) |
| 7b. screens run inside the editor | DONE 2026-09-30 (tests: editor_fiber, ez2edit_step7b; ez2play's port half re-recorded on every oracle script, old vs new) |
| 8. text plates and themes | DONE 2026-09-30 (tests: editor_plates, editor_themes, ez2edit_step8) |
| 9. retire the browser editor | DONE 2026-09-30 (tests: the goldens, editor_tree's invariants, ez2edit_script_shot) |
| 10. attach to a running game (optional) | not started |

## Why (the owner, 2026-09-29)

The browser editor works, but its shape is the problem, and more patching
does not change the shape:

* **It is a web page, not a tool.** A server to start, a tab to keep, a
  ping to end the server, a desktop entry that opens a browser. The owner
  wants a program.
* **Responsiveness is a round trip.** Every frame and every edit is: the
  page posts the clip's JSON, Python writes a scratch file, a text command
  goes down `ez2bga --serve`'s stdin, the renderer writes a BMP to disk,
  Python reads it and gzips it or turns it into a JPEG, HTTP carries it,
  the browser decodes it into a canvas. MODDING.md 2.7 records the fight
  to make that fast enough: the blob-URL leak, HTTP/1.1 keep-alive, Nagle's
  45 ms, gzip at level 1, a lossy JPEG while playing because the title
  loop's noisy frames did not fit 16.7 ms, a second renderer process so
  thumbnails do not stall the preview. Every one was a real fix and every
  one is a cost that exists only because the picture lives in another
  process. In one process the preview is a GL texture that is already on
  the GPU.
* **The clip model lives twice.** `ez2/strplay.c` defines what a keyframe
  and its delta key mean; `clip.html` re-derives it in JS (`deltaOf`,
  `isTween`, `retween`, `activeKf`). A subtlety one side gets wrong makes
  the editor lie about the game.
* **The UI has no structure.** 559 lines of global-state JS for the clip
  page, a hand-drawn canvas timeline, snapshot undo, and the other pages
  as HTML string constants in Python modules, each with its own
  conventions - which is why Q5 (one header), Q6 (keyboard) and Q7 (batch
  operations) were still open.
* **A field costs four layers**: the C struct, clipjson, the Python
  server, the JS form.

## The shape

* **One executable, `ez2edit`**, built by the port's CMake next to
  `ez2play` and `ez2bga`, on Linux and in the mingw cross build
  (WINDOWS.md). No Python, no browser, no server at run time.
* **Dear ImGui, docking branch**, with its SDL3 and OpenGL3 backends - the
  port's platform is already SDL3 + GL (`platform/gl/gl_platform.c`), so
  ImGui draws in the same window and context as the game's renderer.
  MIT-licensed, GPL-compatible; add it to ATTRIBUTION.md. COMMITTED under
  `third_party/imgui/` at a pinned docking-branch tag, like stb_truetype
  (decision A): the core files plus `backends/imgui_impl_sdl3.*` and
  `backends/imgui_impl_opengl3*`, its LICENSE.txt, and a `VERSION` file
  naming the tag. Nothing is fetched to build the editor.
* **Two languages, one boundary.** The engine stays C. The editor's CORE -
  documents, the command stack, the tween derivation, save and export - is
  C too, in `tools/ez2edit/core/`, so it is testable headless with ctest
  and has no ImGui in it. The PANELS are C++17 in `tools/ez2edit/ui/`,
  because ImGui is C++; they read the core's documents and issue commands,
  nothing else. (cimgui would keep everything C, but it lags the docking
  branch and adds a generated layer; not worth it.)
* **The preview is the game's code.** `ez2_bga_clip_draw_at` into an
  offscreen canvas (P2), shown as an ImGui image, at any zoom, with the
  hit boxes from `ez2_bga_clip_row` drawn over it by ImGui's draw list.
* **Documents, not a page.** Several clips and scenes open at once as
  tabs; double-clicking a clip in a scene opens it in a new tab. Each
  document owns its undo stack and dirty flag.
* **What does NOT carry over**: the scratch theme and scratch files, the
  JPEG/gzip/BMP paths, keep-alive, `/ping` and `--auto-exit`, the second
  thumbnail process, `docSent`, the text protocol of `ez2bga --serve`.

```
tools/ez2edit/
  main.cpp              SDL/GL via ezPlatformInit, ImGui setup, the dock space, the frame loop
  core/                 C: no ImGui
    doc_clip.c/.h       an ez2_str in memory + its bga clip + dirty/path/theme path
    doc_scene.c/.h      an ez2_scr in memory + its bga
    cmd.c/.h            the command stack: apply / revert / merge (a drag is ONE command)
    tween.c/.h          keyframe <-> delta key derivation, moved out of clip.html
    project.c/.h        game root, theme list, config (ez2port.conf, settings.ini Themes=)
    io.c/.h             save (.str.json, 3 backups), export (.str / .scr), drafts
    decode.c/.h         any picture -> RGBA; RGBA -> .abm 24/32 / .dds
    tree.c/.h           the game tree (step 5)
  ui/                   C++: panels only
    preview.cpp  timeline.cpp  layers.cpp  props.cpp  textures.cpp
    scene.cpp  tree.cpp  composer.cpp  text.cpp  themes.cpp  sounds.cpp
    shortcuts.cpp       the one keyboard table (rebindable, saved with the layout)
  tests/                ctest: core only, headless (ezPlatformInit hidden window, as ez2bga does)
```

## P. What the port has to give the editor first

Found by reading the platform and scene APIs against this plan. Each is
small and each has a test.

**P1. An event hook in the platform pump.** `ezPlatformPump` owns
`SDL_PollEvent` (gl_platform.c ~line 630) and treats Escape as quit and
F12 as the inspector. Add `ezPlatformSetEventHook(int (*fn)(const void
*sdl_event, void *ctx), void *ctx)`: the hook sees every event first and
returns 1 to consume it (ImGui wants the keyboard or mouse), 0 to let the
pump handle it as today. Plus `ezPlatformSetQuitKeys(int esc, int f12)` so
the editor's Escape closes a popup rather than the program. The hook is
unset in ez2play, so nothing changes there.
*As built (2026-09-29):* platform.h `EzEventHook`,
`ezPlatformSetEventHook`, `ezPlatformSetQuitKeys`, and
`ezPlatformWindow` / `ezPlatformGLContext` (the `SDL_Window` and
`SDL_GLContext` ImGui's backends init with). The hook sees every event,
including the quit and the window's own; it can consume neither.

**P2. An offscreen canvas.** There is no framebuffer object today; the
game draws its 640x480 canvas straight into the window through the output
rect. Add `EzTexture *ezCanvasTargetBegin(int w, int h)` / `void
ezCanvasTargetEnd(void)`: between them every draw lands in an FBO of
that size with the port's usual canvas transform, anchors and combiners,
and `ezCanvasTargetGL(EzTexture*)` returns the GL name ImGui shows. Reuse
the FBO while the size stays. `ezScreenShot` inside a target reads the
target. Needed for the preview at any zoom, the onion skin (draw the
neighbouring frames into the same target at low alpha), a side-by-side
"game / theme", and thumbnails (step 5).
*Proof:* a ctest that draws a clip frame both ways (window vs target)
and compares the pixels - identical, or the target is not the game.
*As built (2026-09-29):* a target is an object, since the preview and the
thumbnails each keep one - `ezCanvasTargetNew` / `Free`,
`ezCanvasTargetBegin(t, w, h)` / `ezCanvasTargetEnd()`,
`ezCanvasTargetGL(t)`. It works because every draw path already reads
the output rect (`g_out_*`): Begin binds the FBO and sets the rect to the
whole target, End puts the window's rect, clip and framebuffer back (a
window resize during a pass updates the saved rect). The texture is
NEAREST-filtered and made opaque at End. `canvas_target`
(tests/test_canvastarget.c) draws fills, textured quads under two
combiners and three blends, a clip, a line and text into the window and
into a target, at 640x480 and at 1280x960: identical pixel for pixel, and
the window after a pass equals the window before it. The 2x reference is
a window CREATED at that size - SDL's offscreen driver keeps a resized
window's GL surface at the old size.
*Corrected with P3 (2026-09-29):* the first real clip found 4 pixels the
synthetic pass had missed. bg/Complex/b3.str draws a 3-pixel bar from y
231.5 to 234.5 - both edges on pixel centres, where GL's tie rule picks
the rows - and Mesa draws a WINDOW framebuffer internally y-inverted, so
the window and a plain FBO break the tie opposite ways and the bar landed
a row apart. GL cannot be asked which way a driver goes, so ezPlatformInit
measures it (`calibrate_target_flip`: an 8x8 tie-edge probe in the window
and in an FBO both ways round) and a target renders flipped when that is
what matches - a `uYSign` uniform in the one vertex shader, the clip's and
ezFillRect's scissor mirrored, ezScreenShot's rows taken as they are.
`ezCanvasTargetTopDown()` says which way the texture is (1 on Mesa: row 0
is the canvas top, the way an ImGui image wants it). canvas_target now
draws such a bar too, and fails with the calibration disabled.

**P3. A clip from memory.** `ez2_bga_clip_open` and
`ez2_bga_clip_reload_from` take a PATH and parse the file (scene/bga.c
~1329 and ~1518), which is why the browser editor writes a scratch clip
for every edit. Add `ez2_bga_clip_open_str(const ez2_str *s, const char
*game_path)` and `ez2_bga_clip_reload_str(ez2_bga_clip *c, const ez2_str
*s)`: the clip copies the struct and keeps the textures whose cells did
not change (the same `section_adopt_textures` the reload path uses);
`game_path` is what textures resolve against (through the theme list, so
a theme's clip still finds the game's textures beside the original).
The same for scenes: `ez2_bga_open_scr(const ez2_scr *, const char
*game_path, ez2_bga **)`.
*Proof:* ctest - open a clip from its file and from its parsed struct,
draw frame N into a target (P2), identical pixels; reload after moving one
key, only that layer's pixels change.
*As built (2026-09-29):* `ez2_str_copy` / `ez2_scr_copy` (deep copies),
`ez2_bga_clip_open_str(s, path)`, `ez2_bga_clip_reload_str(c, s)` and
`ez2_bga_open_scr(scr, path, &b)` (scene/bga.h). The file open, the
inspector's reload and the new entry points share `clip_set_dir`,
`clip_swap_in` and `clip_finish` / `scene_finish`, so a clip from memory
is the file's clip in every step but the read. A clip from memory has no
file: the inspector neither lists nor reloads it. `clip_memory`
(tests/test_clipmem.c, the game's EZ2_STR / EZ2_SCR) checks, at three
frames: file = memory, target = window; one layer moved 40 px and swapped
in by reload_str = the edited struct opened fresh, and differs from
before; the scene from file = from memory at 1, 5 and 20 s. "Only that
layer's pixels change" became "equals a fresh open of the edit", which is
the stronger claim and needs no layer mask.

**P4. The tween derivation in C, next to the player.** Move `deltaOf`,
`isTween`, `retween`, `zeroDelta`, `activeKf` and `easeToNext` from
clip.html into `tools/ez2edit/core/tween.c`, written against `ez2_str_key`
and checked against `ez2/strplay.c`: for every clip in the game tree,
derive keyframes-and-tweens from the file, re-derive the delta keys, and
the re-encoded clip must play the same rows (`ez2_bga_clip_row`) at every
frame. That test is the guarantee the JS never had.
*As built (2026-09-29):* `tools/ez2edit/core/tween.[ch]` in a new
`ez2editcore` library (C, links only ez2core). A pose is NONE (no paired
delta), HOLD, LINEAR (reaches the next pose on its frame) or CUSTOM; the
functions are `kind_of`, `sample` (the row's accumulator after a frame,
from the real player), `set_linear`, `set_hold`, `add_pose`,
`remove_pose`, `move_pose` and `ease`. An edit re-derives only the LINEAR
poses whose segment it changed; nothing else's bytes move. `add_pose`
carries the accumulator and a copy of the delta in force, so playback is
BIT-identical (a ping-pong cell, anim 5, restarts its fold - the one
exception). `tween_model` (tests/test_tween.c) over all 10,593 clips:
585,311 poses NONE, 54,366 HOLD, 238,333 LINEAR, 1,227 CUSTOM; every
LINEAR re-derived plays the same; a pose added mid-segment in each of
43,161 layers plays exactly the same, removed again the same, moved a
frame and back the same. It found a classifier bug on the way:
bg/minus1/-1try.str has NaN in its poses, every comparison with NaN is
false, so its deltas read as LINEAR and re-deriving wrote NaN - a NaN on
one side only is CUSTOM now.

**What it found in the browser editor (2026-09-29).** clip.html's load
gives every lone pose a zero delta (`deltaOf` splices one in) and Save
writes it. A row retires only when its cursor reaches its LAST key
(ez2/strplay.c), so a layer whose last key was a lone pose now never
retires: its final pose stays on screen instead of vanishing, and a clip
whose rows never all retire never finishes (callers that loop by `frame %
period` hide that half). Emulated over the library, Save changes 10,551 of
10,593 clips; checked against the real clip.html code run under node on
three clips (+1 key per layer, rows drawn on different frames); and
present in the owner's own themes - TEST's title loop (layer 0), test2's
logo and title loop (layers 0 and 1); moon is clean. ez2edit cannot do
this. `test_tween A.str B.str` compares two clips' playback.
*Fixed in clip.html (2026-09-29):* `deltaOf` no longer creates a delta
(`ensureDelta` does, for an edit that needs one - tween on, a cell
animation), load marks only LINEAR keys as tweened and does not re-sort,
`sortKeys` is stable and keeps unpaired keys in place, `retween` touches
only LINEAR keys, and Save writes the document as it is. Run under node
over the whole library, load + Save leaves 10,219 clips byte-identical and
374 differing only by `-0` written as `0` (JSON.stringify's), 0 playing
differently - against 10,551 before. And "add a key" samples the row the
way the player accumulates it (every channel it adds, uv1 included, in
float32 frame by frame, unclamped, with the cell animation) and copies the
delta in force, so a key added mid-move no longer stops or shifts it: on
4,228 layers, 1,051 of 1,060 clips play bit-exact, the other 9 all
ping-pong cells (anim 5 restarts its fold at a new key, as in C).

**P5. A 32-bit .abm writer in C.** C has `ez2_abm_write` (24-bit) and
`ez2_dds_write`; the 32-bit writer (varying alpha) lives only in Python
(`tools/hdpack.py write_abm32`). Add `ez2_abm_write32` and extend
`test_abm` to round-trip both depths.
*As built (2026-09-29):* `ez2_abm_write32` (ez2/abm.h), the two writers
sharing one Final EX header (`write_header`). `abm_decode` now writes a
7x5 picture at both depths and decodes it back: every pixel, the 24-bit
row padding, 32-bit rows unpadded, a varying alpha read as an alpha
channel, version 6. Checked once by hand, not in ctest: both writers are
byte-identical to hdpack.py's write_abm24 / write_abm32 on random
pictures at 37x19, 256x256 / 256x32 and 1x1.

**P6. The draw list in memory.** `ezDrawListWrite(path)` writes JSON lines
for `ez2play --shot-draws`. Add `int ezDrawListGet(const EzDrawQuad
**out)` so a scene's boxes (which clip drew which quad, the four corners)
come from memory. The file form stays for the oracle and review.py.
*As built (2026-09-29):* `EzDrawNote` (texture game path, clip tag, four
corners in canvas pixels), `ezDrawListGet(&notes)` and `ezDrawListClear()`
(platform.h); the list itself is the one `ezDrawListWrite` writes, so the
two cannot disagree. Clear starts a pass without ezBeginFrame, so each
target of a frame (the preview, a thumbnail) is read on its own.
`clip_memory` now checks: Clear empties it; a clip frame drawn into a
target and into the window keeps identical notes (canvas pixels, never
the flipped target's); every quad names its texture and the clip; Get and
the file agree; a scene's quads name the record that drew them
(`scr:SECTION:RECORD:NAME`).

## 0. The shell

* `ez2edit [--root GAME] [--theme DIR] [PATH...]` - a PATH is a clip or
  scene to open. Without `--root`/`--theme`, the same rules as
  `clipedit.sh` today, moved into `core/project.c`: root from
  `~/.config/ez2port.conf` and the environment, theme from settings.ini's
  `Themes=`, else the most recently touched theme with content (a
  `system/` folder), else a new `mine` with its card. The title bar says
  which root and theme are open; a Project menu changes either.
* The dock space: Tree | (Preview over Timeline) | Properties, with the
  layout saved in `<config>/ez2port/ez2edit.ini` (ImGui's ini, moved from
  the working directory). A "reset layout" command.
* Stock ImGui dark style for now (decision D) - no custom colours,
  rounding or spacing until the owner asks; the UI scaled by the display's
  content scale (SDL3 `SDL_GetWindowDisplayScale`) and a user setting.
  A proper UI font: `third_party/fonts/` carries FiraSans-Light and
  Roboto-Bold (no regular weight, no CJK) - add a regular weight, and a
  CJK font merged in if song titles or file names with Korean or Japanese
  show up in the tree (the DJMAX and BM3 banks are likely to).
* The frame loop: `ezPlatformPump` (with the P1 hook feeding ImGui), draw
  the previews into their targets (P2), ImGui frame, `ezPresent`. VSync
  on; when nothing is playing and no input arrived, wait on events
  (`SDL_WaitEventTimeout`) so an idle editor costs no CPU.
* A frame-time overlay (Ctrl+Shift+F): the last 240 frames' times as a
  plot, the worst one named. It is the acceptance test for every step.
* `ez2edit.desktop` and a Windows shortcut from `./ez2edit.sh --install`,
  replacing `clipedit.sh --install`.

*As built (2026-09-29):* Dear ImGui v1.92.9b-docking under
`third_party/imgui/` (the core, the demo, the SDL3 and OpenGL3 backends;
`VERSION` has the archive's sha256; ATTRIBUTION.md), built as an `imgui`
library with its warnings off. `tools/ez2edit/main.cpp` is the shell:
ezPlatformInit's window made resizable, quit keys off, the P1 hook feeding
ImGui_ImplSDL3_ProcessEvent; the frame is ezBeginFrame (pump + clear) /
ImGui / ezEndFrame / ezPresent, the output rect set to the whole window
so `--shot` shoots the editor; it sleeps in SDL_WaitEventTimeout when
nothing moved for three frames. The dock space is built by DockBuilder
when the ini has none (and by View > Reset layout); the layout lives in
`<config>/ez2edit.ini`. Project > Game root... (SDL's folder dialog,
answered on its own thread) and Project > Theme (the themes folder,
newest first) switch the project; the title bar names both. Ctrl+Shift+F
is the frame-time plot (the loop draws continuously while it is open),
Ctrl+Q quits, View > ImGui demo is the widget reference. The Preview
panel already draws the port's canvas into an offscreen target (P2) and
shows it the way `ezCanvasTargetTopDown` says. `tools/ez2edit/core/
project.[ch]` is clipedit.sh's root-and-theme rules in C (plus
`EZ2_THEME` from ez2port.conf, which the shell script read too);
`editor_project` walks them in a scratch home. `ez2edit_shell` runs the
editor headless for five frames in a scratch config folder, shoots it
and saves the layout. `./ez2edit.sh` builds and runs it; `--install`
writes `ez2edit.desktop`.
*Not done:* the UI font - still ImGui's own; a regular weight and a CJK
face are a download (third_party/fonts has only Roboto Bold and Fira Sans
Light), so they wait for the owner's OK - and the Windows shortcut, which
`--install` does not write yet. The display scale is applied at start
(`SDL_GetWindowDisplayScale`); the user setting for it is not there yet.

## 1. Clip viewer (read-only)

Open a `.str` or `.str.json` (the theme's copy wins, as the port resolves
it), and show:

* **Preview**: the frame drawn into a target, zoom 25-800 % by the wheel
  (Ctrl+wheel; plain wheel is reserved for rotation in step 2), pan by
  middle drag, fit / 1:1 buttons, nearest or linear display filter,
  checkerboard or black behind. The canvas outline and the widescreen
  safe area as optional guides.
* **Timeline**: one row per layer, a dot per keyframe, a bar to the next
  key (tinted when it tweens), the playhead; click to seek, drag to scrub.
* **Transport**: Play/Pause (Space), loop, step (arrows), home/end, the
  clip's own fps (read, not assumed - `ez2_str.fps`), playback paced by
  the display clock with frames dropped, never queued.
* **Layers** list and a read-only **Properties** panel of the key at the
  playhead.

*Proof:* the original title loop (the clip that needed the JPEG hack)
plays for 60 s with no frame over 16.7 ms on the overlay, at 100 % and at
400 % zoom. Scrubbing across 1,440 frames never shows a stale picture.

*As built (2026-09-29):* `core/doc_clip.[ch]` - a clip opened by game path
(resolved as the port does: the theme's .str or .str.json first) or by
file (its game path recovered), the document an `ez2_str` and its player
made from it in memory (P3); `refresh` after an edit. The panels are
`ui/`: `documents.cpp` (the open clips, one tab each, and the transport -
the display clock paces it, `frame % period` when looping, Space / arrows
/ Home / End), `preview.cpp` (the canvas drawn by `ez2_bga_clip_draw` into
the document's target at the size shown, or at canvas size with nearest /
linear scaling via the new `ezCanvasTargetFilter`; Fit, 1:1, 25-800 %
zoom, Ctrl+wheel about the pointer, middle-drag pan; every layer's quad
from `ez2_bga_clip_row`, hover names it, click selects it),
`timeline.cpp` (a row per layer: pose dots, bars coloured by tween kind -
grey holds, blue LINEAR, orange CUSTOM - the retire tick, the playhead;
click or drag seeks, Ctrl+wheel zooms the frame axis, the view follows
the playhead) and `props.cpp` (read-only: the clip, the pose in force and
how it moves, then the TWEENED row the player draws at the frame).
File > Open clip... (Ctrl+O), Close (Ctrl+W). `--open-env VAR`, `--at F`,
`--layer L`, `--play`, `--zoom PCT`, `--seconds S`, `--stats` for tests
and measurements.
*Measured (a real window, this machine's 240 Hz display):* the game's
title loop (system/title/titleloop/Title.str) for 60 s - 0 frames over
16.7 ms at 100 % (worst 14.1 ms) and at 400 % (worst 8.1 ms). The editor's
own work is 0.3-1.1 ms a frame (EZ2_TRACE_FRAMES; 3,400 fps with vsync
off); the rest is the swap, which this display presents at 144 Hz.
`editor_docclip`: 200 scrubbed seeks over the title loop's 300 frames
(forward runs, jumps back, repeats), each drawn frame equal pixel for
pixel to a fresh clip's; game paths round-trip; a refresh shows an edit.
`ez2edit_viewer` opens EZ2_STR in the editor, plays and shoots it.
*Left out:* the checkerboard (the canvas is opaque - the game clears it
black, or to row 0's colour) and the widescreen safe-area guide (it needs
a wide canvas to mean anything; with WIDESCREEN.md's anchors, in step 7).

## 2. Clip editing - parity with clip.html

Every edit is a command on the document (`core/cmd.c`); after a command
the preview is `ez2_bga_clip_reload_str` (P3) and the next frame shows it.
A drag is ONE command, merged while the mouse is down, so one Ctrl+Z
undoes the whole drag. The list below is clip.html's, and each item is
done when it behaves the same:

* Keyframes: click selects, drag moves in time, double-click adds a key
  carrying the state shown at that frame, Delete removes, shift-click a
  row adds; multi-select (box and Ctrl/Shift) and group move; copy/paste
  keys (the system clipboard as JSON, so they paste between documents).
* "Tween to next" / hold, and ease (`easeToNext`), derived by P4.
* The Properties panel as the reference Str Editor has it: frame, max
  frame, fps; colour (picker + RGBA 0..255); blend src/dst by D3DBLEND
  name; offset; angle (1024 = a turn); P1..P4 corners; texture; anim
  (still / step / forward-stop / forward-loop / backward / ping-pong) and
  delay; uv rect [u, v, w, h]; uv1 (stage 2); stage mode (the sixteen
  recipes by name). Fields are drag-numbers; Ctrl+click types.
* On the picture: every drawn layer's quad is a hit box; drag moves the
  key active at the playhead (Shift: every key of the layer), corner
  handles scale about the centre, the wheel turns `rotation` in steps of
  16. Plus what the browser could not do comfortably: arrow-key nudge by 1
  (Shift: 10), snapping to the canvas edges and centre and to other
  layers' edges, a rotation handle.
* Layers: add, delete, duplicate, reorder by drag, rename, hide/solo for
  the preview only (never saved).
* Onion skin (paused): the previous and next frames at low alpha, drawn
  by the renderer into the same target (P2).
* Save (Ctrl+S) writes `<theme>/<game path>.str.json` with three rotating
  backups (`.bak1`..`.bak3`, as `rotate_backups` does today); a running
  `ez2play --theme` still reloads it through the inspector's watcher.
  Export writes the `.str` beside it. A draft is autosaved every 30 s to
  `<config>/ez2port/ez2edit/drafts/` and offered on the next open (what
  `saveDraft`/`offerDraft` did).
* "On: SCREEN [launch]" - which screens use the clip (from the tree,
  step 5; until then from `ez2_screenspec`), and launching `ez2play
  --theme THEME --start SCREEN` as a child process (SIGTERM, then SIGKILL
  after a few seconds - the rule from EDITOR-ROADMAP.md P).

*Proof:* ctest on the core - for a set of edits (move, retween, add,
delete, paste, reorder), apply then undo gives the original bytes, and
redo gives the edited bytes; Save then re-open gives the same document.
And by hand, the owner's own clip-editing session with the browser editor
closed.

*As built (2026-09-29):* the core - `core/cmd.[ch]` (the undo stack:
every command keeps the document as it was, so undo IS the original
bytes; a drag is one command; an edit that changes nothing is not filed;
dirty is a revision number, so undoing to the saved state is clean),
`core/edit.[ch]` (layers add / duplicate / delete / move - layer 0, the
clear colour, stays first - and a key on the clipboard: an
`ez2edit-key linear=N` line then a one-layer clip in the JSON form, the
texture found by name in the layer it lands in), `core/io.[ch]` (Save:
`<theme>/<game path>.json`, three rotating backups, read back and
compared; a theme that also holds the binary gets it rewritten, since the
resolver plays the binary first; Export: the `.str`, never over a binary
it was read from outside the tree; drafts under `<config>/ez2edit/
drafts/`, offered back when newer than the file), the tween bracket
(`ez2_tween_edit_begin/end`) and `ez2_tween_ensure_delta`. The panels:
`ui/edits.cpp` (every edit bracketed; a field or drag that spans frames
stays one command until nothing is held; Ctrl+Z / Y / C / V / S / E,
Delete; the unsaved-clip confirmations on close and quit - the window's
close button included, through SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE; the
draft offer; hide / solo drawn from a copy whose hidden layers keep their
keys with every corner at zero, so the clip still ends where it ends; the
screens that name the clip, from `screens/*.ini` beside the executable,
and ez2play launched on one - SIGTERM then SIGKILL), the Preview (drag to
move the key in force - Shift every key of the layer, Ctrl sub-pixel -
snapping to the canvas edges and centre and the other visible layers'
edges with guides, Alt off; corner handles scale about the centre; a
rotation handle about the engine's pivot; the wheel on the selected
sprite turns by 16; arrows nudge by 1, Shift 10, while the Preview has
the focus; onion skin), the Timeline (select / Ctrl-toggle / Shift-add,
box select, drag keys in time as one command, double-click or
Shift+click adds a key carrying the row's state, labels drag to reorder,
the eye and solo toggles, right-click add / duplicate / move / delete)
and Properties (every field the reference editor has; the cell animation
lives on the delta and makes one when set).
*`ez2edit --script FILE`* (step 9's, early): actions as real ImGui input
- pointer by window, canvas or timeline coordinates, press / release /
click / double-click / wheel / keys with modifiers - and `expect` checks
on the document; exits 1 on a failed check.
*Tests:* `editor_edits` - every 40th library clip (265), 2,478 edits
through the command stack, each undo the original bytes (the v148
encoding and every field) and each redo the edited ones, undo-all clean,
a no-op not filed; Save / re-read, backups, Export, the theme-binary
rule, drafts. `ez2edit_step2` - tests/ez2edit/step2.ezs on the game's
b3.str: select on the timeline, solo, drag on the picture (the LINEAR key
before it stays LINEAR), undo / redo, snapping and Alt, a corner scale, a
key moved in time, added by double-click and deleted, the wheel turn,
nudges, copy and paste onto another layer (texture by name), a layer
reordered by its label, Save (reads back as the document, clean) and
Export.
*Not done, or not tested:* a layer RENAME - the .str format has no layer
name to hold one; the stage modes by NAME - the decomp transcribes the
sixteen recipes without names (platform/gl/combiner.h), so they are
numbers; the rotation handle, the right-click layer menu, the draft
offer and the screen launch are built but not in the script (the core
functions under the menu are in editor_edits).

## 3. Textures and drops

* The selected layer's texture list, with thumbnails, and a picker over
  the clip's folder (theme copies badged).
* Drop a file on the preview (SDL3 `SDL_EVENT_DROP_FILE`): PNG/JPG through
  `media/image.h` (`ez2_image_decode_file`), BMP, the game's `.abm`
  (`ez2_abm_decode`), a pack `.dds`, SVG through nanosvg (zlib licence,
  one header, rendered at the texture's size), a video frame through
  ez2media's ffmpeg. Written as an `.abm` beside the theme's clip -
  32-bit when its alpha varies (P5), else 24-bit on black - and added to
  the selected layer, with a key at the playhead when the layer had none.
* A picture of another size asks contain / cover / stretch, as today.
* Open file dialogs through `SDL_ShowOpenFileDialog` - the native one on
  each platform.

This retires `tools/editor/decode.py` for the editor's purposes (hdpack
and the batch tools keep their Python).

*As built (2026-09-30):* `core/picture.[ch]` - load (.abm, .dds natively;
PNG, JPEG, BMP, WebP, GIF, TGA and a video's first frame through
ez2media's ffmpeg, linked into ez2editcore when the build has it), fit
(stretch / contain / cover, bilinear, alpha-weighted so a transparent
neighbour does not bleed), write (32-bit when the alpha varies, else
24-bit, with .bak rotation). `core/doc_clip.c` - a texture name resolved
as the clip player resolves it, the theme folder new textures go to, the
clip's folder listed (the game's and the theme's), the player remade
after a file changed. `ezTextureGL` (platform.h) for thumbnails.
`ui/textures.cpp` - the layer's textures in Properties with thumbnails
and where each comes from ("the theme's, over the game's" asks
`ezPathHdResolve`, the loader's own theme lookup), click to make one the
key's, a picker over the folder, Add picture... (SDL's native dialog),
and drops (SDL_EVENT_DROP_BEGIN / FILE / COMPLETE, with the position):
ADD - new textures of the selected layer (a new layer when none; a new
key of the picture's size centred where it landed when the layer had
none; several at once a flipbook cycling a cell a frame; an .abm already
in the theme's folder named, not copied) - or REPLACE the texture the key
draws, under its name in the theme, fitted to its size: the modal asks
when the layer already draws one. A dropped clip opens.
*What the replace showed:* the texture loader asks every theme for any
path under the game root (the `.dds` form, the name, the `.bmp`->`.abm`
swap - ezPathHdResolve), so a replacement is drawn by EVERY clip that
names the texture, the game's own included, at the original's logical
size - which is why fitting to the original's size is the model.
*Tests:* `editor_picture` (no game data: the two depths round-trip, the
three fits, a PNG in through ffmpeg); `ez2edit_step3`
(tests/ez2edit/step3.ezs on b3.str: wh.bmp replaced and a canvas pixel
turning from white to red as the port draws it; a drop making a layer, a
key of 64x32 centred on the drop; a second texture under a fresh name,
undone; a two-picture flipbook; Save reading back). `ez2_str_equal` was
too strict on the way: no rects (a layer the editor made) and all-unset
rects (the JSON reader's) are the same clip.
*Not done:* SVG - it needs a rasteriser the tree does not carry (nanosvg,
zlib licence, one header; a download, for the owner to approve). Undo
takes back a drop's change to the clip, not the .abm it wrote (the file
stays in the theme, harmless and reusable). A flipbook's key takes the
first picture's size.

## 4. Scene mode

A `.scr` opens as a scene document: the ten sections as rows on a tick
axis (a tick is a frame at 60 Hz - never the `.str`'s fps), the events as
markers - drag in time, edit tick, type, name and a flag's or cloth's
decoration bytes, add a clip record - a picker over the scene folder's
clips with thumbnails, the preview at any tick through `ez2_bga_open_scr`
(P3), and boxes from the draw list (P6): click selects the record that
drew the quad, double-click opens that clip in a new tab. Save writes
`<theme>/<game path>.scr.json`. Scene parity with EDITOR-ROADMAP.md step 6.

*As built (2026-09-30):* `core/doc_scene.[ch]` - a scene opened by game
path (the theme's .scr or .scr.json first) or file, its player made from
the struct (ez2_bga_open_scr) and remade after an edit; its own undo
stack on the clip's model (every command keeps the scene as it was);
record add / remove / move that leave each section in tick order (a
stable sort - the sequencer walks a section in array order) with
section_count kept; Save (JSON, backups, read back, the theme's binary
rewritten too) and Export; a record's clip resolved as the player does;
the folder's clips. The UI: a document is a clip or a scene (`ClipView`
carries both, `view_*` read either); `ui/scene.cpp` - the Preview draws
the port's scene at the tick and reads the draw list (P6), whose tags
name the record that drew each quad: hover names it, click selects it,
double-click opens its clip in a tab; the Timeline is ten 16 px section
rows on the tick axis (seconds marked) - drag a record in time or onto
another section (one command, redone from the scene as it was at the
press), double-click or Shift+click a row to add the picked clip (a stop
when none is picked), drop a clip from the picker; Properties edits tick,
section, type and name, and a flag's or cloth's decoration words by what
the engine does with them (ez2/scr.h: turn and swing steps and the two
cloth constants, or segments, shape and path mode; the blend pair by
name); the picker lists the folder's clips with thumbnails the port draws
a third of the way in (three a frame).
*A parser bug found on the way:* ez2/scr.c filled a record's 128-byte
name field without clearing it past the NUL, so two parses of one file
differed in bytes nothing reads - enough to make "undo is the original
bytes" and "Save reads back" fail at random. Every record is zeroed first
now.
*Tests:* `editor_scene` - every 10th scene of the library (31), a record
added, moved to another section and tick, renamed, its decoration
changed, removed: each undone to the original bytes and redone, every
section left in tick order; Save / Export / reopened as the theme's copy.
`ez2edit_step4` - tests/ez2edit/step4.ezs on Complex.scr: select on the
timeline, drag into another section (undo, redo), add and delete, a click
on the picture selecting the record its section plays there, Save, a
double-click opening the record's clip. The step 2-4 scripts fail on any
ImGui error too.
*Not done:* the flag and the cloth have nothing on the picture to click -
the PORT does not draw them yet (scene/bga.c counts them as
decorations and moves on; ez2/scr.h has what they are), so the editor
edits their records on the timeline and in Properties, and the preview
shows the scene without them, as the port plays it.

## 5. The game tree

The picker, as a docked panel rather than a page: the screens in play
order, their manifest roles, clips with their textures, play per mode,
songs, "unreferenced"; badges `theme`, `trace`, `missing`; search with
breadcrumbs; hover for a large thumbnail.

* Built in C (`core/tree.c`) from what C already parses: the manifests
  (`ez2_screenspec_load` + the theme overlay), the clips' layer textures
  (`ez2_str_parse`), the scene trace JSONL, the theme list's `find`.
  `tools/gametree.py` is the reference: port its rules, not its code, and
  compare the two trees' node lists on the real game in a ctest (same
  nodes, same badges) before deleting anything.
* Thumbnails rendered in-process into small targets (P2) under a per-frame
  time budget (e.g. 3 ms), lazily for the rows in view, cached as PNGs in
  `<config>/ez2port/ez2edit/thumbs/` keyed by path + mtime. GL is
  single-threaded; the budget is what keeps the editing preview smooth,
  replacing the second renderer process.
* Batch operations (Q7): multi-select rows, then export / import / reset
  them together.

*As built (2026-09-30):* `core/tree.[ch]` - tools/gametree.py's rules
in C, rule for rule and order for order (census.py's `norm`, `resolve`,
`series`, `pattern_re`, the INI dialect and `.pvi` refs, collapse_runs,
the os.walk order the unreferenced groups tie-break on). It reads the
manifests as gametree.py does (the plain INI), not through
`ez2_screenspec_load` and the theme overlay as this section first said -
the comparison is what keeps the two honest, and the overlay moves no
role's path today. The built tree keeps the game's file index and the
theme's (norm path -> the theme files standing for it: `x.str.json`,
`x.dds` for `x.abm`, `x.mp4` for `x.spv`), which the badges, the
thumbnail keys and Reset all use - so what is badged is exactly what a
reset deletes. `ez2_tree_rebadge` after a write; a rebuild (0.3 s on the
real game, 16.7k nodes) only for a new root or trace.
**editor_tree** (tests/test_tree.py) builds the real game's tree both
ways and compares every node - name, kind, origin, path, badges, role,
pattern, run, children, in order - four times: no theme; a scratch theme
with each spelling (.json, .dds, .mp4, a backup, a stray file); a
synthetic recorded run (a manifest-named clip, a repeat, a path not in
the tree, a sound, a line that is not JSON); and a reset of three rows,
checked to delete exactly their files and backups and to leave badges
equal to Python's on what remains. Also checked by hand against the four
real themes: identical.
`ui/tree.cpp` - the docked tree under Project and Open; search over names
and paths with each hit's breadcrumb (the first 2000, clipped); badges
theme / trace / missing; a 25 px thumbnail on every clip, texture and run
row and a 256 px one in the hover tooltip; double-click opens a clip or
scene (a clip's texture row opens its clip); a context menu (Open, Copy
the game path, Reset). Thumbnails: drawn by the port into a 128x96
target - a clip through `ez2_doc_clip_open` so the theme's copy is what
shows, a texture fitted and drawn as scene/bga.c draws a cell - read
back with the new `ezScreenPixels` (the pixels `ezScreenShot` writes,
which now uses it), 3 ms of them a frame, cached with SDL 3.4's
`SDL_SavePNG` in `<config>/ez2edit/thumbs/` under an FNV-1a of the game
path plus the size and mtime of the game's file and every theme copy.
Scenes, movies and sounds have no thumbnail yet. Q7: click / Ctrl /
Shift select file rows (a run counts all its frames); the bar above the
rows offers **Reset N** (one confirmation listing them; a file an open
tab is editing is left alone and named - close it first) and **Export N
clips** (the binary .str into the theme, from the open tab's document
when there is one). The bar keeps its line when nothing is selected: the
first version pushed the rows down under the pointer on the first click,
which the step 5 script caught as a double-click landing on the next row.
`--trace RUN.jsonl` adds a recorded run. **ez2edit_step5**: search,
thumbnails made, double-click open, Ctrl+S badges the row, the three
kinds of selection, export (two theme files), a reset refused while the
tab is open and taking both files once it is closed. For the script,
ImGui's hover delays are zeroed (a headless frame is 0.1 ms), and it
reads the raw double-click count - a Selectable owns the button once
pressed, which `IsMouseDoubleClicked` honours.
*Not done:* texture export as PNG / zip and import on the selection
(step 6 - they need the texture round-trip); a menu item for the trace
(the command line only); pruning old thumbnails (a changed file only
makes a new key, so the folder grows until cleared by hand).

## 6. Texture round-trip, flipbooks, movies, sounds

Parity with EDITOR-ROADMAP.md steps 2, 3 and 7, done natively:

* Export a texture (or a node's textures as a folder or zip - miniz,
  MIT/public domain) as PNG; import back in the game file's own format
  (`.abm` 24/32, `.dds` via `ez2_dds_write`); reset to the game's.
* Flipbooks: import a numbered run or a video as frames (ffmpeg through
  ez2media), a still, reset.
* Movies: import a video as the `.spv` replacement the port plays
  (`ezPathHdVideo` rules), preview it in-panel.
* Sounds: AUDITION in the editor (`ezSoundLoad`/`ezSoundPlay` - the port's
  own mixer, something the browser could never do faithfully), import a
  WAV (`ez2_ssf_from_wav`) or any format through ffmpeg, export as WAV
  (`ez2_ssf_write_wav`), reset.

*As built (2026-09-30):* `core/assets.[ch]` is tools/editor/textures.py,
flipbooks.py and sounds.py in C, rule for rule: export from the theme's
copy first (not its .dds when it has another), 24-bit art keyed unless the
clip draws it additive (2/2, 5/2) or as a mask (9/6, or a `_mask` name);
import IN THE GAME FILE'S FORMAT (its depth at 1x, BC3 .dds at 2x, another
size only with a fit), one spelling left, the replaced file kept as
.bak1..3; reset takes copy and backups. A zip or a FOLDER of <game
path>.png with the README goes out and comes back. Flipbooks: frames from
pictures in name order, a zip, a folder or a video (ez2media, every frame,
two passes so only the kept ones are held), resampled to the run, nothing
written until all fit; a still rewrites the clip's layers through the
clip document and `ez2_io_save`, and its reset removes that JSON too.
Movies: copied when h264 / mpeg4 / vp8 / vp9 in yuv420p (a new
`ez2_video_pixfmt` in ez2media says which), else re-encoded - or encoded
from pictures - by the `ffmpeg` on the PATH through SDL_Process; no
ffmpeg, the panel says so and only the copy works. Sounds: a WAV through
`ez2_ssf_from_wav`, anything else through `ez2_audio_decode`, 16-bit.
**No miniz, no download:** `core/zip.[ch]` writes stored zips (PNGs are
already deflated) and reads stored and deflated ones with its own
RFC 1951 inflater (puff.c's method), tested against zlib's own streams -
dynamic, fixed and stored blocks - and a zip Python wrote. One trap found:
`ez2_vfs_resolve` asks the THEMES first, so after the first import "the
game's file" resolved into the theme; the asset code resolves the game
and the theme separately (`ci_resolve`, `ez2_vfs_child` per component).
**editor_assets** (tests/test_assets.c) on the real game: a texture out and
back unchanged (mean difference 0.000) at the game's depth, 2x as a .dds
with the .abm gone, another size refused then contained, the backup,
reset; coin.str's 60 textures as a zip and back, one as a folder; the
59-frame coin run from three pictures; a still and its reset; a movie
re-encoded from the game's .spv, copied as it is, made from pictures; a
sound out as WAV and back with the same PCM. Under wine all of it passes
but the movies, which skip (no ffmpeg there).
`ui/asset.cpp` - the **Asset** panel (docked under Properties; an older
saved layout gets it floating - View > Reset layout) shows the Tree's row
last clicked: a texture (the game's and the theme's on a checkerboard,
Export PNG / Import picture / Reset, the fit), a flipbook (a frame
scrubber, Import frames / ...a folder / Still / Export zip / Reset), a
movie (played here, looping, the theme's .mp4 when there is one; Import
video, pictures at an fps, Reset), a sound (Play / Stop through the port's
mixer, Export WAV / Import sound / Reset), a clip (its textures as a zip).
A drop on the panel imports into its row. The Tree's bar adds **PNGs...**
(the selection's textures and every texture of its clips, one zip) and,
with nothing selected, **Import textures...** (a zip or a folder). After
any write the badges, the thumbnails, the open clips' textures and the
panel are read again. File dialogs go through one `ask()`; under
`--script` nothing opens and the script's **`pick FILE...`** answers,
so **ez2edit_step6** presses the real buttons: a texture out, in, reset;
the coin run out as a zip and in from it, reset; a still refused without
a fit, then contained (the fit combo's items are spots), reset; a sound
played, stopped, out as WAV, in, reset; a movie from two pictures, reset;
two rows' PNGs as a zip and the zip imported from the tree bar. The
first run found the right column is ~330 px wide - buttons on one line
fell outside the panel - so every view puts its buttons first, in short
rows, and the Tree's bar is a fixed three lines. The menu bar's status no
longer runs over the menus when it is long (its whole text on hover).
*Not done:* SVG import (nanosvg - a download, still to ask); animated GIF /
APNG / WebP are read as video (ffmpeg), not as pictures.

## 7. Screen composer

Parity with EDITOR-ROADMAP.md step 1 and step 9: a screen's roles on the
port's picture of it, hit boxes, the `x = / y =` semantics per role as the
page explains them, launch here, original below, hold to compare.

**7a. First, keep what works:** the picture and the draws come from a
child `ez2play --start NAME --shot-exit --shot-draws FILE` (the recipes in
`review.SCREENS` - port that table to C). This gets the composer to
parity early.

**7b. Then run the screens inside the editor (decision C).** A screen
plays into an offscreen target (P2) in the editor's own frame loop, so a
role edit shows on the next frame and the composer scrubs a screen like
the clip editor scrubs a clip. What it takes:

* **The session as a library.** `tools/ez2play/main.c` owns the loop
  (pump, screen step, present) and the process-wide setup. Split it into
  `ez2session` - init against a root and theme list, `start(NAME, mode)`,
  `step()` one frame drawing into whatever target is current, `stop()` -
  and a thin `ez2play` main that calls it. ez2play must behave
  byte-for-byte the same afterwards: the oracle's 7608 cases are the test.
* **Re-entrancy.** Screens keep state in globals (the decomp's shape).
  `stop()` must return every screen to its first-entry state so a second
  `start()` is a fresh run - the same property `--start NAME`'s round
  after round already needs, so check that path first.
* **Time and input under the editor's control.** The session's clock and
  input come from the editor while previewing: pause, step, seek by
  replaying from the start (screens are deterministic under a fixed
  clock and no input - verify per screen), and a synthetic input channel
  for screens that wait for a key.
* **Hot reload of the manifest** in-process (the inspector's watcher,
  `ezInspectWatchManifest`), so an edit re-lays the running screen
  without restarting it where the screen allows, and restarts it where
  it does not.
* **The four C screens** (song select, result, name entry, test menu)
  run in-process too; their art, layout, clips and sounds are editable,
  their logic is not (MODDING.md section 5 rule 7).

Keep 7a's child process as the "launch here" button: the real game in
its own window is still the final check.

*As built, 7a (2026-09-30):* `core/screens.[ch]` is tools/editor/screens.py
and review.SCREENS in C - the recipe table (now the editor's one table:
edits.cpp's partial copy for "the screens that use this clip" and
"launch" went), the screen list, a screen's roles with the theme's copy
merged over the manifest (a pattern role's path from its parent, the
offset / position rule, the sections the port ignores), the save checks
(art keys only; anchors; x / y rounded half to even, as Python's round),
`ini_merge` line for line (keys set in place with their comments, owed
keys after a section's last key, new sections appended, a copy reset to
nothing deleted), the shot and launch command lines, and the hit boxes
from the draw list (texture paths taken relative to the theme, the root
or the HD pack; exact roles before patterns; corners sorted around the
centre; the anchor one pixel in from the emitter's bias).
**editor_screens** (tests/test_screens.py) holds the two against each other:
the list; every screen's roles with no theme and with a seeded copy
(comments, blanks, an ignored section); eleven saves - five of them
refused by both for the same reason - and three resets, after which the
theme's files are compared BYTE FOR BYTE; the 29 shot and launch command
lines; and the hit boxes of real title and mode-select shots (4 and 10
roles drawn).
`ui/screen.cpp` - the **Screen** panel (a tab beside the Preview;
double-click a screen in the Tree, or pick it from the list): the port's
picture from a child ez2play run in the background (0.7 s for the title;
a status line while it runs, its log's tail when it fails), the hit boxes
over it, click to pick a role, drag it or nudge it with the arrows (Shift
10, saved once they stop), the role table (path typed or picked from the
game's files, x / y with the drawn position as the hint for an absolute
role, the widescreen anchor, a sound role played through the mixer,
reset), "with the theme", hold for the original, the original beside or
below (whichever is larger), wide (anchors; boxes off), launch here - its
output in `<config>/ez2edit/launch.log`, whose "manifest:" line is shown a
moment after a save. A picture dropped on a texture or sound row goes
into the theme through core/assets.c (the Asset panel's fit). Any theme
write shoots again. **ez2edit_step7** drives it: the logo's box dragged on
the picture, nudged, x typed, re-pointed from the picker, anchored,
reset (the copy deleted), the original shot too.
Two traps: a docked window takes the focus on the frame it first appears,
so the new tab stole the Preview's place and the keyboard - steps 2, 4
and 5 failed until it was given NoFocusOnAppearing; and opening a
document now brings the Preview forward.
*Not done:* the page's JPEG "compare" cache (O4) - a shot is 0.7-8 s and
is kept per theme write in memory; the shot cache does not survive a
restart.

*As built, 7b (2026-09-30):* **not a step() rewrite - a fiber.** Every
screen owns its frame loop (two dozen `ezBeginFrame ... ezPresent` loops),
and turning each inside out is where fidelity would be lost. So the
session runs AS IT IS on a second stack of the same thread
(`core/fiber.[ch]`: ucontext, or Windows fibers; the GL context is simply
there), and the platform gained an **embedded** mode (`ezPlatformEmbed`):
`ezBeginFrame` begins the host's target instead of pumping and clearing
the window, `ezEndFrame` ends it, `ezPresent` yields back to the host;
`ezPlatformInit/Shutdown`, `ezSetVsync`, `ezSetWindowSize`,
`ezSetFullscreen` leave the host's window alone (the first run shrank the
editor to 640x480 - the session's layout sizes "its" window);
`ezAudioShutdown` stops the session's voices and keeps the device;
`ezPlatformQuitRequested` / `ezPlatformPump` report the host's stop. So
one resume is one frame, and the editor decides when the next happens.
**The session as a library:** every ez2play file is `ez2session` now;
`main()` is `tools/ez2play/exe.c` calling `ez2play_main` - the same code.
The editor links it and starts `ez2play_main` with the screen's own
command line (core/screens.c) plus `--fast` (a frame is a tick of the
virtual clock, never a wait) and `--wide 0`.
`ui/live.cpp` and the Screen panel's **live** mode (on by default): the
running screen's picture and, per frame, its draw list - so the boxes
are where the running screen drew; play (a frame per 60th of a second of
the editor's clock, at most four a pass), pause, step, restart, go to a
frame (replayed from the start when behind - a screen under a fixed
clock and no input is the same picture at the same frame: two runs to
frame 150 hash the same, and step7b checks it), START / COIN / SERVICE /
TEST pressed for six frames (`ezInputInject`, new - the oracle's path),
mute. Stopping sets the embedded quit and resumes until the session
returns through its own clean-up; the editor then puts its theme list,
root, canvas and text font back. **A save** while paused replays to the
same frame from a fresh start; while playing, the screen's own watcher
(screens.c, every 30 frames, for the manifests it loaded) re-lays it -
seen through a new counter, `g_screen_relays` - and a screen that reads
its layout once, or a theme copy that did not exist when it started, is
replayed to the frame after 40. Hold / original too still use a child
shot (a second session at once would share the screens' globals); so
does wide (its canvas is not the editor's) and "launch here" stays the
real game in its own window.
**ez2edit_step7b**: the title replayed to frame 150 twice (same hash),
stepped (different), the logo dragged on the running screen, another
screen and back, the logo dragged while playing and re-laid live
(relays 1), and every screen of the list run in-process - warning, the
short warning, mode select, mode intro, song select and result (the
auto-played session), interlude, game over, ending, name entry, the test
menu, tutorial. **editor_fiber** checks the fibers in both halves of the
suite (Windows fibers under wine). **ez2play unchanged:** every oracle
script's port half recorded with the pre-split ez2play and with the new
one: the nine scripts without timed play (title, mode select and its
navigation runs, the test menu, the turntable probe, course5k, two_hits)
are identical - draws and pixels byte for byte, frames minus the wall
clock. The play scripts are NOT reproducible run to run even on one
binary (play5k: the pre-split ez2play twice gave 1,139,032 and 1,139,007
draws), so they are sized against that noise instead: the new binary's
play5k equals the first old run exactly - every draw (texture ids as
names), every pixel, every frame. And **the differential oracle
(oracle/run.sh): 7608 cases, the port agrees with the original's own
code.** A scripted drag on the running picture is checked within 2 px:
the picture is drawn below 1:1 and the pointer moves in window pixels
(the arrows are exact).
*Not done:* a second live session for the original (hold / below use the
child); the screens' globals are re-initialised by each run's own start
- a screen found to keep state across runs would show as a replay that
does not match, which none has.

*Scenes (SCENE-RENDERER.md step 5, 2026-09-30):* a theme's EZ2SKIN scene
(`[scene.background]`) is a role of the composer - the screen's first,
added from the theme's own projects, reset like any other - and the live
screen draws it behind the running screen. It replays to the same picture
because the scene's clock under `--fast` is the screen's 60 Hz tick.
Tests `ez2edit_step5scene` and, with the library, `ez2edit_step5scene_live`.

## 8. Text plates and themes

* Text plates (EDITOR-ROADMAP.md step 4, TEXT.md): font, style and
  placement of a plate, previewed through the port's own text renderer
  (`ez2asset plate`'s code, called in-process). Never the words.
* Themes as objects (step 5): create, rename, card, enable and order in
  settings.ini, switch the editor's theme without restarting.

*As built (2026-09-30):* **Text plates** - `core/plates.[ch]` is
tools/editor/text.py in C (the line format, the three manifests first-wins,
the theme's restyles by word, the checks, the section writer, "only what
differs from the port's own"), and renders in-process through the loader's
own `ez2_textspec` exactly as `ez2asset plate` does. **editor_plates**
holds it to both: all 1003 plates read the same; a seeded theme's restyles
the same; saves (four refused by both: a word the plate lacks, no such
face, no such align, not rrggbb) written byte for byte; resets to an empty
copy (deleted); renders pixel for pixel against ez2asset plate at 1x-3x,
one over its art (`base = pack`). `ui/plates.cpp` - the **Text** panel (a
tab beside Preview / Screen; View > Text plates; or "Edit its text plate"
on a texture the port draws as text in the Asset panel): the plate list
with a filter, the port's rendering and the edited one side by side (at
1x-4x), each line's x / baseline / cap, face, oblique, ink, halo, align
and wrap - the words shown, never editable - Save (the theme's
text/manifest.ini), Revert, Reset. THE EDITOR NOW LOADS THE PORT'S TEXT as
ez2play does (text/ beside it, settings.ini's Language, the theme's
overlay), so a plate looks here as in the game, and an unsaved edit never
leaks into the editor's own textures (the loader is put back after each
preview).
**Themes** - `core/themes.[ch]` is tools/editor/themes.py in C (cards,
the list, what each file stands for, orphans, remove with backups and
empty folders, restore a backup, export, import - a deflated zip too, a
name clash and the theme being edited refused - and new), plus RENAME (the
play list follows) and the play list's ENABLE / DISABLE / ORDER.
**editor_themes** holds it to themes.py on two identical fixture trees:
the list, the diff (13 files, 3 orphans, every kind and counterpart), card
writes byte for byte, remove / restore, export, import, a new card - and
the play list and rename on the C side. **A BUG IT FOUND:** settings.ini
takes ';' as a comment (ez2/portcfg.c), so `Themes = a;b` - what
themes.py's "play" wrote, and what tools/ez2play/main.c's comment
documents - plays `a` alone. The native editor writes commas (the game
splits on both) and reads what the game reads (the last Themes line, cut
at ';'); themes.py and the comment are left as they were for now.
`ui/themes.cpp` - the **Themes** panel (a tab beside Asset): each theme a
short block (name, version, author; played / its place, up, down; edit
this one; rename), new, export and import zip, the current theme's card
(the data's GameVersion beside it, "use it"), and what it changes (orphans
marked, remove, restore a backup). **Switching theme without a restart**
(`project_switch_theme`, also behind Project > Theme): refused while a
document has unsaved edits; the live session stopped; the project applied
again (theme list, text); the open documents opened again against the new
theme; the tree, the composer, the panels read again.
**ez2edit_step8**: a plate's cap changed (the preview no longer the
port's), saved, reset (the copy gone); a theme made and switched to, its
card's version set, played, renamed while it is being edited (the editor
and the play list follow), a plate saved there and the file removed from
the theme list (the plate panel sees it), the theme exported. The narrow
right column shaped both panels: blocks rather than wide tables, and
collapsible sections (a script folds them to reach the file list).
*Not done:* the UI font still has no CJK glyphs (words in Korean show as ?
in the editor's own text; the plate previews render them) - a CJK font is
a download.

## 9. Retire the browser editor

When steps 0-8 are done and the owner has worked in ez2edit for a real
session:

* Delete `tools/clipedit.py`, `tools/editor/static/`, the page handlers in
  `tools/editor/*.py` (keep any function a batch tool imports - check with
  grep first), `clipedit.sh`, and `ez2bga --serve` (`serve_mode`). Keep
  `ez2bga`'s command-line forms; the oracle and the tests use them.
* `tools/editor/selftest.py` is replaced by the ctest suite (core) and an
  `ez2edit --script FILE --shot OUT` mode: a list of commands (open, seek,
  the same commands the UI issues, save) run headless, then a screenshot -
  enough to check a whole flow without clicking. Not ImGui Test Engine:
  its licence is not GPL-compatible for this repository.
* MODDING.md 2.7 and EDITOR-ROADMAP.md get a line saying the browser
  editor is retired and this file is the record.

*As built (2026-09-30):* **Deleted:** tools/clipedit.py, clipedit.sh,
tools/editor/ (every page, handler and selftest.py - no batch tool imported
any of it; tools/theme/ keeps review.py, a batch tool; the ComfyUI theme
generator and its census.py were removed 2026-10-02), tools/gametree.py, and `ez2bga --serve`. The selftest's ctest is
gone; the core's ctests and `ez2edit --script FILE [--shot OUT]`
(ez2edit_script_shot: step 2's script, then the picture) replace it.
**The tests that held the C to the Python** could not keep the Python, so:
screens, plates and themes are GOLDEN now (tests/golden/, recorded from
the C side at this commit, when the comparisons had just passed; their
inputs are the port's own screens/ and text/ and the tests' fixtures - a
synthetic game tree for what a theme file stands for - so no game data is
committed); the tree, which is the user's game, is held to invariants on
the real game (every screen in play order, every path a real file, runs
consecutive, badges exactly the theme's files, the recorded run's
additions, a reset's deletions); the real shots' hit boxes are checked for
the roles every build draws.
**Two defects found on the way, both inherited from the browser editor:**
a theme's EDITED clip is drawn from `<clip>.json` and tagged so in the
draw list, which no role matched - the composer lost the box of every clip
a theme had edited (the tag's `.json` now stands for the clip; checked with
a real edited logo); and the composer's child shots and live sessions read
the user's settings.ini, so the play list's other themes were drawn in "the
theme" and even in "the original" - ez2play gained `--only-themes` (the
--theme folders and nothing from settings.ini), which every editor shot and
live session passes; "launch here" is still the real game.
README.md's editing paragraph now describes ez2edit; MODDING.md 2.7 and
EDITOR-ROADMAP.md open with the retirement and point here.
*Not done:* the owner's "real session in ez2edit" the step asked for first
- it was asked for directly.

## 10. Attach to a running game (optional, later)

The F12 inspector (`platform/common/ezinspect.c`) already knows every clip,
texture and sound a running `ez2play` opened and reloads them in place.
With ImGui linked into the platform layer, the same panels could open over
the game itself: pause, select a sprite on the real screen, edit its clip,
resume. Only worth doing once the standalone editor is finished and used.

## Decisions (the owner, 2026-09-29)

* **A. ImGui is committed under `third_party/imgui/`** at a pinned
  docking-branch tag, like stb - the build needs nothing fetched.
* **B. Both editors run side by side until step 9.** The browser editor
  keeps working (nothing in P1-P6 may change its behaviour) and nothing is
  deleted before the owner says ez2edit covers their work.
* **C. The composer runs screens inside the editor** - step 7b is part of
  the plan, not an option; 7a's child process comes first and stays as
  "launch here".
* **D. Stock ImGui look for now.** No custom style until asked.
