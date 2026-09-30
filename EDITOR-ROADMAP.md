# The theming editor - roadmap (written 2026-09-17)

**RETIRED 2026-09-30:** the browser editor this plan built (tools/clipedit.py,
tools/editor/) is replaced by the native `ez2edit`; EZ2EDIT-ROADMAP.md is the
record from here on. The plan below is kept as it was written.


**Superseded going forward (2026-09-29):** the browser editor is to be
replaced by a native Dear ImGui program, `ez2edit` - see
EZ2EDIT-ROADMAP.md. This file stays the feature inventory it must match.

What to build, in order, to make `tools/clipedit.py` the editor a theme
author needs, with enough detail that each step can be done without the
history behind it. Read MODDING.md section 2.7 first (what exists and the
lessons), and section 5 for the rules a theme obeys: a theme changes ART,
LAYOUT, CLIPS and SOUNDS; never timers, flow, rules or words.

## Status (kept current as steps land)

| step | state |
|---|---|
| P. port-side prerequisites | DONE 2026-09-17: `ez2play --start`, `--shot-exit`, `--shot-draws`, `ezPlatformQuitRequested`, review.py covers every screen, theme text overlay |
| 1. screen composer | DONE 2026-09-17: tools/editor/screens.py, `/screen?screen=NAME` |
| 2. texture round-trip | DONE 2026-09-17: tools/editor/textures.py (`/download`, `/download.zip`, `/import`, `/reset`) |
| 3. flipbooks and video | DONE 2026-09-17: tools/editor/flipbooks.py (`/import-run`, `/still`, `/import-movie`, resets) |
| 4. text plates | DONE 2026-09-17: tools/editor/text.py, `/text`; `ez2asset plate` |
| 5. theme as an object | DONE 2026-09-17: tools/editor/themes.py, `/themes` |
| 6. scene parity | DONE 2026-09-17: boxes from the draw list, click / double-click, clip drop, thumbnails |
| 7. sounds | DONE 2026-09-17: `ez2_ssf_from_wav` / `ez2_ssf_write`, `ez2asset from-wav / to-wav`, tools/editor/sounds.py |
| 8. editor comfort | DONE 2026-09-17: copy/paste, layer reorder, multi-select group move, onion skin, ease |
| 9. show me in the game | DONE 2026-09-17: composer launch / original below / hold-to-compare; the clip editor's "on: screen [launch]" |
| O. optimisation pass (O1-O8) | O1-O4, O6-O8 DONE 2026-09-18; O5 (a guard, not a fix) TODO |
| Q. quality-of-life pass (Q1-Q8) | Q1-Q4, Q8 DONE 2026-09-18; Q5, Q6, Q7 TODO - see "Second round" below |

### P. What the steps needed from the port (landed first)

Reading the roadmap against the code turned up four things it assumed and
the port did not have:

* **`ez2play --start NAME`** runs one screen alone, round after round,
  until the window closes: warning, warningshort, title, mode, modeintro,
  gameover, ending, test, name, or any `screens/NAME.ini` (`--mode` picks
  the mode, default 5KeyMix). `--screen` never did this - it only filters
  which screen `take_shot` photographs - and `--frames 1` ENDS a run after
  one frame, so the "launch here" line the roadmap gave would have closed
  at once. Launch here is `--start NAME` with no `--frames`.
* **`--shot-exit`** quits as soon as the shot is written. Without it the
  title's shot only returned when review.py's 120 s timeout fired.
* **`ezPlatformQuitRequested()`** (platform.h): sticky, so a caller that
  re-enters a screen knows the pump already consumed the quit. Without it
  `--start test` restarted the menu forever after SIGTERM.
* **review.py covers every screen**, and its table is the one recipe
  source: `review.SCREENS` (args, shot skip, the screen name `take_shot`
  compares - interlude.ini calls itself `modeintro` - and the manifest
  file: `mode` is modeselect.ini, `name` is ranking.ini, `test` is
  testmenu.ini, `play` has none), `review.shot_cmd`, `review.manifest_of`.
  A manifest screen's natural shot is its LAST frame, black after the fade,
  so its recipe passes `--frames 90` (the shot is frame 89). Select, play
  and result come from an autoplayed 5KeyMix session (result in ~8 s).
* **The text loader reads a theme's `text/manifest.ini`**
  (`ez2_textspec_overlay`, TEXT.md section 3): restyles only.

And for any page that runs ez2play: SIGTERM ends it now, but keep a SIGKILL
fallback after a few seconds.

### Where the new pages live

**Test them all at once:** `tools/editor/selftest.py --root "<game root>"`
(a throwaway theme and config folder; 31 checks, about a minute).


`tools/editor/` - one module per step, each with a `handle(h, state,
method, url)` that clipedit's handler asks before its 404, and its page as
a string constant. `editor/common.py` holds what they share (`resolve_ci`,
`find_tool`, `read_ini` / `ini_merge` - an ini edited in place, comments
kept - `asset_info`, `run` with the SIGKILL fallback). clipedit.py stays
the server and the clip editor. The editor pages do not take `state.lock`
(they never talk to the persistent renderer).

### Step 1 as built

* **Hit boxes come from the port, not from the manifest.** `ez2play
  --shot-draws FILE` writes the shot frame's textured quads as JSON lines
  (texture game path, the clip that drew it - `ezDrawListTag`, set by
  `ez2_bga_clip_draw_at` - and the four corners). A role's box is every
  quad whose clip (clip roles) or texture (texture roles, drawn outside a
  clip) matches its path or pattern; an exact path wins over a pattern.
  The corners arrive as a strip or as P1..P4 depending on the draw site,
  so the server sorts them into outline order.
* **What `x = / y =` means depends on the role**, and the page says so:
  a NAMED texture role on the title / mode select is the absolute position
  (`screen_texture_xy`, defaulting to the code's own - the draw list's
  top-left + 1, the quad emitter's bias); a clip role, a manifest screen's
  role and the four C screens' path-keyed roles are an OFFSET from 0. A
  drag adds its delta to the current value, or to the drawn position for
  an absolute role that had none.
* Saves are merged into `<theme>/screens/<manifest>` with `ini_merge`;
  anything but `path`, `x`, `y` on an existing role is refused before it is
  written; a copy with no section left is deleted. Shots are cached per
  theme generation (bumped by every write) and cost 0.5 s (a manifest or C
  screen) to 8 s (result, through an autoplayed stage).
* A texture row takes a dropped picture through `/import` at the role's
  file.

### Step 3 as built

* A run is found from its first path (`/run?first=`): the numbered
  siblings in the game folder. Pictures (a zip, natural name order) or a
  video (the system ffmpeg, scaled to the frames' size) are resampled to
  the run's length, and EVERY size is checked before a frame is written.
  A 2 s clip became the title's 150 frames in 1.3 s.
* The still rewrites the layers of the clip whose texture lists are mostly
  the run (title.str: layers 1 and 2, the mirrored halves) to the one cell,
  `anim_type` 0, in the theme's `.str.json`, and proves it parses back.
* A movie is copied when ffprobe says h264/mpeg4/vp8/vp9 in yuv420p (what
  thirdparty/fetch-ffmpeg.sh builds the decoder with), else re-encoded to
  h264; the tree badges a `.spv` whose `.mp4` the theme holds.

### Step 9 as built

The composer's "launch here" runs `ez2play --theme --windowed` with the
screen's recipe minus `--frames` (an `--start` screen, or an autoplayed
session for select / result), replacing the previous one; its log is read
back (`/screen/launchlog`; ez2play's stdout is now line-buffered) so a save
reports "manifest: ... reloaded while the screen was up". "original below"
and "hold: original" compare. The clip editor's bar lists the screens that
reach the open clip (`/screen/of`), each a composer link and a launch.

### Step 4 as built

* `/text` lists every plate of the port's manifests (text/, not the
  build's copy) with its words in the settings' language; a plate's lines
  are edited as face / italic / colour / halo / x / baseline / cap / align /
  max width, the words shown and never editable.
* The preview is the loader's own renderer: `ez2asset plate TEXTDIR REL
  OUT.png [--scale N] [--lang L] [--base FILE] [--theme-text FILE]` - the
  edited lines go in as a scratch theme manifest, a `base =` plate is drawn
  over the game's texture, cleaned.
* Save writes only the lines that differ from the port's into the theme's
  `text/manifest.ini`, one section per plate, rewritten whole (repeated
  `line` keys); a key the plate does not show, an unknown face, a colour
  that is not rrggbb are refused before anything is written. Checked in the
  game: a song-select shot with the theme shows the restyled HOT tab.
* The picker marks plate textures with a "text" button.

### Step 6 as built

Not `ez2_bga_current`: the draw list already answers "which record drew
this". `ez2_bga_draw` tags each section's draws `scr:SECTION:RECORD:NAME`,
and `ez2bga --serve` gained `draws OUT.jsonl` (the last `frame`'s quads).
A scene's `/boxes` groups them by section; a click on the picture selects
the section and the record live at the tick, a double-click opens that
record's clip in the editor. The sections panel lists the scene folder's
clips with thumbnails, draggable onto a section row (a clip record at the
current tick), and the selected record shows its clip's thumbnail. A
record has no position, so there is nothing to drag on the picture.

### Step 7 as built

* The mixer plays 16-bit only, one or two channels (ezaudio.c
  `mix_into`), so `ez2_ssf_from_wav` converts rather than copies: PCM
  8/16/24/32-bit, float 32/64, WAVE_FORMAT_EXTENSIBLE, the first two
  channels of more; a compressed WAV is refused with a reason (tested in
  test_audio). Anything else a user drops (mp3, ogg, flac, ADPCM) goes
  through the system ffmpeg to PCM first.
* The tree's sound nodes play in the page (`/sound` serves a WAV,
  `ez2asset to-wav`), download, import, reset; the composer's sound roles
  take a drop and play.
* Checked in the game: a corrupt `start.ssf` in a theme drops the title's
  start sound, so the theme's copy is the one read - and that silence is
  now logged (`ezSoundLoad: FILE: reason`), which it never was.

### Step 8 as built

In the clip editor, all through `mutate()` (undo covers each):
* Ctrl+C / Ctrl+V (and buttons): a keyframe with its delta and tween flag,
  in localStorage with its texture's NAME - a paste into another layer or
  another clip finds that texture there or adds it.
* Layer rows drag to reorder (draw order); layer 0, the clear colour,
  stays first.
* Ctrl-click dots on the timeline, across layers, to gather them; dragging
  one moves all by the same frames (never before frame 0); Delete removes
  them all. (Shift-click already meant "add a key", so the gather is Ctrl.)
* "onion" in the bar: frame-1 and frame+1 at 30 % over the picture when
  paused.
* "ease to next" on a keyframe: the move to the next keyframe as N tweened
  pieces on an ease-in-out curve.

### Step 5 as built

* `/themes`: the themes folder (beside settings.ini, or the one the
  current theme sits in), which one the editor writes into ("edit"
  switches it live - both renderers restart, the tree and the shots are
  dropped, the open clip is re-read from the new theme) and which one the
  game plays ("play it" puts it first on settings.ini's `Themes=` line -
  added beyond the draft, since the editor is where a theme is chosen).
* The diff lists every theme file with what it stands for - a game file
  in any of its spellings (`.json` over `.str`, `.dds`/`.abm`/`.bmp`,
  `.mp4` over `.spv`, `.wav`/`.ssf`), a port manifest, text styles, a font
  - and flags an ORPHAN, a file that changes nothing (a mistyped folder).
  Reset removes one (never the card, never outside the theme).
* The card is edited in place; the data's GameVersion comes from the new
  `ez2asset gameversion ROOT --exe EXE` (what ez2play reads), and the page
  warns when the card would get the theme refused.
* Export zips the folder under its own name; import unpacks a zip that has
  a card into the themes folder under the zip's top folder, refuses paths
  that leave it, treats a folder of the same name in any case as the same
  one, and asks before replacing.

### What a drop may be (2026-09-17, after the first try)

`tools/editor/decode.py` is the one chain every drop goes through - the
tree's rows, the composer's role rows, the clip editor's picture drop:

1. **Pillow** - PNG, JPEG, WebP, AVIF, TIFF, TGA, BMP, GIF, PSD, ICO,
   JPEG 2000, DDS and the rest, animated ones included.
2. **`ez2asset png`** - the game's own `.abm` and a pack's `.dds`, so art
   moves between the tree, a pack and a theme by dropping the file.
3. **rsvg-convert / ImageMagick** for SVG (and PDF/EPS), RENDERED AT THE
   TARGET SIZE, so vector art lands sharp instead of resampled.
4. **ffmpeg** for any video it reads - every frame for a run, the first
   frame where one picture is wanted.
5. **ImageMagick** last, which picks up HEIC, JXL and whatever else the
   machine has delegates for.

A drop that decodes nowhere says which tools were tried and which are
missing, rather than "not a picture".

* **Several files, or a folder**, land in one drop: the page walks a
  dropped directory (`webkitGetAsEntry`) and posts multipart when there is
  more than one file; `common.read_upload` parses it. A zip still works,
  and in a zip or a folder a file named by its game path goes to that path.
* **A size that is not the game's** is still refused - but the message says
  how to scale it, and the page offers `contain`, `cover` or `stretch` and
  retries. 2x is still the pack's `.dds`. A video is scaled to the run's
  frames rather than refused (its shape almost never matches), and the
  message says what it was scaled from.
* **A movie role** takes any video, and also a run of pictures, encoded at
  `fps` (60 by default).
* A sound role already took anything ffmpeg reads; a dropped video works
  there too (its audio track).

### The clip editor's own drop (fixed 2026-09-17, from a user's GIF)

Dropping a GIF on the clip preview "made a single blank texture": the drop
went through clipedit's own Pillow-only `add_asset`, which took the first
frame, appended it to the layer's texture list and pointed the active key
at it - and Title.str's layers CYCLE 150 cells (`anim_type` 3), so one
more cell on the end is never seen. Now:

* the drop goes through decode.py like every other, so an ANIMATED file
  (GIF, APNG, animated WebP, a video) becomes every one of its frames,
  written as `<stem>0000.abm`.. and set as the layer's cells, with
  `anim_delta` = the source's own speed (it is CELLS PER TICK: 100 ms a
  frame at 60 Hz is 0.167);
* a drop on a layer that cycles asks whether to REPLACE its cells or add
  to them - one picture on a 150-cell layer is invisible otherwise;
* a drop on a layer that draws ADDITIVELY (blend 2/1 or 2/2, where black
  is the transparency) offers to key a white background out
  (`decode.key_white`, a border flood fill, so white inside the subject
  stays);
* the preview drop takes several files or a folder too.

**And the second report, "all the frames loaded but it plays a blank
still": two more.** ROW 0 IS THE CLIP'S CLEAR COLOUR - section_draw
(scene/bga.c, @0x403940) fills the screen with row 0's colour and draws no
texture from it - and layer 0 is what the editor has selected when a clip
opens, so an unaimed drop wrote its cells into the one row that cannot
show them and filled the screen with the new key's colour. The layer list
now says `Layer 0 (clear colour, not a sprite)` and a drop there offers a
new layer on top instead. THE CELL CYCLING LIVES ON THE DELTA KEY
(ez2/strplay.c: the frametype-1 key is what the player steps every tick;
the keyframe only sets state), so `anim_type` / `anim_delta` are written to
both - on a fresh layer the delta was left at 0 and the layer stood still.
Checked in the editor: the cells advance one per six ticks for a 100 ms
GIF, which is its own 10 fps.

### Dragging a sprite was 3 fps, and why (2026-09-17)

Every edit re-posted the clip and the renderer RE-OPENED it, re-reading and
re-uploading every cell: Title.str is 450 of them and **310 ms a frame**.
Three changes, measured on that clip:

* **A reload keeps the textures it already has** (`section_adopt_textures`,
  scene/bga.c): a cell whose layer, name and source rect are unchanged
  moves its handle to the new section. `ez2bga --serve` now treats `open`
  of the SAME path as a reload. **310 ms -> 5-8 ms**, and the picture is
  byte-identical to a fresh open.
* **A drag takes the playback shortcuts**: the JPEG (18 KB) instead of the
  1.2 MB BMP, no second round trip for the boxes (the dragged quad is moved
  locally), no property-panel rebuild. All of it is restored on mouseup.
* A 20-step drag now serves 18 frames in 428 ms, against roughly 3 a second
  before.

**And the reload was rendering BLACK all along.** `clip_reload` initialised
the player against a LOCAL `Section` and then copied the struct into place,
leaving `play.clip` - which strplay.h says must outlive the player -
pointing at a dead stack frame; it now uses `section_move`, which re-points
it (as the scene's own path always did). The editor never hit it because it
always did a full open; **the inspector's hot reload of a `.str` in a
running game did** - that is what a clip reloaded mid-screen was drawing
with.

### Found on the way

* **The mode select's countdown digits never loaded** (57b703b):
  `screen_texture_open` dropped the argument whenever the manifest named
  the role, so `Time_%d.bmp` was opened literally. Fixed in screens.c, both
  at open and in the hot-reload tick.
* **A card whose section is `[Theme]` was ignored entirely** -
  `ez2_theme_read_info` compared `[theme]` case-sensitively, and both
  clipedit.sh and gen.py write `[Theme]`, so every such theme showed its
  folder name and skipped the GameVersion gate. Now any case.
* Shots come at the window's size (1024x768 here), the draw list in canvas
  pixels (640x480); the page shows the picture at 640x480.

### Step 2 as built

* The export flags a texture ADDITIVE or MASK from the blends of the clip
  that draws it (`ez2asset stats` on the clip; `clip=` on `/download`, the
  tree's texture nodes carry it) or a `_m` / `_mask` name, and exports
  those unkeyed.
* Import checked by round trip: an unchanged export of a 24-bit texture,
  a mask and a 32-bit one re-imports pixel-identical to the game's.
* Writing one spelling removes the theme's other spellings of the same
  texture (a `.dds` beats an `.abm` in the same theme,
  ezPathHdResolve). `hdpack.write_abm24` is the bytes-only 24-bit writer
  (gen.py's needs numpy); clipedit's picture drop uses it too.
* An import clears the thumbnail cache and the tree, so badges and
  pictures refresh.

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
   which runs `review.shot_cmd` once and caches the BMP per screen and
   theme mtime; 640x480 like the clip preview). The manifest file of a
   screen is `review.manifest_of(name)`, not always `<name>.ini`. Right: the roles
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
   changed, with `path`, `x`, `y`, and MERGE into the theme's existing copy,
   never overwrite it - it may hold sections this page did not touch). The manifest reader is the port's, so
   verify with `./build/ez2play --theme DIR --screen NAME --shot` after
   a save (the route can run it and return the new shot).
4. **Swap.** A role row gets a "pick" button that opens the tree filtered
   to that kind; picking writes `path =`. A picture dropped on a role row
   goes through step 2's `/import` (not `/asset`, which always writes a NEW
   file beside the open clip and needs a clip open) into the theme at the
   ROLE'S game path (not beside a clip), so the swap is the file itself and the
   manifest needs no change.
5. **Live.** If ez2play is running with `--theme` on that screen, the
   manifest write is picked up within a frame by `screen_spec_tick`; add
   a "launch here" button that runs
   `./build/ez2play --exe ... --root ... --theme DIR --windowed --start NAME`
   (non-headless, no `--frames`, no `--auto`) so the author sees drags land
   in the real screen. (The first draft said `--select --screen NAME
   --frames 1`, which plays from the warning and quits after one frame.)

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

1. `/download?path=...` for one texture (`/export` is taken: it writes the
   open clip's binary `.str`): `ez2asset png --key-black` on the
   theme's file if present, else the game's, streamed as
   `image/png` with `Content-Disposition: attachment`. For a clip or a
   screen node: a zip (`zipfile`, stdlib) of every texture the node
   reaches (`gametree` children with `kind == "texture"`), laid out as
   `<game path>.png`, plus a `README.txt` naming which are ADDITIVE
   (black = transparent, no alpha: the clip draws them with blend 2/2 -
   the census `additive` flag, or `ez2asset stats` blends 2/2) and which
   are MASKS (`_m`, `_mask`, drawn 9/6: keep them black-and-white).
2. `/import` takes a PNG (or a zip of them) with their game paths and
   writes each into the theme in the FORMAT OF THE GAME'S FILE
   (`ez2asset info`: 32-bit -> `hdpack.write_abm32`, 24-bit -> flattened
   on black, `write_abm24`). Not "alpha varies -> 32-bit": the export keys
   black to alpha 0, so every unchanged 24-bit texture would come back
   32-bit. For the same reason an ADDITIVE texture exports on black
   (`--no-key`), not keyed. A `.dds` variant through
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
2. **Video -> flipbook.** With the system ffmpeg (`thirdparty/ffmpeg-7.1`
   is a source tree, no binary) decode a dropped mp4 scaled to the run's
   texture size, then pick N frames evenly over it, N = the run's length
   (the tree's `run` list). Not "decode at 60 fps": a layer's `anim_delta`
   holds each cell for several ticks, so 60 fps frames are not the cells.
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
before `text/` beside the executable. DONE (step P): a theme's
`text/manifest.ini` restyles lines by key; write only `line` entries for
plates the port's manifests have, with the plate's own keys. Preview: the port renders plates at load, so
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

## Also missing from the first draft

* **Widescreen anchors (decision 9).** DONE 2026-09-17. A clip or texture
  role takes `anchor = left | center | right | cover` (screenspec.h
  `EZ2_SCREEN_ANCHOR_*`, the platform's EZ_ANCHOR_* + 1; `canvas` refused -
  it is for fills), in the port's manifest or a theme's copy, named or
  path-keyed (`ez2_screen_role_anchor`). The handle carries it
  (`ez2_bga_clip_set_anchor`, `ezTextureSetAnchor`) and every draw of it is
  made under that anchor - a clip's layers together, so a plate and its
  mask stay aligned; a texture role anchors that texture only, so give its
  mask twin the same anchor. Applied at registration and in the hot-reload
  tick (`apply_anchor`, screens.c). Checked: `--wide 1` with
  `[clip.logo] anchor = right` moves the title logo into the right gutter.
  The composer has an anchor column and a "wide" toggle that shoots at 16:9
  (boxes off there - the draw list is in design space).

## Second round: the optimisation and quality-of-life passes (review of 2026-09-18)

Written after reviewing the nine steps against the real game
(`tools/editor/selftest.py` passes every check; the measurements below were
taken with the editor on a throwaway theme, `./clipedit.sh --no-browser
--port 8770 --auto-exit 900`, and timed with `urllib` from a script).
Every item says what was measured, what to change, where, and how to prove
it. Order (revised 2026-09-18 after re-measuring, see the notes in each
item): **O1, O2, Q1, Q2**, then O8, Q4, O3, O7, O6, then Q3/Q5/Q6/Q7, with
O5 last - its own measurement (19 ms) makes it a guard, not a fix. Keep `selftest.py` passing after each item and add a check when
the item is testable headless.

### O. Optimisation

**O1. DONE 2026-09-18. The thumbnail renderer must not hold the editing
renderer's lock.** Measured after: a burst of 12 clip thumbnails leaves
`/preview` at **6.0 ms** (382 ms before, on this machine's clips; 209
previews served during the burst against 13). `State.thumb_lock` is the
thumbnail process's own; the `/thumb` branch never takes `state.lock`.
selftest: "O1: a thumbnail burst does not stall the preview".
Measured: with a clip open, a burst of 12 clip thumbnails from the picker
(another tab) makes the clip editor's `/preview` wait up to 1,118 ms
(5 ms otherwise). Cause: `make_handler`'s `/thumb` branch does
`with state.lock: state.thumb(...)`, and `State.thumb` opens the clip in
its OWN process (`state.thumbproc`, tools/clipedit.py `State.thumb`) - the
lock is only there because `thumb` touches `state.thumb_open` and the
scratch cache. Change: add `state.thumb_lock = threading.Lock()` in
`State.__init__`, take THAT in the `/thumb` branch and inside `thumb`,
never `state.lock`. Then bound the burst: the picker page requests a
thumbnail per row as it scrolls into view (`IntersectionObserver` in
`PICKER`); serve them one at a time through the single thumb process, but
answer the browser's parallel requests without blocking `/preview`.
Prove: rerun the burst measurement (12 clip thumbs while posting
`/preview?frame=10` with an empty body in a loop): max under 20 ms. Add
a selftest check that times it.

**O2. DONE 2026-09-18. Invalidate the tree and the thumbnails
incrementally, and send the tree compressed.** Measured after: `/tree` is
**207 KB** gzipped (2,219 KB before) and a revalidation is **0.7 ms / 304**
with an `ETag: "tree-N"`; an import costs **6 ms** and drops **one**
thumbnail (its own); the tree re-badges in **22 ms** where it rebuilt in
1,024 ms. `gametree.theme_file_set` / `rebadge`, `State.manifest_stamp`
(a rebuild only when a manifest moved), `State.thumb_key` / `drop_thumbs`,
and `textures.invalidate(state, paths)`. selftest: four O2 checks. Measured: `/tree` builds in 1.0 s and is 2.2 MB of JSON,
sent uncompressed; EVERY import, save, reset, sound replace, theme switch
sets `state._tree = None` (tools/editor/textures.py `invalidate`,
sounds.py, themes.py, screens.py `touch`) and `invalidate` also deletes
the whole `scratch/thumbs` folder, so one imported texture costs a 1 s
rebuild and re-thumbnailing everything the author has scrolled past.
Change, in three parts:
  (a) `gametree.Builder` gets `rebadge(theme_files)`: walk the theme folder
      again (milliseconds - it is small) and set `node["theme"]` on every
      node whose `path` (or any of `run`) is in the new set, without
      rebuilding. `State.game_tree` keeps the built tree and calls
      `rebadge` when `_tree_dirty` is set; a full rebuild only on
      `/tree?refresh=1` or when a file under `screens/` (a manifest)
      changed - compare an mtime sum.
  (b) `textures.invalidate(state, paths)` takes the paths that changed and
      deletes only their thumbnails (`State.thumb`'s cache key is the path
      with slashes replaced - factor that into `thumb_key(path, big)` and
      use it in both places). A theme switch or import-zip may still wipe
      all.
  (c) `/tree` answers with `gz=True` (the `send` helper already gzips when
      the browser accepts it) and an `ETag: "<generation>"` header, where
      the generation is `state.tree_gen` bumped on every rebadge/rebuild;
      answer 304 to a matching `If-None-Match`. `PICKER.load()` keeps the
      last tree in memory and only re-renders on a changed ETag.
Prove: `/tree` second fetch under 20 ms and well under 300 KB on the wire;
after `/import` of one texture the picker shows the new `theme` badge
within a second and no other thumbnail is re-made (count the files in
`scratch/thumbs` before and after).

**O3. DONE 2026-09-18. Shots as PNG, not BMP.** Measured after (640x480
here): the title's shot is **295 KB of PNG** where it was 1,200 KB of BMP,
the hold-to-compare picture **88 KB of JPEG**, and looking at a screen
again is a **304 in 0.7 ms** - the page stopped stamping `&t=Date.now()`
on the URL, so the `ETag: "shot-NAME-themed-wide-fmt-GEN"` can do its
work. The BMP stays on disk (the draw list was taken against it) and the
converted copy is made once per theme generation beside it; the page also
revokes the previous object URL instead of piling blobs up. Without
Pillow the route sends the BMP as before.

(VERIFIED 2026-09-18, and DEMOTED: done after Q1/Q2.) Measured: `/screen/shot?screen=title` is a BMP of the
WINDOW's size - 3,072 KB at 1024x768, 1,200 KB at the default 640x480, so
the figure follows `settings.ini`, not the route. A CACHED shot already
answers in **1 ms** over localhost, so the bytes are not the wait: what
this buys is the browser's decode and the memory churn of holding two
multi-megabyte bitmaps, not latency. Change: in tools/editor/screens.py the shot route
(the branch that sends `image/bmp` with `gz=True`) converts the cached BMP
once to PNG beside it (`Pillow`, `optimize=False`). `ez2asset png` is NOT
an alternative - it decodes the game's `.abm`, and refuses a BMP outright
(checked) - so without Pillow the route keeps sending the BMP and serves that with `Cache-Control: no-cache` plus an `ETag` of
`(name, themed, wide, gen)`. Keep the BMP on disk: `--shot-draws` corners
are aligned to it and `Composer.boxes` reads it. The hold-to-compare
picture may be JPEG quality 90. Prove: the shot route under 400 KB for the
title; the composer's overlay boxes unchanged (selftest's boxes check).

**O4. DONE 2026-09-18. Persist the caches across launches.** Measured: a
second launch serves the same eight clip thumbnails in **30 ms** (443 on
the first) and the same title shot in **8 ms without running the game at
all** (1,516 ms). `tools/editor/cache.py` keeps them under
`<config>/ez2port/cache/editor/{thumbs,shots}` and each entry is keyed on
ITS OWN source, as the correction said: a thumbnail on the game path,
`big`, and the mtime and size of the FILE THAT ANSWERED (plus, for a clip,
the theme files beside it - its picture is drawn from the textures in its
own folder); a shot on the screen, themed, wide, format and a stamp of the
WHOLE theme, because any art a screen draws changes its picture. Nothing
needs invalidating by hand any more - a changed file simply has a new key,
so `State.drop_thumbs` is now a documented no-op - and the cap is by
BYTES, oldest first, at startup (checked: a 100 KB cap on a 464 KB cache
freed 442 KB and took the oldest first). The selftest pins that an import
re-makes its own thumbnail and leaves the others byte-identical.

**O4 (original note).** Measured: `State.scratch`
(`tempfile.mkdtemp`) is removed at exit (`main`'s `finally`, and the
SIGTERM handler), so every launch re-thumbnails and re-shoots. Change: a
cache root `<config>/ez2port/cache/editor/` (use `themes.cfg_dir()`),
holding `thumbs/` and `shots/`; the scratch folder keeps only the
per-session preview files. KEY EACH ENTRY ON ITS OWN SOURCE, not on the
theme: a thumbnail is mostly of GAME art, so a theme-wide key would serve
a stale picture after the game data changed. A thumbnail's key is
`sha1(game path, the resolved file's mtime and size, big?)` - the file the
theme's overlay actually answered with - and a shot's is
`(screen, themed, wide, sha1 of the theme's screens/ and the manifests'
mtimes)`. Cap by BYTES (sum the files at start, delete oldest first over
~512 MB), since a count says nothing about a folder of 3 MB shots. Prove: launch, open
the picker, scroll; quit; launch again: thumbnails appear with no
`/thumb` taking more than 5 ms (log them).

**O5. Batch the remaining spawns.** `common.asset_info` spawns
`ez2asset info` per file and has five callers (`grep -n "asset_info("
tools/editor/*.py`); `ez2asset info` accepts many files in one call (one
line each, `NAME  abm  WxH  Nbpp  ...`). Add `asset_infos(asset, paths)
-> {path: (w, h, bpp)}` and use it wherever a loop calls the single one
(the composer's roles, the zip export, the run check). Prove: the
composer's `/screen/roles?screen=select` (100 roles) stays under 20 ms
and `strace -f -e execve` during it shows one `ez2asset` process, not
many. (Measured today: 19 ms, so this is a guard, not a fix.)

**O6. DONE 2026-09-18. Pages as static files.** The six page constants are
files under `tools/editor/static/` - `clip.html` (536 lines), `tree.html`,
`screen.html`, `text.html`, `themes.html` and `ui.js` - served by
`common.send_page` (mtime ETag, so editing a page is a browser reload and
an unchanged one costs a 304) from a `/static/` branch that refuses
anything with a slash in it (checked: `/static/../clipedit.py` is a 404).
clipedit.py is **753 lines** where it was 1,331, and screens.py 470 where
it was 644. No build step, no bundler, no dependency - and a linter is
possible at last: `node --check` on every page's script block, all six
clean. Checked in the browser: the clip editor still drags a sprite, the
themes page lists, the text page renders a plate.

**O6 (original note).** `PAGE` (513 lines) and `PICKER` (153) in
tools/clipedit.py and the `PAGE` constants of screens.py (167), text.py,
themes.py are JavaScript inside Python strings: no linter, no
highlighting, and clipedit.py is 1,331 lines. Move each to
`tools/editor/static/<name>.html` (one file per page, CSS and JS inline
in it is fine) and serve them from a `/static/` branch with
`Cache-Control: no-cache`; the route that returned the constant returns
the file's bytes. Nothing else changes: no build step, no bundler, no
framework. Then run a linter once (`npx eslint` is not a dependency; use
`node --check` on the extracted script blocks, or just the browser
console) and fix what it reports. Prove: selftest passes unchanged; the
pages render identically (the review screenshots).

**O7. DONE 2026-09-18. The self-test in CTest and check.sh.** `ctest -R
editor_selftest` runs it in **3.45 s** and check.sh reports it with the
rest. What it took: `--quick` (skip what runs the game for a picture, and
the flipbook imports that write 150 `.abm` each - 51 s becomes 3.5), a
split of the run into `run`/`run_rest` so quick mode can stop before the
flipbooks and still check everything after them, `--build DIR` so it drives
the tree CTest built rather than whatever `build/` holds (`find_tool`
takes `EZ2_EDITOR_TOOLS`), a free port (CTest runs tests in parallel and
two editors cannot share 8799), and exit **77** - the CTest skip - when
the game data, Pillow or ffmpeg is missing rather than a failure. Checked
both ways: with `EZ2_ROOT` it passes, without it the suite says
"editor_selftest (Skipped)".

Two things the first attempt got wrong, both caught by running check.sh
rather than ctest alone:
* **CMake's `find_package(Python3)` picked the wrong interpreter** - a
  `~/.local/bin/python3.11` with no Pillow, ahead of the `/usr/bin/python3`
  that has it - so the test skipped itself on every run while claiming to
  be there. CMakeLists now ASKS each candidate whether it can `import PIL`
  and takes the first that can.
* **It must not run in the cross build.** check.sh runs the whole suite a
  second time as Windows binaries under wine; the editor is a HOST tool and
  a Linux python driving `.exe` tools directly cannot work. `if(NOT
  CMAKE_CROSSCOMPILING)`.

**O7 (original note).** Add to CMakeLists.txt beside
`title_screen`: `add_test(NAME editor_selftest COMMAND python3
${CMAKE_CURRENT_SOURCE_DIR}/tools/editor/selftest.py --root $ENV{EZ2_ROOT}
--build ${CMAKE_CURRENT_BINARY_DIR})` with `SKIP_RETURN_CODE 77` and the
same `ENVIRONMENT` line; make selftest exit 77 when the root is missing,
when Pillow or ffmpeg is absent (it needs both: the format checks and the
video ones), or when `EZ2_SKIP_IF_ABSENT` is set and the data is, and take
`--build` so it finds the tools in the tree CTest built (check.sh builds
`build-check/`, the launcher `build/` - the staleness trap in
ez2port.sh's comment). Give it a `--quick` that skips the ez2play shots
(the 8 s result run) for a 20 s variant, and use that in CTest. Prove:
`./check.sh` with EZ2_ROOT set runs it and reports it.

### Q. Quality of life

**Q1. DONE 2026-09-18. Launcher and lifetime.** Seen: a second `./clipedit.sh` fails with
"Address already in use" (the first is still up); `--auto-exit 30`
(clipedit.sh's last line) kills the server 30 s after the last tab
closes, so an author who closes the tab to look at something and comes
back finds a dead link. Change: (a) clipedit.sh probes
`http://127.0.0.1:$PORT/theme` first; when it answers, open the browser
there and exit 0 (`xdg-open`, or print the URL with `--no-browser`);
(b) raise the idle exit to 600 s; (c) every page's ping loop notices a
failed `/ping` and shows a banner "the editor has ended - run
clipedit.sh again" instead of silently failing (a `#gone` div, red, at
the top; `PICKER`, `PAGE` and the three editor pages all have the
`setInterval(...fetch("/ping")...)` line to hook). Prove: launch twice,
the second opens the same page; close every tab, wait 30 s, reopen the
URL: still there.

**Q2. DONE 2026-09-18 (with Q8). Drafts and backups.** Today a crash or an accidental tab close
loses everything since the last Save (`onbeforeunload` only warns). A clip
doc is 10 KB even for Title.str's 450 cells (measured), so a draft per
clip in `localStorage` and a 200-deep undo stack are both cheap.
Change: (a) in `PAGE`, after every `mutate()` (and the drag handlers that
set `dirty=true` directly) write `stripped()` to
`localStorage["draft:" + path]` (debounced 500 ms); on `load()`, if a
draft exists and differs from the loaded doc, show a bar "unsaved draft
from <time> - restore / discard"; clear it on a successful save;
(b) on the server, `State.save` renames the previous `<path>.str.json`
to `<path>.str.json.bak1` (and bak1 to bak2, bak2 to bak3) before writing,
so the last three saves are recoverable; expose them on the themes page's
diff as "restore an earlier save". Prove: edit, kill the tab, reopen:
the restore bar appears and restores the edit; save three times, the
three `.bak` files exist and the oldest is the first save.

**Q3. DONE 2026-09-18. Remember state.** `ui:expanded` (the open branches,
keyed by the chain of names so a node keeps its place), `ui:recent` (the
last ten clips, a strip under the picker's bar) and `ui:lastclip` (a
"reopen last" button beside rebuild) on the tree page; `ui:zoom` and
`ui:panel` on the clip editor, where the panel is now draggable
(`resize: horizontal`). Checked in the browser: expand two screens, reload,
they are open; open a clip, it is in `recent` and reopenable; the zoom and
the panel width come back.

Two things worth keeping: the panel is a GRID COLUMN, so the remembered
width goes on `grid-template-columns` and not on the element (its own
width is not what lays the page out); and the width is read on
**mouseup**, not through a `ResizeObserver` - the observer never fired at
all while the page was in a hidden tab, which is exactly where a headless
check looks.

**Q3 (original note).** Nothing persists between opens: the picker
collapses, the clip editor forgets its zoom, the last clip is not
offered. Change: `localStorage` keys `ui:expanded` (the set of expanded
tree node paths, by `n.path || n.name` chained with the parents'),
`ui:lastclip`, `ui:recent` (the last ten clips, shown at the top of the
picker as a "recent" group), `ui:zoom`, `ui:panel` (the props panel
width, once it is resizable - a CSS `resize: horizontal` on `#props` is
enough). The launcher's `clipedit.sh` with no clip should open the
picker; a "reopen last" link on it opens `ui:lastclip`. Prove: by hand,
and a selftest that GETs the picker and finds the recent group markup.

**Q4. DONE 2026-09-18. Feedback.** The twelve `alert(...)` calls are gone
(the selftest greps every page for them now). `/ui.js` is one file the
five pages share - `notify(text, ok)` writes a toast at the bottom left (a
note fades after six seconds, an error stays until the next action and can
be clicked away), `busy(label, seconds)` a spinner at the bottom right
that counts up against the estimate, and `editorGone` the Q1 banner, which
had been copied into four pages. The composer's shot asks the server what
it will cost - `/screens` carries an `estimate` per screen (1 s for a
manifest or C screen, 3 for the title, 8 for select / play / result) - so
it reads "shooting select (about 8 s, 5 s so far)". The picker's rebuild,
the zip export, every import and the theme unpack show it too. The
`confirm(...)` dialogs stay.

**Q4 (original note).** Twelve `alert(...)` calls block the page (7 in
clipedit.py's pages, 3 in screens.py, 2 in themes.py: `grep -c "alert("`),
and the long routes give no sign of life: a composer shot of the result
screen takes 8 s, a tree rebuild 1 s, a video import seconds. Change:
one `notify(text, ok)` per page writing to the status line
(the `confirm(...)` dialogs STAY - an author must still acknowledge a
destructive action; only the notifications become the status line) (`#status` in
`PAGE`; add the same element to the other pages) with a 6 s fade for
errors kept until the next action; replace every `alert`. For the long
routes, a `busy(label, estimate_seconds)` that shows a spinner and the
estimate - the estimates are known per screen (`review.SCREENS` timings:
0.5 s manifest and C screens, 2.3 s title, 8 s select / play / result).
Prove: no `alert(` left (`grep`), and the composer shows "shooting result
(about 8 s)" while it waits.

**Q5. One header across the five pages.** (Ready to do: Q4 gave every page
`/static/ui.js`, and O6 made the pages themselves files - the header is a
fragment `ui.js` inserts, or an include in five small files.) Each page is its own island
(the picker, the clip editor, the composer, the text page, the themes
page share no navigation; `grep -c 'href="/'` finds one or two links
each). Change: a common header (theme name from `/theme`, links: tree /
screens / text / themes, and the "ended" banner of Q1) as one HTML
fragment served at `/static/header.html` and inserted by a two-line
script on every page - or, after O6, included by each static page.
Prove: every page shows the header and the theme name; the links work.

**Q6. Keyboard.** (Easier after O6: the handlers are in editable files, so
`SHORTCUTS = [[key, what, fn]]` can live at the top of each page.) The tree has no keyboard path: add arrow up/down to
move a highlight through the visible rows, right/left to expand or
collapse, Enter to open, `/` to focus the filter, Escape to clear it; the
clip editor already has arrows / space / Delete / Ctrl+Z / Ctrl+Y - add
`?` on every page to show a shortcut sheet (a fixed div listing them,
generated from one table so it cannot drift). Prove: by hand in the
browser; the sheet lists what the keydown handler implements (keep both
in one array `SHORTCUTS = [[key, what, fn]]` and build the handler and
the sheet from it).

**Q7. Batch operations in the tree.** Export and reset are per row.
Change: Ctrl-click / Shift-click select rows (a `selected` class and a
Set of paths); a small bar appears with "export N as zip" (the existing
`/download.zip` takes a list) and "reset N" (loops `/reset`, with one
confirm naming the count). Prove: select three theme-badged textures,
reset: the three theme files are gone, the badges cleared, nothing else
touched (selftest can do this on its throwaway theme).

**O8. DONE 2026-09-18. Open a clip's cells as they are needed.** Measured
after: `open` of Title.str is **0.1 ms** (730 ms before), its first frame
11.5 ms (it loads the two or three cells that frame draws) and the next
3 ms; an ordinary clip thumbnail is **6 ms** where it was the whole
flipbook. `tex[]` is now SPARSE - an unloaded cell is 0, `cap` is the
bound everywhere (`draw_blit`, `free_section`, the offsets walk, the
adoption), and `count` means only how far the sequential filler has
walked. `load_cell(dir, over, s, L, t)` loads one cell by index;
`section_ensure_cells` loads what the rows are about to draw and the draw
steps one more in behind itself. Scenes keep their own prefetch.
`ez2_bga_clip_load_all` is there for a tool that asks "does this clip
RESOLVE?" (ez2bga --check), since "what did this frame need" is a
different question.

**AND THE BUG IT FOUND.** The five screen shots were compared pixel for
pixel against the eager build, and the title and mode intro DIFFERED: a
manifest's `cell.N =` override (`clip_store`) never set that cell's UV
rect - it had been inheriting `{0,0,1,1}` from the eager load that filled
the slot first. With nothing loaded there the UV was `{0,0,0,0}` and the
quad sampled nothing, so the mode plate ("5K ONLY") and the title's
version plate drew empty. `clip_store` sets the UV itself now. Worth
keeping in mind: the draw list said the texture WAS drawn, so only the
picture comparison caught it.

**O8 (original note).** Measured: the first open
of Title.str costs **~730 ms** because every one of its 450 cells is read
and uploaded before the first frame is drawn - and `State.thumb` makes the
thumbnail process do the same for EVERY clip it is asked about, which is
the real reason a thumbnail burst costs a second (O1 stops that stall
reaching `/preview`; it does not make the thumbnails cheap). The engine
already loads a cell at a time - `section_load_step`, which the scene's
prefetch drives - so the bare-clip API can too: open with the cells the
first frame wants, and step the rest in on later frames (the blit already
skips a cell that is not there yet, scene/bga.c). A thumbnail needs ONE
cell. Prove: `open` of Title.str under 100 ms in `ez2bga --serve`; the
O1 burst test with the cheap thumbnails under 100 ms total; the picture at
frame 40 identical to today's.

**Q8. DONE 2026-09-18 with Q2. An import is the destructive act, and it
had no undo.** Q2's `.bak`
rotation covers a clip's `.str.json`, but dropping a picture overwrites
the theme's texture with nothing kept, and "reset" only goes back to the
GAME's file - an author who imports twice cannot get their first import
back. Change: `textures.import_picture` (and the sound and run imports)
rotate the theme file the same way before writing, and the themes page
offers the same "restore an earlier save". Prove: import twice, restore,
the first import's bytes are back.

### What the backups mean elsewhere (decided while building Q2/Q8)

A `.bak1..3` sits beside the file it backs up, inside the theme, so three
other places had to agree with that: **reset** deletes a file's backups
with it (reset means "the theme no longer carries this"), the **export
zip** leaves them out (a theme is a DIFF - decision 11 - and a backup is
the editor's scratch, not part of it), and the **themes page** lists them
as `backup` with a "restore" button rather than as orphans. Restoring
reads the backup BEFORE rotating, or the rotation moves the file out from
under the copy - which it did, and the selftest now pins it.

### Measurements to reproduce before and after

    # the burst test (O1): with a clip open through POST /open, twelve
    # /thumb requests in a thread while POST /preview?frame=10 (empty
    # body) loops; report the preview's max ms.
    # the tree (O2): time GET /tree twice; size with Accept-Encoding: gzip.
    # the shot (O3): size of GET /screen/shot?screen=title.
    # the composer roles (O5): time GET /screen/roles?screen=select.

## What not to build

A browser-side renderer (the port's is the truth and 3 ms a frame). Any
editing of timers, phases or flow (decision 1 forbids it; the manifest
reader refuses those keys). Generated art inside the editor for now
(THEMEGEN.md is the separate pipeline; the manual tools make its output
fixable).

## Order and the milestone

1, 2, 3 and 9 first: after them, about a week, a complete visible theme is
possible without editing a text file. Then 5 (safety), 4, 6, 7, 8.
All nine landed 2026-09-17. The second round (O1-O7, Q1-Q7 above) is about
three days: O1, O2, O3, Q1, Q2 first.
