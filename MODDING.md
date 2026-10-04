# Modding tools - a review for later (written 2026-09-04)

> **GATE LIFTED BY THE OWNER, 2026-09-15** - work on the theming support
> has begun (2.1 first); the note below is kept for what it says about
> building on a moving screen model. Outstanding at the lift: NEEDS-OWNER
> items N, O and P, which are unrelated to skins.
>
> **NOT YET. Do not start any item here until the port is fully functional
> with no open issues** - `SCREEN-AUDIT.md` closed, `SCREEN-ROADMAP.md`
> landed, `GAMEPLAY-AUDIT.md` clean, `NEEDS-OWNER.md` empty and `./check.sh`
> green with the game-dependent tests running. Everything below moves the
> port from *playing the game's data* to *authoring it*, and authoring on top
> of a screen model that is still changing would be built twice. This file
> records the design so it is not re-derived when the time comes.
>
> **Gate status, 2026-09-15.** `SCREEN-ROADMAP.md` has landed (21/21) and
> `SCREEN-AUDIT.md` has no drawing defect left open; `./check.sh` with the
> game data is green (63/63, EZ2_CHECK_WINDOWS=no). Still open:
> `GAMEPLAY-AUDIT.md` finding 14 (the CV2 all-combo bonus payout and the
> two-player battle transfer) and `NEEDS-OWNER.md` items N, O and P, which
> wait on cabinet answers. Section 5 below holds the owner's decisions, so
> the design is fixed even though the gate is not yet lifted.

The ask that produced it: a suite of tools to change the game's `.str` /
`.scr` clips and timelines, a tree of the buttons and actions on every
scene so new scenes (a tutorial, indications during play) can be added and
assets changed, and whatever else the port's own tools make interesting.

## 1. Where the port stands today (the evidence)

* **Every format is read; `.str` and `.scr` are now WRITTEN too, and EDITED
  AS JSON** (2.1, landed 2026-09-15: `ez2_str_write` / `ez2_scr_write`,
  byte-identical over 10,579 of 10,579 v148 clips and 302 of 302 `SCR0`
  scenes; `ez2/clipjson.h` for the JSON forms both ways, identical over the
  same library through the text hop - `tools/ez2roundtrip.c --json` under
  `./check.sh`; `ez2asset to-json` / `from-json`). `ez2/abm.c` has had a
  writer since the HD pack. The library turned out to hold 339,604 +inf
  `anim_delta` fields and 691 NaN keys, which the JSON carries as strings.
* **Screens are code, not data.** Each screen is a `run_*` function in
  `tools/ez2play.c` (`run_title` ~7971, `run_mode_select` ~8440,
  `run_select` ~3837, `run_result` ~4929, `run_warning` ~9540, ...). Each
  opens its clips by literal VFS path through `ez2_vfs_resolve` +
  `ez2_bga_clip_open`, polls input channels inline, counts its own frames
  and returns the next screen. There is no scene description anywhere that
  a tool could read or a mod could override.
* **One data-driven layer exists and is the pattern to copy.** `text/`
  (TEXT.md): a manifest names textures, a strings file supplies words, and
  the loader asks the manifest, then the HD pack, then the game's own file.
  That precedence rule is the mod overlay in miniature.
* **The VFS has no mod overlay.** `ez2/vfs.[ch]` resolves against the game
  root and the user-songs root only.
* **The plugin pipe is one-way by design** (PLUGINS.md) and stays so until
  parity. A scene manifest (section 2.4) is what would later give a plugin
  a safe vocabulary to ask for a screen.
* **Instrumentation already exists** for a scene tracer to grow from:
  `trace_screen` and `--shot` / `--shot-skip` in `ez2play.c`, the oracle
  trace (`docs/oracle-trace.md`), `tools/ez2trace.c`.

## 2. The suite, in build order

Each step is usable on its own and the next one stands on it. Do them in
this order; the later ones are the expensive ones and the early ones are
what make them cheap.

### 2.1 Writers and a plain-text interchange form   [LANDED 2026-09-15 - ez2/str.h, ez2/scr.h, ez2/clipjson.h]

* `ez2_str_write`, `ez2_scr_write`, and an `.abm` encoder, beside the
  readers in `ez2/`.
* JSON in both directions through the existing `ez2/json.c`: `.str` <->
  `.str.json`, `.scr` <-> `.scr.json`. `ez2asset` grows `to-json`,
  `from-json` and `png -> abm`.
* **Acceptance test is the readers' own:** parse then write every file in
  the library and require byte identity - all 10,593 clips, all 302 `SCR0`
  timelines, every texture at every depth. Add it to `./check.sh` under the
  game-dependent group.
* **Gotchas already known.** Floats must survive the round trip exactly -
  print hex floats or 9 significant digits, never `%g`. The `.scr` section
  `size` word is *wrong* in 23 of 2,940 headers (short by 20 per type-4/5
  record, `ez2/scr.h`); a writer that computes it correctly breaks byte
  identity, so reproduce the authoring tool's arithmetic (144 per type-4/5
  record) and note it. The three `.str` variants (v148, ascii, legacy) need
  three writers or a documented decision to write v148 only and accept the
  13 legacy files as non-round-tripping.
* Why first: a clip that round-trips is a clip the original engine would
  also read, which keeps every mod portable back to the cabinet, and every
  later tool reads and writes through this.

### 2.2 A mod overlay in the VFS   [LANDED 2026-09-15 - ez2/theme.h]

Built as `ez2/theme.[ch]`: an ordered list of theme folders over the game
root, asked first by `ez2_vfs_resolve` for any path under the root whose
extension is a theme's to replace (decision 1's list), and walked by the
platform's texture and movie lookups with the pack's `.dds` / `.abm`
spellings per theme. `--theme DIR`, `Themes = a,b` in settings.ini
(`<config>/themes/<name>`; the TEST MENU's port settings page switches it
with its THEME row - NONE, any one theme folder, or the chain the file
already names - and the next screen draws it, no restart), the HD pack
appended last; nothing registered
in faithful mode; `EZ2_TRACE_THEME=1` logs every redirect;
tests/test_theme.c. A theme may carry a clip as `NAME.str.json` /
`NAME.scr.json` where the game has `NAME.str` / `NAME.scr`: the theme walk
looks for the JSON where the binary is absent and the readers recognise the
text (ez2_str_parse / ez2_scr_parse probe for the JSON form), so an author
never touches the binary layout - verified with the title's InsertCoin
clip shipped as JSON. The card is `theme.ini` (or `mod.ini`) in the theme's
folder - Name, Version, Author, Description, GameVersion - and a card whose
GameVersion is not the data's version.ini number is REFUSED with a log
line, so a pack built against other files never overlays the wrong art
(ez2/theme.h; a folder without a card is a theme named for itself).

* `<config>/themes/<name>/system/...` resolved *before* the game tree
  (section 5, decisions 5 and 6: the HD pack becomes the first theme in the
  list rather than a layer of its own, and themes live beside the port's
  `songs` folder). An ordered list of enabled themes in `settings.ini` and
  a `--theme DIR` flag.
* The clip loader accepts a `.str.json` where it looked for a `.str`, so a
  modder never touches the binary format.
* A `mod.ini` per pack: name, version, the game data version it targets
  (the `version.ini` number the title already reads), so the overlay can
  refuse a pack built against different data.
* Keeps the original data out of the repo for free: a mod is only the
  files it changes.

### 2.3 Generate the scene tree, do not draw it   [LANDED 2026-09-15 - ez2/scenetrace.h]

Built as a JSON-lines sink in the core fed from the choke points every
screen already passes through: the clip player's open / first draw / free
(path, offset, layers, length), the sound loader and player, the movie
opener, the input queue and the screen change, each stamped with the
screen and the frame since it began. `EZ2_TRACE_SCENES=<file>` records;
`tools/scenetrace.py` renders the per-screen tables and a Mermaid flow
graph with the frames each screen lasted. What it does NOT give is "what
a channel does" - that is the screen's code, and it shows only as the
transition that follows a press; the timers show as screen lengths.

* `ez2play --trace-scenes`: per screen, log every clip opened (path,
  position, loop flag, layer order), every input channel the screen polls
  and what it does, every timer and its length in ticks, and the transition
  the screen returns. Grow it out of `trace_screen` and the `--shot`
  plumbing.
* Emit Graphviz / Mermaid. The result is the button-and-action map of the
  whole attract flow, and it stays true because it comes from the running
  code rather than from a document.
* This is the cheap step and it is what tells you the exact contents of
  each screen manifest in 2.4.

### 2.4 Screen manifests, cheapest screens first   [LANDED 2026-09-15 for the six clip screens]

`ez2/screenspec.h` is the reader and the vocabulary (clips by family with
cells and offsets, sounds, phases with min / end / press / fade), and
`tools/ez2play/screens.c` the one runner. `screens/warning.ini`,
`warningshort.ini`, `modeintro.ini`, `interlude.ini`, `gameover.ini` and
`ending.ini` ship beside the executable and replace the six C screens,
which stay as the fallback for a tree without the folder. A theme's
`screens/<name>.ini` overlays the ART keys only - the reader refuses and
counts timing keys (decisions 1 and 7). Verified against the kept oracle
recordings (silent3, ending5k) at the same per-screen figures as the C.
The TITLE and the MODE SELECT (2026-09-15, later the same day) are
manifests BY ROLE: `screens/title.ini` and `screens/modeselect.ini` name
every clip, sound, texture and movie the screen draws - `[clip.logo]`,
`[texture.plate.stco_7k]` with its position, `[sound.decide]` - and the C
code asks for each by name and keeps the credits, seats, timers, wheel and
codes. A role the manifest lacks falls back to the code's own path. A
theme's copy changes paths, cells and positions; `past_end`, `loop`, a new
role or a phase are refused. The reader accepts a manifest with no phases
for exactly this.

THE FOUR C SCREENS (song select with CV2's, result with the total result,
ranking / name entry, test menu) have role manifests too, GENERATED:
`tools/screenroles.py` reads every themeable literal those files open
through `SR("...")` and writes `screens/select.ini`, `result.ini`,
`ranking.ini`, `testmenu.ini` with a role per literal keyed by the game
path itself (`[texture.system/songselect/vf/o_scrollcusor.bmp]`), so each
manifest is the complete table of what the screen draws - 100, 81, 22 and
4 roles - and a theme's copy re-points any entry or MOVES it: `x = / y =`
on a role is a standing offset carried on the texture or clip itself
(ezTextureSetOffset, ez2_bga_clip_set_offset, matched to the role's path
pattern when the asset is opened) and added by every draw helper, so no
draw site needs a role name. The code's rules are untouched. AND A
TEXTURE INSIDE A CLIP: `[texture.system/title/common/pressstart_tex.abm]
x = 40` on the title's manifest moves that plate wherever the prompt clip
blits it - the clip player asks the active manifest for every texture a
clip loads (ez2_bga_set_texture_offset_hook) and its blit adds the
texture's offset - so a theme moves a piece of a clip without editing
the clip, and a manifest reload re-asks. Not converted:
the eyecatch (the song select's own tail).

* One INI per screen, in the port's `.pvi` / `manifest.ini` style:
  a `[clip.N]` list (path, x, y, loop, layer), a `[bind]` table from
  channel to action, `[timer]` entries in ticks, and `next =` the
  transition. Ticks are the original's 60 Hz frames, paced by the frame
  pacer from `SCREEN-ROADMAP.md` item 2.
* A fixed, small action vocabulary: `goto <screen>`, `play <clip>`,
  `sound <ssf>`, `set <var> <value>`, `wait <ticks>`. Do not grow it into a
  language.
* Convert in this order: warning short / warning, eyecatch, game over,
  ending (each is a clip, a timer and a key), then the mode intro /
  interlude / clip screens, then title, then mode select. **Result, song
  select, name entry and the test menu stay in C** - their logic is the
  game and a manifest would only hide it.
* The port's C screens become the *default* manifests plus code for what a
  manifest cannot say; a mod overrides a manifest the same way it overrides
  a clip.

### 2.5 A flow file and a custom screen type   [LANDED 2026-09-15 - ez2/flowspec.h, tools/ez2play/flow.c]

THE FLOW ITSELF STAYS THE SESSION MACHINE (decision 1): no file changes
which screen follows which. What `screens/flow.ini` holds is ADDITIVE -
`[insert.NAME]` with `screen = <manifest>`, `before = / after =` a point
(after title; before or after mode, select, play; after result; before
gameover and ending - `ez2play --list-points` prints the table,
`ez2_flow_points`, and an insert anywhere else is refused), `when =` solo | duo |
credited | freeplay | first_stage | later_stage | mode:<name>, `once =`
process | credit | never - and `[overlay.NAME]` with `on = play`, drawn
over the field by the play loop until its press or ticks. The port's file
ships empty of inserts and a theme's ADDS to it; faithful mode reads none.
A CUSTOM SCREEN is a manifest of the runner's vocabulary plus `[text.N]`
native plates (`string =` a strings-file key, translated for free, or
`text =` a literal; x, y, size, align, color, phase) and `press = any`;
`screens/tutorial.ini` is the shipped example, inserted by nothing until a
flow file names it. A theme may place and style a plate, never word it
(decision 8).

* `flow.ini`: which screen follows which, with the conditions the original
  has (credit gate, seat count, mode). A mod inserts a screen between two
  existing ones without touching code.
* A `custom` screen type driven entirely by its manifest. A **tutorial** is
  then clips plus native text plates (through `text/` strings, so it is
  translated for free) plus `wait`-for-key steps. **Indications during
  play** (a calibration hint, a lane-cover explanation, a hold-note
  reminder) are the same thing as an overlay layer on the play screen with
  its own binding table and a `dismiss` action.

**Skips and variants** [LANDED 2026-10-03 - the owner's 5.2, SKIN-TREE-ROADMAP.md
A and B]. A theme's flow file may also `[skip.NAME]` a game screen
(`screen =` one of warning, warningshort, mode, modeintro, interlude,
eyecatch, result, totalresult, ranking, name, gameover, ending; `when` /
`once` as an insert's). The skip supplies what the screen would have
decided: a skipped mode select plays `mode =` (refused without one, and
run anyway when the title seated two and that mode is one player's); a
skipped name entry writes under the name typed earlier in the credit
(`name = last`, the default) or not at all (`name = none`). Inserts at a
skipped screen's point still run. A `[screen]` section picks a step's
VARIANT from the port's list (`ez2_flow_variant_check`): so far `[select]
difficulty = page | none` - with `none` a white key on the wheel plays the
wheel's tier (B2 / B4 already pick it there) and the clock's end confirms
it, CV2Mix's way, and the deck shows PLAY on the white keys. The highest
theme's variant wins. A skip or variant the port cannot honour is printed
once (`flow: [x] ignored - why`) and ignored; faithful mode reads none.
tests/test_flowspec.c and tests/test_flow.py (`flow_played`, a scripted
credit) hold it.

### 2.6 Inspector overlay and hot reload   [LANDED 2026-09-15 - platform/common/ezinspect.h]

F12 on any screen (EZ2_INSPECT=1 to start with it on; never in faithful
mode). **On a cabinet - the exe run from a data folder - files are watched
only while the overlay is up**, and textures and sounds only when started
with EZ2_INSPECT=1: the watch is stat() calls on the game thread, and on
Windows they were a hitch mid-song (PERF-REVIEW.md P2). A developer's run and
ez2edit's live session watch everything, a few files a frame. The overlay: the screen's name and frame counter, every open clip with its game
path, layers, last frame and offset, the last inputs, the themes in force.
Every open clip's file is watched and a changed `.str` / `.str.json` is
reloaded in place within half a second under the same handle; a changed
screen manifest is RE-READ IN PLACE while the screen is up: every asset
a screen opened through the role helpers is on a registry with what it
asked for, and on a change a role that now names another path is re-read
under the same handle (ezTextureReloadFrom, ez2_bga_clip_reload_from),
every asset takes its position again, the runner's plates re-render and
its timing keys change in place - the frame pacer ticks it. A texture
with a file behind it - a theme's `.abm` / `.dds` or the tree's -
is watched too (polled in slices of 64, since a screen may hold thousands)
and re-read into the same handle, so every clip cell and screen holding it
shows the new pixels; a native-text plate or a pixel-built texture has no
file and is not. A sound with a file behind it is watched too and re-read
into its handle under the mixer's lock (a looping song starts over, a
one-shot is ready for its next play), and a sound role a manifest
re-points is re-read from the new file the same way.

* A key that toggles, on any screen: layer names, positions, the current
  binding table, the frame counter. Reload the screen manifest and any
  `.str.json` when the file changes on disk.
* Editing text with a live preview gets most of the value of a visual
  editor for a small fraction of the cost. Build this before any GUI.

### 2.7 A visual clip editor - last, and only if used   [LANDED 2026-09-15 - tools/clipedit.py]

**RETIRED 2026-09-30.** The browser editor below (tools/clipedit.py,
tools/editor/, clipedit.sh, `ez2bga --serve`) is gone; the native editor
`ez2edit` replaced it, and EZ2EDIT-ROADMAP.md is the record of what it does
and how each part was held to the Python it replaced. What follows is this
section's history as it was written.

The external-tool shape: `python3 tools/clipedit.py --root ROOT --theme DIR
"system\\title\\Common\\InsertCoin.str"` serves a page at 127.0.0.1:8765
(no dependency beyond Python 3 and a browser) - the layers as rows on a
timeline, the keyframes as markers (drag to move, click to edit every
field, shift-click a row to add), the layer's texture list with a picker
over the clip's folder, and a preview of any frame rendered by `ez2bga`
so the author sees the port's own combiner recipes. Save writes the
theme's `.str.json`, which a running `ez2play --theme DIR` reloads in
place; Export writes the binary `.str` beside it. Two fixes came with it:
a theme's clip now finds the game's textures at the same relative place
(before, a theme's InsertCoin clip drew with none), and `ez2bga` takes
`--theme DIR`. The same page opens a `.scr` SCENE in its scene mode: the
ten sections as rows on a tick axis (a frame at 60 Hz), the events as
markers with their tick, type, name and a flag's or cloth's decoration
bytes, a picker over the scene folder's clips, the preview at any second;
Save writes `<theme>/<game path>.scr.json` and the port plays it in the
scene's place, its clips found beside the original (the scene loader's
theme fallback).

* Timeline, layer stack, keyframe drag, texture picker, live preview
  through the port's own renderer (so the sixteen combiner recipes are
  what the author sees). Immediate-mode UI in C (Nuklear or microui are
  licence-compatible) or an external Python tool driving `ez2bga` through
  the JSON form.
* Start it only when people are actually authoring clips through 2.1 and
  2.6 and the text form is what slows them down.

**2026-09-17 - the live editor.** `ez2bga --serve` is a persistent renderer
(the platform stays up; `open`/`scene`, `frame N OUT.bmp`, `boxes N` on
stdin, answered on stdout) and clipedit drives one for the session:
4 ms a frame, 10 ms for an edit that re-opens the clip, so the slider
scrubs and Play plays. Every layer's drawn quad is asked of the renderer
(`ez2_bga_clip_row`, the tweened key at the frame) and drawn over the
picture as a hit box exactly where the port draws the sprite: drag moves
the key active at that frame (shift: every key of the layer), the corner
handles scale the quad about its centre, the wheel turns `rotation` in
steps of 16 (1024 is a turn). A picture dropped on the preview becomes an
.abm beside the theme's clip (32-bit when its alpha varies, else 24-bit
on black) and a texture of the selected layer, with a key at the frame
when the layer had none. Pillow is needed only for the drop.

**Later the same day - the reference editor's vocabulary.** The page now
edits the format the way the engine plays it (ez2/strplay.c): a KEYFRAME
sets a layer's state, and the DELTA key right after it at the same frame
is added every tick until the next keyframe (pos, quad, colour, rotation,
uv), with its anim type and delay cycling the texture cell. The page shows
keyframes only and derives the deltas: "tween to next" on a key makes its
delta (next - this) / frames, off makes a hold. The panel is the reference
Str Editor's: frame, max frame and fps, colour (picker + RGBA), blend src
and dst by D3DBLEND name, offset, angle (1024 = a turn), P1..P4 corners,
texture, anim (still / step / forward-stop / forward-loop / backward /
ping-pong) and delay, uv rect, stage mode. Timeline: a dot per keyframe, a
bar to the next key (blue when tweened), click a row for that frame,
double-click for a new keyframe carrying the state shown there, drag a dot
in time. Undo/redo on every edit (Ctrl+Z / Ctrl+Y), arrows step the
frame, space plays, Delete removes the key, zoom 50..200 %. A drag on the
picture edits the keyframe active at the frame and re-derives the tweens,
so "key at 10, go to 61, drag" IS a movement.

**One click:** `./clipedit.sh` (root and theme from `~/.config/ez2port.conf`
and the environment, theme default `<config>/ez2port/themes/mine` created
with its card; builds ez2bga / ez2asset when missing) opens the browser on
a PICKER of every clip and scene - the theme's own first - and
`./clipedit.sh --install` writes the desktop entry. The pages ping the
server, which ends itself 30 s after the last tab closes (`--auto-exit`),
so a desktop launch leaves nothing behind. The &#9776; button on the editor
returns to the picker.

**Playback slowed down over time (owner, 2026-09-17) - the page, not the
renderer.** `ez2bga --serve` measured flat over 1,440 frames (3 ms a frame,
116 MB). The page fed each frame to an `<img>` through a blob URL revoked
on load, so every frame superseded before it loaded leaked its 1.2 MB, and
every frame also rebuilt the property panel and fetched the boxes. Now the
frame is decoded straight into a canvas (`createImageBitmap`, nothing to
leak), playback is paced by the wall clock on a timer (a slow frame is
skipped, never queued; a background tab keeps playing - requestAnimationFrame
would stop there), and the panel and the boxes are refreshed only when not
playing. Measured visible: 1,199 frames in 20 s (59.9 fps) with the JS
heap flat at 2 MB.

**Micro freezes in a loop (owner, later):** the renderer measured from a
client was already flat (4.4 ms a frame, 5.9 worst), so the stutter was
the browser's per-frame work: a 1.2 MB frame to allocate and collect
sixty times a second, a new connection per request (the server spoke
HTTP/1.0), the whole clip's JSON serialised and posted with every frame,
and the timeline redrawn in full each frame. Now: HTTP/1.1 keep-alive
WITH `disable_nagle_algorithm` (without it the headers-then-body writes
hit the delayed ACK and every frame cost a flat 45 ms), the frame gzipped
at level 1 when the browser accepts it (17 KB instead of 1,200 on the
wire, inflated natively), an empty preview body means "the doc you hold"
so the clip is sent only after an edit (`docSent`), and the timeline's
static part is cached in an offscreen canvas with only the playhead drawn
per frame. `/stats` reports the gaps between served frames.

**And the original title loop still stuttered** (owner): its frames are
bright, noisy corridor art, which gzip shrinks only to half (662 KB in
6 ms), so with the browser's inflate and decode on top each frame ran at
the 16.7 ms budget. While PLAYING the page now asks for a lossy frame and
gets a JPEG at quality 90 through Pillow (60 KB, 2 ms to make; 6.8 ms a
frame end to end over three loops, 8.8 worst); paused or scrubbing it
gets the exact BMP as before, so what is edited is never a JPEG. Without
Pillow the BMP path is used throughout.
`clipedit.sh` picks the theme from settings.ini's `Themes=` line, else the
most recently touched theme folder that has content (a `system/` folder -
a card-only "mine" does not count), else a new "mine"; the picker page
says which theme and game root are in use.

**The picker is the GAME'S TREE, not a list (owner, 2026-09-17).**
`tools/gametree.py` derives it and nothing maintains it by hand: the
screens in play order (tools/ez2play/main.c's session), under each screen
the roles its `screens/<name>.ini` names - clip, texture, sound, movie,
patterns resolved against the tree - under a clip its layers' textures
(`ez2asset stats`, numbered runs collapsed to one "title0000 .. title0149
(150 frames)" node), play as a node per mode with the skin's textures and
the mode folder's clips, the song backgrounds under "songs", and what no
screen reaches under "unreferenced". A scene trace (`--trace FILE`, the
EZ2_TRACE_SCENES JSONL) adds a "recorded run" group per screen with the
run-time openings the manifests only pattern. Badges: `theme` when the
theme holds its own copy of the file, `trace` when only a run showed it,
`missing` when a manifest names a file the tree lacks. Thumbnails come
from a SECOND `ez2bga --serve` (a clip at a third of its length; a
texture over a checker) so editing is never disturbed, lazily as rows
scroll into view, cached in the scratch folder; hover shows it large.
Search filters the whole tree and shows each hit with its breadcrumb.
1 s to build against the full tree (12,000 nodes), `rebuild` re-reads.

**What comes next is EDITOR-ROADMAP.md** (2026-09-17): the screen
composer, the texture round-trip, flipbooks and video, text plates, the
theme as an object, scene parity, sounds, editor comfort and the in-game
buttons - each with the routes, files and functions to reuse.

**2026-09-17 - and every drop decodes** (tools/editor/decode.py): a
picture in any format Pillow reads, the game's own `.abm` or a pack
`.dds`, an SVG rendered at the texture's size, a video (a frame, or every
frame for a flipbook), several files or a whole folder at once, or a zip.
A picture of another size is refused unless the drop says contain, cover
or stretch; the editor asks.

**2026-09-17 - the theming editor grows pages** (EDITOR-ROADMAP.md is the
plan and its status table the state). The screen composer
(`/screen?screen=NAME`) edits a screen's roles on the port's own picture of
it, with hit boxes from `ez2play --shot-draws`; the game tree exports and
imports textures as PNG (one, or a zip of a node) in the game file's own
format. ez2play gained `--start NAME` (one screen alone, the "launch here"),
`--shot-exit` and `--shot-draws`, and a theme's `text/manifest.ini` now
restyles native-text plates (TEXT.md section 3).

### 2.8 A scene behind a screen   [LANDED 2026-09-30 - SCENE-RENDERER.md, EZ2SKIN]

A theme may put an **EZ2SKIN scene** - a project from the owner's
EZ2DEMOSCENE fork, `.ez2.json` or `.ez2pack` - behind any screen but the
test menu, in place of the screen's own background. It is the one role a
theme ADDS rather than re-points (rule 1 still holds: the scene only
draws; the screen's logic, timers and words are the code's):

    ; themes/<theme>/screens/modeselect.ini
    [scene.background]
    path = scenes/menu-demo.ez2.json      ; relative to the theme's folder

Keep a scene and anything it brings in the theme's `scenes/` folder
(ez2edit's Themes panel lists them as "ez2skin scene / asset", not
orphans). The scene hears the screen as it runs - the menu's item,
count, position, scroll and page, its move / decide / back, the song's
title, level, mode and tier as `{title}`-style words, the result's grade
and score - through the channels named in SCENE-RENDERER.md.

* **Players see it with `Scenes = on`** in settings.ini (default off;
  `--scenes on` for one run; THEME SCENES on the TEST MENU's port
  settings page) and the
  scene library beside the executable (`libez2embed.so` /
  `ez2embed.dll`, EZ2SKIN's `ez_embed`). Without either, or in faithful
  mode, the screen draws its own background as it always did. The ranking
  board and the name entry keep their backdrop - it carries the screen's
  words (rule 8) - and show a scene in the widescreen side columns only.
* **Authoring.** Record a run of the port with
  `EZ2_SCENE_RECORD=run.ez2rec` (every screen, one file; no library
  needed) and open it in EZ2SKIN's editor: its Game preview plays the
  run into the scene, screen by screen, so the scene is built against
  what the game really tells it (EZ2SKIN.md).
* **In the composer.** ez2edit's Screen panel lists the scene as the
  screen's first role; "+ a scene behind this screen" picks one of the
  theme's projects, reset takes it out, and the live screen shows it
  behind the running screen - the port's own screen, in the editor - and
  replays to the same picture at the same frame. The composer's theme
  shots and live screen ask for scenes whatever settings.ini says.

### 2.9 A skin: the whole screen as a scene   [LANDED 2026-10-01 - the owner's rules: 5.1]

`[scene.skin]` is the other role a theme adds: the scene IS the screen.
The classic screen draws nothing of its own - none of its art (decision
S1) - and the port only plays the game and tells the scene everything
the classic screen would have shown. A skin that leaves something out is
a stripped-down variant, the author's choice.

    ; themes/<theme>/screens/play.ini
    [scene.skin]                    ; every mode
    path = scenes/stage.ez2pack
    [scene.skin.7StreetMix.2p]      ; one mode, two players - the most particular wins
    path = scenes/stage-7k-2p.ez2pack

Every screen takes one but the test menu (P2): the clip screens, title,
mode select, song select, the play screen, result, ranking board and name
entry. The Radio modes' **channel select** is their song select:
`select.ini`'s `[scene.skin.5RadioMix]` (`RadioMix`, `10RadioMix`,
`14RadioMix`) skins it - the channels as the `Wheel` (word key, picture the
channel's disc), the chosen one's songs as `Course`, its table as `Ranking`
(`Rank shown` while FX4 holds it up), the pictures `disc`, `info` (its
panel) and `tag` (its name), `Level` and `Countdown` - and the same scene
draws the channel's eyecatch before each stage on `Menu page` 2 (the
picture `eyecatch`, `Stage`, `Phase progress`). Their **total result**,
after a course's fourth stage, is a screen of its own,
`totalresult.ini`: the course's `Score`, `Rate`, `Grade` (and `{grade}`,
`{rate}`), `Max combo`, `Level`, the pictures `disc` and `tag`, its movie,
and the stages as the list `Stages` (`ez2play --start totalresult --mode
5RadioMix` shows it with four made-up stages). Faithful mode, `Scenes = off`, no library or a skin that fails all
give the classic screen.

**Making one - all in EZ2SKIN**: Presets → **🎮 Skin
for EZ2PORT** starts one - a theme, a screen, the role, and the classic
screen, Fit's panel, an example or nothing to start from. The project then
names its theme screen: Ctrl+S saves it there, it opens on its Screen page
playing the screen's recorded run, ▶ Try in game plays it, ⚠ in the top bar
lists what it asks that the game never sends, 📖 lists what the game sends
(drag a channel onto a value to link it), plates are dragged on the picture
in design pixels and Onion holds it against the classic screen. The steps
below are the same work through the Screen and Theme pages and "+ Add":

1. **Start from the classic.** "Import the classic screen" runs
   `ez2play --export-skin SCREEN` and opens the result: every role of the
   screen as a layer at its place, linked to what drives it, pixel for
   pixel the classic screen (the play screen comes from the mode's
   `.pvi`). Restyle or strip from there - or start from nothing and add
   **game kits** (combo counter, judgement pops, gauge, score, song-wheel
   entry, key row, 3D highway).
2. **What it can show** is EZ2SKIN's game vocabulary - values (`Combo
   count`, `Gauge`, `Score`, the menu's `Menu item`, `Credits` ...), hits
   (`Kool`, `Menu decide`, `Coin` ...), words (`{title}`, `{text.<role>}`)
   and pictures (`slot:bga`, the song's disc and plate) - and the screen's
   LISTS, a layer drawn per entry: the song wheel, the rankings, the name
   entry's letters, and on the play screen the lanes (each with its own
   hits), notes, long notes, measure lines and bursts
   (the lists below). Plates draw the game's 2D
   art exactly as the port does, in its 640 x 480 design space.
3. **Save it into a theme**: pick or make the theme, the screen and the
   role, "Save the scene here" - the scene and every picture it shows go
   in as `scenes/<name>.ez2pack` and the screen's manifest copy points at
   it. "Played by the game" puts the theme on settings.ini's play list.
4. **Sounds** come with the skin (P1): the window lists the screen's sound
   roles; a WAV given to one is copied into the theme's `sounds/` and
   played on the port's own event, at the port's moment.
5. **Try it**: "Try it in the game" runs ez2play with the theme alone and
   scenes on, at that screen. While it runs, saving the scene again
   reloads it in the game (live reload).
6. **Mind the budget**: "Port budget" measures the scene where the port
   draws it and says whether it fits a 60 / 120 / 144 / 240 Hz display.
   Nothing is refused - over budget the port drops the scene to half
   size, then half rate, then the classic screen, by itself.
7. **Pass it around** with "Export zip"; "Import zip" takes one in.

A skin never carries the game's words (rule 8) - it shows the ones the
port sends - and never decides anything: positions, timing and judgement
stay the port's. A scene from a newer EZ2SKIN than the port's library is
refused by name, and the classic screen plays.

**A first skin, end to end - the title screen** (about ten minutes):

1. Open EZ2SKIN, then **EZ2PORT** (top bar). Under "The game" give the
   path of `ez2play`, the game's folder and its exe once; "Remember".
2. Type a folder name (`mytheme`) and **New theme**. The screen box says
   *Title*, the role *Skin*.
3. **Import the classic screen.** The title comes in as plates - the
   movie, the logo, the PRESS START prompt, the credit plate, the version
   - and the game's own recorded title plays in the preview (Timing &
   music -> Game preview), so the plates move as they will in the game.
4. Change something visible: select the logo plate, give it another
   picture (Inspector -> Picture), or add a layer under it (+ Add ->
   Shapes, a 3D backdrop, a game kit). Live channels has a slider for each
   game value at the game's own range (try `Credits`, `Free play`), and
   Game words by hand fills `{title}`-style text.
5. **Check**: the window lists what the scene asks of the game that the
   game never sends (a misspelt channel, a picture no screen fills).
   Fix what is a mistake; the rest is your choice.
6. **Save the scene here**, tick **Played by the game**, then **Try it in
   the game**: the port starts on the title with your theme alone. Keep it
   running - every save reloads the scene in the game.
7. **Export zip** to pass it on.

The other screens go the same way; the play screen imports from the
mode's `.pvi` (every note style, its animation, both fields with "two
players"), and **Samples** in the Game preview plays a recorded stage
against it. `themes/fit-theme.zip` in the bundle (EZ2SKIN's
`assets/ez2/fit-theme.zip`, made by `tools/mksample.sh`) is every screen
done this way with new art: a labelled panel in each classic element's
place and size.

**The lists each screen sends** (`ez_game::LISTS` is the authority; the
editor's 📖 What the game sends and a list's Stream ▾ show it). `offset`
is the entry's place from the selection (fractional while the list
moves), `index` its own number; values 0..3 are `item value 0..3` in a
copy's conditions and name the Place / Width / Height / Shade by menus;
words are `{item.<name>}`; a picture is the slot `<stream>.<index>`.

| stream | screen | entries | values 0 / 1 / 2 / 3 | words, picture |
|---|---|---|---|---|
| `Wheel` | song select | the name rail's rows around the focus | level at the cursor's tier / version / the classic rail's plate top / brightness 0..255 | title, key; the title plate |
| `Categories` | song select | the category strip | 1 for the bank shown | name (`HOT`, `NEW`, `ALL`, `1st`, `LV1` .. as the game's tab plates say; a user bank's label); the tab. The bank shown is also the word `{category}` |
| `Options` | song select | the option layer's rows while a page is up (empty while shut), offset by the effector key: FX2 0, FX3 1, FX4 2 | the key 2..4 / the option (1 note order, 2 note skin, 3 fader, 4 panel, 5 background, 6 auto, 7 switch, 8 4D) / its value / how many values | key (FX2 ..), name, value (English, after the game's EFFECTOR_* plates) |
| `Stages` | total result | the course's stages, in order | score / rate in percent / grade (0 F .. 10 S4) / 1 if it failed | stage (1 ..), title, key, grade; the song's disc |
| `Course` | channel select | the channel's songs, its stages in order | 1 for the stages a run plays (a pool lists more) | title, key |
| `Tiers` | song select | the four chart columns | level / 1 when it has a chart / 1 for the cursor's | name (`NM` `HD` `SHD` `EX`) |
| `Ranking` | song select | the chart's top five | score / place | name |
| `Ranking` | ranking board | the mode's table, rows in view | score / place / 1 for this session's / the rows' alpha 0..255 | name |
| `Letters` | name entry | the letter wheel as the classic screen shows it (the pick and the next) | 1 for the picked letter / the glyph's number | letter (`A` .. `Z`, `0` .. `9`, signs, `SPACE`, `END`, `DEL`) |
| `Letter wheel` | name entry | all fifty glyphs, offset from the pick (-25 .. 25, eased while it turns) | 1 for the picked letter / the glyph's number | letter |
| `Name letters` | name entry | the name's eight slots, offset = the slot | 1 at the cursor's slot / 1 once typed | letter |
| `Lanes` | play | a lane, left to right | x / width across the field (0..1) / key 0 up 1 down 2 holding / role 0 key 1 scratch 2 pedal 3 effector | that lane's own hits |
| `Notes` | play | a note head | x / height up the field (0 the judge line, 1 the top) / 0 / lane 1.. | |
| `Long notes` | play | a hold's body | x / head height / length / lane | |
| `Measure lines` | play | a measure line | 0.5 / height up the field / 0 / 0 | |
| `Note beams up`, `Note beams down` | play | a note's beam | x / lower edge / length / lane | |
| `Bursts` (`Kool bursts` ..) | play | a judgement's burst | x / its life 0..1 / kind / lane | |

A copy's words may also show its numbers: `{item.value0}` .. `{item.value3}`
and `{item.index}`, `:N` after the name padding with zeros
(`{item.value0:7}`, a ranking row's score as the game prints it).

The clip screens (mode intro, interlude, game over, ending) and the ranking
board and name entry send the mode's name as the mode select does:
`{mode.name}` (`5K ONLY`), `{mode.name.a}` / `{mode.name.b}` and `{mode}`.

The song select also says how many pages its option layer has (`Option
pages`: 1 in RubyMix, else 2; `Option page` is the one up), and a picked
song's difficulty page is `Menu page` 1 (the `Tiers` list, `Tier` the
cursor's). The play screen's effector panel - the settings pop-up the
classic stage draws at its start, after each effector action and while
START is held - is the skin's to draw: `Effector` (how far it is up, 0..1: a skin fades the panel by it), `Effector held`
(START: the 0.01 dial armed), `Bass boost`, `Treble boost` and `Speed`.

`P2 ` before the play screen's streams is player two's field. The 3D
field's live streams (`Notes`, `Lanes`, `Beams`, `Bursts`, `Measure
lines`, `Scratch notes` ..) are EZ2SKIN's crates/ez_game/src/field.rs.

**Notes as 3D objects** (EZ2SKIN format 9, 2026-10-03; the port sends
nothing new): every live copy carries four numbers (a note's lane, a hit
note's life, a key's state and the seconds since it went down), and a
shape's copies change by them (`per_copy`: shatter, explode, wobble,
dissolve, glow, scale, lift, spin, tumble, hue) - `Hit notes` / `Missed
notes` are the judged note itself on the judge line for 0.6 s, so a skin
breaks the note up rather than drawing a burst; `Keys` is a key cap per
lane; `<stream> lane N` keeps one lane's copies (`lanes 1,3,5` several
lanes'; `Lane edges` puts a copy on each lane's edge - rails for lanes of
any width). Plates may sit **behind
the 3D** (the 2D field and BGA under 3D notes) and the camera has a
**lens shift** (a highway straight up a column off the screen's middle).
EZ2SKIN's kit "3D note field" (crates/ez_game/src/field3d.rs) builds the
lot - straight lanes flat on the screen as the classic field, and the panel
(bed, console, key caps, score plaques, gauge tube), the combo (3D numbers,
`MeshSource::Number`) and the judgement words (landing whole, breaking up)
in 3D in place of the game's art, on any mode's lanes and for player two
too (a second field on the `P2 ` streams). nuit-de-lune plays it in every
mode (5KeyMix: `scenes/lune-play-3d.ez2pack`; the others their
`lune-play-<mode>[-2p].ez2pack`; note style 0, the classic styles keep the
2D field and its art), and EZ2SKIN carries a change saved in one mode's
play scene to every other mode's ("Every mode" beside Save).

### 2.10 The way between screens   [LANDED 2026-10-01 - tools/ez2play/transition.c, EZ2SKIN]

Every screen fades through one place, `draw_fade`: in from black when it
opens, out to black when it leaves, the clip screens' phases between. A
theme may draw those fades with a scene - **demoscene transitions**
between the screens:

    ; themes/<theme>/screens/transition.ini - one scene for every screen
    [scene.transition]
    path = scenes/transition.ez2pack

The scene is an EZ2SKIN project made "the way between screens" (its
`screen_transitions`; the editor's 🌗 Between screens page). Its own
picture is **the gap**: a screen going out burns, twists, melts ... into
it, and the next screen comes in out of it. Each frame of a fade the
port copies the frame drawn so far (`ezCanvasGrab`), hands it over as the
picture slot `screen`, and tells the scene the screen's name (`g_screen`),
how much of the gap shows and whether the screen is leaving; the scene
also hears that as the values `Transition` and `Transition out` and the
word `{screen}`. What the screen draws after its fade (the credit plate
on some screens) stays on top, as over the black.

* **The kinds** (EZ2SKIN's `TransitionKind`, also a timeline clip's):
  the plain Crossfade, Wipe, Iris, Flash, Glitch, and the demoscene's -
  Plasma burn (a plasma's contour sweeping through, its edge glowing in
  the transition's colour), Raster bars (copper bars rolling down, each
  opening rows of the next picture), Twirl (a vortex), Rotozoom (tiled,
  spun and zoomed away), Sine wobble (the rows sway as a sine scroller),
  Melt (columns running down), Checkerboard (tiles turning over in a
  diagonal wave), Mosaic. Each has an angle, a colour and a detail where
  it uses them. The project gives a way out and a way in for every
  screen, and rules for screens with their own (`title` goes out in a
  twirl, `play` comes in through bars ...).
* **The picture in pieces, and parts for every kind** (EZ2SKIN format
  7, 2026-10-02): Morph fade, and four kinds that break the screen up as
  a layer in 3D over the gap - Shattered glass (cracks from a point,
  shards flying and falling), Mosaic cuts (rectangles dropping one after
  another), Origami (folded in half again and again, the packet flying
  off) and Blinds; arriving, the screen comes together the same way
  backwards. Every transition also has a pace (even, smooth, ease in/out,
  slow middle, bounce, steps), a start point, touches over any kind
  (punch zoom, shake, flash, colour split, smear, dip), a **freeze** (the
  screen stops at the transition's first frame and that still frame goes
  or comes), a **variation** (each play changes its direction, detail,
  start point and pattern by up to that much) and **pools**: several ways
  out (or in) of which each screen change picks one at random. All of it
  is the scene library's: the port hands over the frame and the fade
  level as before, and a pool's members last as long as its first, so
  `transition_timing` still reports one length per screen. An older
  library refuses a format 7 scene by name and keeps the black fades.
* **The theme sets the pace** (the owner's T1, 5.1): each transition
  has a length in seconds (0 = the game's own, a few frames) and the
  project a gap hold - seconds the gap shows alone once a screen went
  out. The library reports them per screen (`transition_timing`) and every
  fade of the game runs that long: the shared `Fade` (title, mode select,
  song select, result, ranking - with the select's countdown and input
  gate counted from the end of the theme's arrival, as from the game's),
  the step fades (clip screens, eyecatches, total result, game over,
  ending), the play screen's entry and end ramps. A screen leaves once its
  way out and the hold are over. A screen that opens fully lit (the
  title) after one went out into the gap comes in over the theme's
  arrival, drawn over it; its logic runs from its first frame. A player
  who acts during an arrival starts the way out from where it got to, as
  with the game's own fade-in. `EZ2_TRANSITION_TRACE=1` prints each fade
  frame's level.
* **Only the loading between screens** (the owner, 2026-10-02: the time
  from one screen to the next is the theme's transition and the game's
  real loading, never a wait the classic screens kept). With a theme's
  way between screens, the classic waits that only hold art on a timer
  are not kept: the mode select's mode intro hold (421 frames of
  Mode_Intro.str after the decide - with a skin it used to show the
  skinned screen again, lit, for seven seconds), the song's eyecatch
  before the stage (fade + 60 ticks, then a cut), the mode intro screen
  between stages (460 ticks) and the ranking's interlude (420) - unless
  the theme skins that screen (`screen_paced_out`, `transition_paced`).
  The radio course's eyecatch (which channel is next, a fade with no
  hold) and the result's wait for its NextStage voice (the gap plays on
  under it) stay. Without a theme scene - and in faithful mode - every
  wait is the original's.
* **No frame held up.** A screen's scene used to cost its first frame
  everything at once - its pipelines and every logo's baked outline (the
  mode select: 1.2 s, the gap's picture frozen at the start of the
  arrival). EZ2SKIN now bakes a scene's logos side by side, each as fine
  as the logo is ever drawn, keeps them across screens (within a memory
  budget, keyed by the font's content, not the pack's per-open path), and
  the port draws every scene the theme's screens name once at boot
  (`scene_warm_theme`, with the mode select's names; `EZ2_SCENE_WARM=0`
  skips it, about 1.6 s). Measured on Nuit de lune: a screen's first
  frame is 35 - 90 ms, its own loading (the song select's wheel, the
  stage's chart and keysounds) a little more. `EZ2_SCENE_TIMES=1` names
  any render that takes over 12 ms.
* **When.** With theme scenes on (`Scenes = on`, `--scenes on`,
  `EZ2_SCENES=1`), never in faithful mode, never on the test menu. A
  library without screen transitions (older than format 4), or a scene
  that fails, leaves the black fades.
* **Authoring.** EZ2SKIN: Start a skin → Screen "Between screens" (the
  bundled `transition-demo` is an old-school intro: Copper Heaven as the
  gap), or 🌗 Between screens on any project. Its preview plays a screen
  going out and coming in, six times slower than the game or one moment
  by hand; the screen is the picture slot `screen` (a stand-in, or a
  shot of the game) at the theme's pace. Ctrl+S saves it into the theme with the role
  `transition`; the MCP's `save_to_theme` takes `screen: "transition"`
  and `render_frame`'s `game.transition` previews one moment.

### 2.11 The control deck   [LANDED 2026-10-01 - tools/ez2play/deck.c, EZ2SKIN]

A skin replaces a screen's whole picture (S1), and with it every hint the
classic art gave about which button does what - FX1 turning the mode
select's tab, the blue keys stepping the difficulty. So every skinned
screen tells its scene, each frame, what the cabinet's controls are doing
and what they DO there now, and a skin can draw the deck with live hints:

* **Held**, 0/1: `Deck key 1` .. `Deck key 7`, `Deck pedal`, `Deck start`;
  `Deck turntable` (its spin: 1, -1, 0) and `Deck turn` (its position in
  turns, for a disc's rotation - an analog platter's own movement, read
  without taking the menus' deltas); the effector row `Deck FX 1` ..
  `Deck FX 4`. Player two's side as `P2 Deck …`; the effector is shared.
  A lone player seated at 2P is shown on the right-hand panel.
* **Does**, an action number (`EZS_ACT_*` in scene/ez2embed.h; EZ2SKIN's
  `ez_game::DECK_ACTIONS`): `Deck key 1 does` .. `Deck start does`,
  `Deck FX 1 does` .. - 0 nothing, 1 select, 2 back, 3 move, 6 page, 7
  options, 8 difficulty, 11 category, 12 start, 14 join, 15 letter, 16
  delete, 17 play, 19 change, 20 ranking, 21 style ... Each screen states
  it where its input is read (title: START with a credit; mode select:
  turntable / white keys / FX1 tab / the other START joins; song select:
  the wheel, the option layer (FX2-4 only where a row exists), the
  difficulty page, CV2Mix; result: the white keys after tick 158; name
  entry; the clip screens' `press=`; play: the effector by mode family).
  The 2P option panel gesture and the radio channel select (no scene) are
  not described.
* **Words**: the same in English, `{deck.key1}` .. `{deck.start}`,
  `{deck.p2.key1}` .., `{deck.fx1}` .. (empty for nothing) - for a skin
  that keeps the port's words; a theme in another language swaps them in
  its words (Nuit de lune's French: text plates with `{deck.fx1}`, the
  `deck.*` family).

**The theme's words** (the owner, 2026-10-02: one file, read by the
port). `themes/<theme>/words.ini`, beside `theme.ini`, holds a theme's
words for the game's, for every scene of the theme:

    [words]               ; everywhere
    OFF = Non
    [words.deck.*]        ; one word (deck.key1), a list's (Options.value), a family
    Select = Valider

`scene/scenehost.c` finds the theme above a scene's file (the first
folder holding a `theme.ini`), reads its `words.ini` and hands the scene
each swap (`add_word_swap`, appended to the ABI); a scene's own word map
comes first and wins. A change to the file reopens the scene, as a change
of the scene does. EZ2SKIN's 🔤 Words page edits it.

EZ2SKIN's game kits "Control deck", "Category strip" and "Option card"
lay these out in plain plates and text to restyle; its **Game words** page
(a project's word map, format 5) shows the port's English words - the
deck's actions, the options' names and values, the categories - in the
theme's own language, and logos and text take **Shown when** conditions as
plates do. Presentation only: the deck reads the
polled input, never an event, so no screen's input changes.

**The mode select's names** (2026-10-02, the owner: a skin shows what the
plates say, not the port's internal names). `{mode}` stays the mode's own
name (`ez2_mode_name`: 10RadioMix); the mode select also sends, from the
port's text (build/text, in its language), `{mode.N}` for each mode N as
its plate says it ("10K COURSE"), its lines `{mode.N.a}` / `{mode.N.b}`
("10K" / "COURSE", b empty on TURNTABLE and CODENAME : VIOLET 2.5), the
shown one's `{mode.name}` (`.a`, `.b`), and the tabs' `{tab.N}` (LIGHT,
STANDARD, COURSE, CASUAL, SPECIAL - LÉGER, PARCOURS ... in French; two
players have the first four) and `{tab}` (title.c, kModeTextKey). Without
the port's text: the internal names and the English tabs.

**A skin's time in seconds** (2026-10-02, the owner: skins store
seconds; EZ2SKIN format 8). A skin runs on the game's clock, not as a
loop: its waves say every n seconds, its one-time changes happen n
seconds after the screen opens (or its timeline clip starts) - once, not
again every loop - its hits' shapes last n seconds and its blinks come
every n seconds. The library counts them from the scene's own opening
(the `elapsed` it already kept for plates' frames). A port with an older
library refuses a format 8 scene by name.

**Skins made in EZ2SKIN alone** (2026-10-02, SKIN-NATIVE-ROADMAP.md):
EZ2SKIN's format 6 adds folders (layers moved and shown as one), looks (a
layer that changes while something holds), pictures EZ2SKIN draws from
shapes or recolours, and text plates (words in a font, with the plates).
The port needs nothing new for them - the library draws them - but a
port with an older library refuses a format-6 scene by name and keeps
the classic screen, as for every newer format. Nuit de lune is made of
them: no script is left in the theme, every screen opens in EZ2SKIN
(skin start tab → The theme's scene) and saves back.

## 3. What else the port's own tools make interesting

* **A skin editor.** `.pvi` is already parsed (`ez2/pvi.c`, `scene/skin.c`);
  with 2.2 a skin ships as a mod pack.
* **Practice mode.** The judge and oracle are exact, so section looping, a
  hit-error bar, an offset calibration screen and a speed trainer are
  mostly UI - and the calibration screen is the first customer of 2.5's
  indications.
* **Replays and ghosts.** The oracle trace already captures per-stage input
  (`ez2/trace.c`); a replay file and a ghost score on the field are a small
  step from it.
* **A chart preview tool.** `tools/bmson2ez.py` converts; a checker that
  plays the result through `ez2judge`, shows note density and the chart's
  own windows (in 1/192-beat ticks, `ez2/score.c`) makes custom charts far
  easier to verify.
* **A course / radio channel editor.** The channel configs are data the
  original froze (`../../EZ2REWRITE/reverse-engineering/channel-configs`),
  so an editor is safe to build now and ships through 2.2.
* **A lamp show editor.** LIGHTS.md documents the layer; cabinet owners
  would use it.
* **Mod packs as a distribution unit.** A zip with the `mod.ini` of 2.2; the
  overlay refuses a pack built against different game data.
* **A two-way plugin channel, later.** PLUGINS.md parks this until parity,
  and that stays right. When it opens, the scene manifest is the safe
  vocabulary: a plugin may ask for a *named* screen with *named* strings
  and nothing else.

## 4. Constraints that carry over

* Every tool operates on the user's own data and **nothing it reads or
  writes may be committed** - the rule `tools/ez2asset.c` already states,
  and `../CLAUDE.md`'s handling rules for the original.
* The writers stay bit-exact against the library (2.1), so a modded clip is
  still a clip the original engine reads.
* This is EZ2PORT's tooling, not EZ2AC's; see `EZ2DECOMP/docs/DISTRIBUTION.md`.
* `port/` is owned by the port session (`OWNERSHIP.md`); requests from the
  decomp side still arrive in `REQUESTS.md`.

## 5. Design decisions - the owner, 2026-09-15

Settled in conversation on 2026-09-15; each is a rule the work above obeys.
Numbered as they were asked.

1. **A theme changes ART, LAYOUT, CLIPS and SOUNDS.** Not timers, not
   flow, not rules. The tick counts the roadmap made faithful stay in the
   code or in the flow file (2.5); a theme cannot make the port unfaithful
   by accident.
2. **Faithful mode is faithful.** `EZ2_FAITHFUL` (and an oracle run, which
   implies it) switches the whole overlay off: no theme, no HD textures,
   nothing but the game's own tree. A difference the oracle reports is
   therefore always the port's.
3. **The runtime format is the original's** - `.pvi`, `.str`, `.scr`,
   `.abm`, `.ssf` - **and JSON is the edit form** (2.1). A themed clip is
   still a clip the cabinet reads.
4. **The `.str` writer writes v148 only.** The 13 legacy files and the one
   ASCII file do not round-trip; the identity test excludes them by name
   and says so.
5. **The HD pack is a theme.** The three-layer precedence (mod, HD pack,
   game) collapses to an ordered theme list over the game tree; the pack
   is the first entry, textures only. `ezPathHdResolve` / `ezPathHdVideo`
   become the resolver's first layer rather than a special case.
6. **Themes live in `themes/` beside the port's `songs/` folder** - under
   `$XDG_CONFIG_HOME/ez2port/` (ez2/portcfg.h), one folder per theme,
   enabled and ordered from `settings.ini` - or picked on the TEST MENU's
   port settings page (THEME), which writes the same line.
7. **Four screens stay in C**: song select (and CV2's own select), result,
   name entry, test menu. Their logic is the game. A theme still replaces
   their art, layout, clips and sounds through the overlay; it cannot add
   or remove steps, rebind actions or insert a screen around them. Every
   other screen becomes a manifest (2.4) and a theme may restructure it.
8. **Text: a theme may change a plate's FONT, STYLE and PLACEMENT.** The
   strings stay with the language layer (TEXT.md); a theme never carries
   words.
9. **Anchors are the theme's too.** A manifest clip may set its widescreen
   anchor (WIDESCREEN.md section 4) for heavier theming, provided the
   per-element policy's invariants hold - a clip with no anchor set keeps
   the code's.
10. **CV2Mix is outside the theme scope** for now, and so is the in-game
    option panel (NEEDS-OWNER.md item M). Nothing here waits on it.
11. **A theme is a diff.** Any file a theme does not carry resolves to the
    next theme down and ends at the game's own file, by the same path and
    name. An empty theme is the original, so no sample theme ships and
    the repository never needs one.
12. **The unparsed `.pvi` sections are not this plan's.** They are being
    worked on separately and land as need arises (GAMEPLAY-AUDIT.md
    finding 10: ComboGauge, Effector, SpecialNote, PuzzleNote,
    ComboEffect, RubyKeyPanel, PlayerSide; RubyGauge is already drawn).
    The skin editor (section 3) shows what the parser reads and nothing
    else, so a field the port ignores is never offered.

### 5.1 Skins - the owner, 2026-09-30

* **S1. A skin replaces ALL of a screen's classic assets.** Not element by
  element: a skinned screen draws nothing of the classic skin. A skin that
  shows less (no score, no combo) is a stripped-down variant, the author's
  choice - the port does not check what a skin keeps. So the port sends
  EVERYTHING a classic screen shows, as data, and the skin decides what to
  draw of it (the classic manifests are the inventory).
* **S2. EZ2SKIN fully replaces ez2edit for skins.** ez2edit stays the
  classic / OG skin editor (clips, manifests, text plates, the composer).
* **S3. Scenes eventually replace the `.pvi` note skins.**
* **S4. The cabinet is not the gate.** A heavy scene is never refused: the
  frame budget governor's fallback at run time is enough, and the editor
  warns (the cabinet's GPU can be upgraded).
* **P1. Sounds come with the skin**: a skin supplies the files, the port
  keeps playing them on its own events. Scenes stay silent.
* **P2. The test menu is never skinned** - it is the operator's screen.
* **P3. Credits and coins are data like the rest**: a skin that leaves
  them out is a stripped-down variant (S1), even in coin mode.
* **P4. `[scene.skin]` is its own role**, not `[scene.background]` with a
  flag; a manifest with both uses the skin.
* **EZ2SKIN is desktop only** (2026-10-01): no web or phone build.
* **The song select's own rules** (2026-10-01, not skins but met while
  building one): player two joins on the mode select only while the
  cursor is on a mode two players can play (the two-player graph's) and
  keeps that mode - the original lets a START join anywhere and resets to
  5KeyMix, which faithful mode keeps; player two's option panel (START +
  key 3) needs player two seated; and, as the original, FX1 does nothing
  with a pedal down (a pedal held makes the buttons a code entry) and the
  white keys open the difficulty page only with FX1 and both STARTs up.
* **T1. A transition's timing follows the theme** (2026-10-01): the
  animation between two screens matters as much as the screens, so the
  way between screens (2.10) sets how long a screen takes to go out and
  to come in, and how long the gap shows alone between them, and the
  game's fades run that long - the screens wait for them. The one
  exception to rule 1; a length the theme leaves at 0 is the game's own,
  and faithful mode never loads the theme.
* **T2. Between screens, only loading** (2026-10-02): with a theme's way
  between screens, the time from one screen to the next is the theme's
  transition and the game's real loading. The classic waits that hold
  art on a timer between screens (the mode intro hold, the song's
  eyecatch, the mode intro between stages, the ranking's interlude) are
  not kept unless the theme skins them (2.10).

What does not change (section 5 above): the game's logic, timing (but
T1, T2) and rules stay in C and the port computes every position and moment - a skin
only draws; a skin never carries the game's words, it shows the ones the
port sends; faithful mode never loads a skin; the port stays C-only to
build, the library is optional, and a screen with no skin (or one that
fails) is the classic screen.

### 5.2 The Skin Tree - the owner, 2026-10-03

Asked with the Skin Tree sketch (SKIN-TREE-ROADMAP.md); each amends a
rule of section 5, and faithful mode still reads none of it.

* **R1. A theme may SKIP game screens** (amends decision 1), not only
  insert its own: `[skip.X]` in the flow file. A skip that leaves the
  session without something it needs names the default it uses (the
  mode select's `mode =`). The title (the credit gate), the song select,
  the play and the test menu are never skipped.
* **R2. A theme may pick a VARIANT of a C screen's step** (amends
  decision 7) from a list the port defines and tests - not a script. A
  new variant is new C, written when a modder asks for one.
* **R3. The first variant: no difficulty page.** The wheel already
  chooses the tier (B2 / B4, `m4458d0`), so with `[select] difficulty =
  none` a white key plays the cursor's song at that tier, as CV2Mix
  already does.
