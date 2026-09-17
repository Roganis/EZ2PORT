# The theming editor - roadmap (written 2026-09-17)

What to build, in order, to make `tools/clipedit.py` the editor a theme
author needs, with enough detail that each step can be done without the
history behind it. Read MODDING.md section 2.7 first (what exists and the
lessons), and section 5 for the rules a theme obeys: a theme changes ART,
LAYOUT, CLIPS and SOUNDS; never timers, flow, rules or words.

## 0. What exists, and the pieces every step reuses

The editor is ONE Python file, `tools/clipedit.py`, serving two pages from
string constants (`PICKER`, the game tree; `PAGE`, the clip editor) on
`http.server.ThreadingHTTPServer`, with a `State` object holding the open
clip, the theme folder, and two child processes. There is no build step and
no dependency beyond Python 3; Pillow is optional and gates thumbnails and
the picture drop.

| piece | where | what it gives you |
|---|---|---|
| persistent renderer | `ez2bga --serve` (tools/ez2bga.c, `serve_mode`) | `open PATH` / `scene PATH`, `frame N OUT.bmp`, `boxes N` (every layer's drawn quad corners, from `ez2_bga_clip_row` in scene/bga.c), `quit`; 3 ms a frame |
| clip JSON | `ez2asset to-json / from-json` (ez2/clipjson.h) | the `.str` as JSON; a theme carries `<path>.str.json` and the port reads it in the binary's place |
| clip semantics | ez2/strplay.c, and the comment atop `PAGE` in clipedit | a keyframe (`frametype 0`) sets state; the delta key (`frametype 1`) right after it is ADDED every tick; `anim_type` 0..5 and `anim_delta` cycle the texture cell |
| theme overlay | ez2/theme.[ch] | `<config>/ez2port/themes/<name>/` mirrors the game tree; a file present there wins; `theme.ini` is the card |
| screen manifests | ez2/screenspec.h, screens/*.ini, tools/ez2play/screens.c | roles by name: `[clip.x] path=`, `[texture.x] path= x= y=`, `[sound.x]`, `[movie.x]`, `[text.N]`; `screen_spec_tick` re-reads a changed manifest MID-SCREEN and re-points handles (`ezTextureReloadFrom`, `ezSoundReloadFrom`, `ez2_bga_clip_reload_from`) |
| the tree | tools/gametree.py | screens > roles > clips > textures; `theme` / `trace` / `missing` badges; `collapse_runs` for flipbooks |
| the census | tools/theme/census.py | `Tree` (case-insensitive file index of `system/`), `ini_sections`, `pattern_re` (`%s`, `%02d`), `pvi_refs`, `norm` |
| texture writers | tools/hdpack.py `write_abm32`, tools/theme/gen.py `write_abm24`, `ez2asset dds` | 32-bit .abm with alpha, 24-bit on black (the game keys black), BC3 .dds |
| texture decode | `ez2asset png --key-black IN OUT.png` | RGBA with the game's key applied |
| review shots | tools/theme/review.py | ez2play headless per screen, original beside theme; the per-screen shot recipe (title past frame 200 without `--auto`; mode / modeintro at skip 0 with `--auto`) |
| in-game inspector | platform/common/ezinspect.h, F12 / `EZ2_INSPECT=1` | what is drawn, and hot reload of a texture / clip / sound file the theme changed |
| trace | ez2/scenetrace.h, `EZ2_TRACE_SCENES=file` | JSONL of what each screen opened; `gametree.py --trace` adds it |

Conventions that hold everywhere below:

* A game path is written with either slash and any case; resolve it with
  `resolve_ci(root, rel)` (clipedit) or `census.Tree.resolve`. The tree
  holds `.abm`; clips and skins say `.bmp`; the loader swaps them.
* The editor never writes into the game tree. It writes into the theme.
* A new HTTP route is a branch in `do_GET` / `do_POST` of `make_handler`;
  `self.send(code, body, ctype)`; the body JSON via `self.body_json()`.
  Hold `state.lock` around anything that talks to a renderer process.
* Every page pings `/ping` every 5 s so a `--auto-exit` server ends when
  the tab closes. Keep that in any new page.
* To test a page: `./clipedit.sh --no-browser --port 8765 [clip]`, then
  `curl` the routes; a browser check is the last step, not the first.
* Kill a running editor with `pkill -f "tools/[c]lipedit"` in a command of
  its own (a command line that also spells the name kills the shell).

## 1. The screen composer   (the biggest win, ~2 days)

Goal: edit a screen's layout on the port's own picture of that screen -
drag a role's position, swap the file behind a role - and see it live in
a running ez2play.

What exists: `screens/<name>.ini` roles with `x = / y =` on textures and
clips; screens.c applies them at open (`ezTextureSetOffset`,
`ez2_bga_clip_set_offset`) and re-applies on a manifest change while the
screen is up (`screen_spec_tick`, mtime-polled). `review.py` knows how to
shoot each screen headless. `gametree.py` already parses the roles.

Build:

1. **A screen page** `/?screen=title` (new constant `SCREEN_PAGE`). Left:
   the port's shot of the screen (route `/shot?screen=title&theme=1`,
   which runs the `review.py` recipe once and caches the BMP per
   screen+theme mtime; 640x480 like the clip preview). Right: the roles
   from `screens/<name>.ini` as rows (name, kind, path, x, y).
2. **Hit boxes.** For a `[texture.x]` role the box is the texture's size
   (from `ez2asset info`) at its position; for a `[clip.x]` role ask the
   editing renderer for `boxes` at frame 0 of that clip with the role's
   offset added. Draw them on an overlay canvas exactly as the clip editor
   does (`drawOverlay`, `inQuad`); drag writes `x = / y =` into the role's
   section. Positions are the manifest's ONLY layout lever; do not invent
   scale or rotation here - a clip's quad is edited in the clip editor.
3. **Save** writes the theme's copy `<theme>/screens/<name>.ini`
   (`ez2_screen_spec` overlays ART keys only; timing keys are refused and
   counted - keep them out of what you write: copy only the sections you
   changed, with `path`, `x`, `y`). The manifest reader is the port's, so
   verify with `./build/ez2play --theme DIR --screen NAME --shot` after
   a save (the route can run it and return the new shot).
4. **Swap.** A role row gets a "pick" button that opens the tree filtered
   to that kind; picking writes `path =`. A picture dropped on a role row
   goes through the existing `/asset` route into the theme at the ROLE'S
   game path (not beside a clip), so the swap is the file itself and the
   manifest needs no change.
5. **Live.** If ez2play is running with `--theme` on that screen, the
   manifest write is picked up within a frame by `screen_spec_tick`; add
   a "launch here" button that runs
   `./build/ez2play --exe ... --root ... --theme DIR --select --screen NAME`
   (non-headless, `--frames 1`, no `--auto`) so the author sees drags land
   in the real screen.

Pitfalls: the four C screens (select, result, ranking, testmenu) have
GENERATED manifests keyed by path (`[texture.system/songselect/...]`);
positions work on them too, but a role may name several files through
`%s` / `%02d` - show the pattern and let x/y apply to the pattern. The
title's `--auto` starts at frame 30 (before the coin intro ends): shoot it
without `--auto` and `--shot-skip 200`.

## 2. Texture round-trip   (~1.5 days)

Goal: paint outside, import back. Export a node, a clip's textures or a
whole screen's as PNGs; re-import the edited PNGs as the right kind.

Build:

1. `/export?path=...` for one texture: `ez2asset png --key-black` on the
   theme's file if present, else the game's, streamed as
   `image/png` with `Content-Disposition: attachment`. For a clip or a
   screen node: a zip (`zipfile`, stdlib) of every texture the node
   reaches (`gametree` children with `kind == "texture"`), laid out as
   `<game path>.png`, plus a `README.txt` naming which are ADDITIVE
   (black = transparent, no alpha: the clip draws them with blend 2/2 -
   the census `additive` flag, or `ez2asset stats` blends 2/2) and which
   are MASKS (`_m`, `_mask`, drawn 9/6: keep them black-and-white).
2. `/import` takes a PNG (or a zip of them) with their game paths and
   writes each into the theme: alpha varying -> `hdpack.write_abm32`;
   otherwise `write_abm24` on black. A `.dds` variant through
   `ez2asset dds` only when the file is 2x the game's size (the pack
   convention, UPSCALING.md 11) - otherwise sizes must match the original
   (`ez2asset info` on the game file), and a mismatch is refused with the
   expected size in the message.
3. In the tree, every texture row gets export / import, and the
   theme-badged ones a "reset to original" (delete the theme's file).
   A save invalidates `state._tree` so badges refresh.

Verify: export the title logo, paint it, import it, `ez2asset info` on the
theme's file, `review.py --screens title`.

## 3. Flipbooks and video   (~2 days)

Goal: the largest surfaces - runs of frames a clip flips through, and
`.spv` movies - replaceable.

1. **Image sequence -> flipbook.** `/import-run` takes a zip or a folder
   of numbered PNGs and a target run (the tree's collapsed run node
   carries `run: [paths]`): write frame i to the run's i-th game path (the
   count must match; pad by repeating the last frame or refuse). No clip
   edit is needed - the clip already flips through those paths.
2. **Video -> flipbook.** With ffmpeg (`thirdparty/ffmpeg-7.1`, or the
   system one) decode a dropped mp4 at the clip's fps into that many
   frames (`-vf fps=60,scale=WxH`), then the step above. Frame count of
   the run is the clip's texture count for that layer (`ez2asset stats`).
3. **Still for a run** (the theme-gen "still" mode in tools/theme/gen.py,
   `emit`'s clip rewrite): one picture, and the clip's `.str.json`
   rewritten so the layer's texture list is that one cell (`full` puts it
   over the whole screen, `clear` empties the mirrored twin layer).
   Offer it as "replace this flipbook with one picture".
4. **Movie roles.** A `[movie.x]` role's `.spv` is replaced by an `.mp4`
   at the same game path with the extension swapped, inside the theme
   (`ezPathHdVideo`, platform/common/ezpath.c). A dropped mp4 on a movie
   role is copied there; re-encode with ffmpeg to h264 yuv420p if the
   player refuses it (media/video.h says what it decodes).

## 4. Text plates   (~1 day)

A theme changes a plate's FONT, STYLE and PLACEMENT, never its words
(decision 8). The words live in `text/strings.<lang>.ini`; the plates in
`text/manifest*.ini` (TEXT.md section 3): a section per game path with
`size`, optional `mask`, and `line = key | x,baseline,cap | face | rrggbb[/halo] | align | maxwidth`.

Build a plate panel in the tree for any texture that has a manifest
section (gametree can mark them: parse `text/manifest*.ini` sections as
the census does, `native-text` class): face select (`bold`, `light`,
`cjk`, `cjkbold` - the faces the loader knows), colour and halo pickers,
x / baseline / cap numbers, align. Save writes the theme's
`text/manifest.ini` overlay if the loader supports one; if it does not
yet, this step first needs the text loader to read `<theme>/text/manifest.ini`
before `text/` beside the executable (ask the port session; ezpath.c's
theme walk is the pattern). Preview: the port renders plates at load, so
the check is a `review.py` shot of the screen that shows the plate.

## 5. The theme as an object   (~0.5 day)

* `/diff`: every file under the theme with its game counterpart's
  existence and kind - the tree already knows (`theme` badge); a page
  listing them with per-file "reset" and a total.
* The card (`theme.ini`: Name, Version, Author, Description, GameVersion)
  editable on the picker; `GameVersion` must match the data's or the port
  refuses the theme (ez2/theme.c) - read it as ez2play does
  (`system\title\common\version.ini` through `ez2_ini_int_at` needs the
  exe; leave it empty when unknown).
* Export as a zip of the theme folder; import unzips into
  `<config>/ez2port/themes/<Name>/`. Never zip anything from the game tree.

## 6. Scene parity   (~1 day)

The scene mode of the clip editor (a `.scr`: ten sections on a tick axis,
records that name clips) has the timeline and the persistent preview but no
overlay. Give it: `boxes` for the clip a section is playing at the tick
(the serve mode's `boxes` works on the section's clip; the scene runner in
scene/bga.c knows which record is current - expose it as
`ez2_bga_current(bga, section, path_out)`), drag of a record's tick on the
axis (exists), a drop of a clip from the tree onto a section row (writes a
`clip` record at that tick), and thumbnails for the records (the picker's
`/thumb` on the clip's path).

## 7. Sounds   (~1 day)

An `.ssf` is an 18-byte header (channels, rate, byte rate, block align,
bits, data bytes) and raw PCM (ez2/ssf.h). Write `ez2_ssf_write(path,
channels, rate, bits, pcm, n)` in ez2/ssf.c next to `ez2_ssf_write_wav`,
expose `ez2asset from-wav IN.wav OUT.ssf` (parse the RIFF `fmt ` and
`data` chunks; refuse compressed WAV), and let a `[sound.x]` role or a
sound node accept a dropped WAV, written into the theme at the role's
game path. The port reloads a changed sound in place (ezaudio.c
`sound_reload_from`), so a running screen plays the new file next time.

## 8. Editor comfort   (spread over the others)

In `PAGE`: copy / paste of a keyframe (its delta goes with it) across
layers and clips via `localStorage`; layer reordering (drag a row in
`#layers`; order is draw order); multi-select of keys on the timeline
(shift-click) with a group move; onion skin (render frame-1 and frame+1
through `/preview` into two more canvases at 30 % alpha); an "ease" tool
that turns the segment between two keyframes into N keyframes on an
ease-in-out curve, since the format only tweens linearly per frame.
Every mutation goes through `mutate()` so undo keeps working.

## 9. Show me in the game   (hours; do it early)

Two buttons on both pages: "launch here" (ez2play at the current screen
with the theme, windowed) and "compare" (`review.py` for that screen,
original beside theme, shown in the side panel). The launch needs the
game root and exe: `state.root`, and the exe defaults to
`<root>/EZ2AC_Unpacked.exe` as `clipedit.sh` and `ez2port.sh` assume.

## What not to build

A browser-side renderer (the port's is the truth and 3 ms a frame). Any
editing of timers, phases or flow (decision 1 forbids it; the manifest
reader refuses those keys). Generated art inside the editor for now
(THEMEGEN.md is the separate pipeline; the manual tools make its output
fixable).

## Order and the milestone

1, 2, 3 and 9 first: after them, about a week, a complete visible theme is
possible without editing a text file. Then 5 (safety), 4, 6, 7, 8.
