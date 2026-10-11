# Scene renderer - EZ2DEMOSCENE as the port's next-generation skin (design, 2026-09-30)

What it takes to draw the port's screens with EZ2DEMOSCENE
(<https://github.com/Roganis/EZ2DEMOSCENE>, the owner's loop/scene tool)
instead of - or on top of - the original's clips and skins, with the game
logic kept in the port's C core and feeding the renderer. Each step says
what to build, where, and how to prove it.

Read first: MODDING.md section 5 (the owner's rules a theme obeys),
LATENCY.md (why frame time does not move grading), PLUGINS.md (why the
existing plugin pipe is not this seam) and EZ2EDIT-ROADMAP.md step 7b
(the session already runs as a library inside another program).

## Status (kept current as steps land)

| step | state |
|---|---|
| 0. exported loops as theme videos | not started (needs no code) |
| 1. the spike: one scene behind the play screen | DONE 2026-09-30 on Linux and on Windows through wine, but the cabinet run (results below) |
| 2. game signals | DONE 2026-09-30 (the upstream half, live channels, is local: not pushed or PR'd yet) |
| 3. the play field as a scene | DONE 2026-09-30: the field, judgement bursts, the frame budget and the second player |
| 4. screens and menus | DONE 2026-09-30: every screen can have a scene (ranking and name entry in their side columns), with the menu state, the outcome, the game's words and scenes switched by the screen's page |
| 5. authoring: game preview inside EZ2DEMOSCENE | DONE 2026-09-30: recorded runs (`EZ2_SCENE_RECORD`, every screen) played back in EZ2SKIN's editor, screen by screen; ez2edit's composer adds a theme's scene and its live screen draws it behind the running screen |

What comes next - skins that ARE the screens, authored end to end in
EZ2SKIN - was SKIN-EDITOR-ROADMAP.md (finished: DONE-ROADMAPS.md).

## Why (the owner, 2026-09-30)

The clip formats (.str/.scr/.pvi) are the original's expressive ceiling:
2D quads, tweens, blend modes. EZ2DEMOSCENE already makes 3D scenes,
particles, simulations, text and post effects without code, and already
REACTS to music (kicks, hits, notes, a 16-band spectrum) through a signal
system. Driving that system from the game - judgements, combo, gauge,
lanes - instead of from an audio analysis gives a skin that answers the
player, not just the song. The owner wants the modularity of a renderer
that the game logic sits behind.

## What does not change (rules)

1. **The logic stays in C.** The scoring core is what the oracle proves
   against the original (7608 cases); the session machine, timers, flow
   and the four C screens' rules stay where they are. The scene renderer
   READS game state. It never writes it and never decides anything. This
   is MODDING.md rule 1 unchanged: presentation only.
2. **Faithful is faithful.** `EZ2_FAITHFUL` and oracle runs never load the
   scene library (MODDING.md rule 2). An oracle difference is still always
   the port's.
3. **No library, no change.** The library is optional and loaded at run
   time. A port without it, or with it but no scene named by the active
   theme, draws exactly as today: nothing is loaded and no GL call is
   added (see step 1's results for how that was checked).
4. **The port stays C-only to build.** No cargo in CMake. The library is
   built by the EZ2SKIN workspace (the fork, below), with its own
   toolchain.

The one rule that bends is MODDING.md rule 3 (the runtime format is the
original's): a scene is an `.ez2.json` project, which the cabinet's
engine never read. Scenes are an ADDITIONAL kind of theme file, named by
role in a screen manifest; the original formats stay the runtime form for
everything they already cover. (Owner decision O1.)

## Why EZ2DEMOSCENE fits (the evidence)

* **Its renderer is a pure function of a small context.**
  `Renderer::render(&Project, &EvalCtx, &RenderTarget)`
  (crates/ez_render/src/renderer.rs). `EvalCtx` (crates/ez_core/src/clock.rs)
  is a loop phase, a beat phase, the beat length and a `MusicFrame`. The
  port has every input: chart BPM, beat position from the audio clock
  (`ezAudioTimeMs`), and the judgement stream.
* **Its music sources are the extension point for the game.**
  `AudioSource` / `HitKind` (crates/ez_core/src/music.rs) - kick, bass,
  snare/hat/onset hits, melody note - feed any animatable value and the
  node graph's Drive nodes. Game sources become more entries in the same
  menus, so every existing feature reacts to play without new UI.
* **It already runs on OpenGL.** The desktop app offers a GL backend
  (crates/ez_app/src/gpu_choice.rs) and the web build runs WebGL2, where
  the compute-shader paths (GPU copies, swarms) fall back to the CPU. That
  is the path the port's GL 3.3 core context needs.
* **It has a gamma-encoded output.** `RenderTarget::display` is plain
  `Rgba8Unorm` holding display values (roadmap 0.1 there) - exactly what a
  GL_RGBA8 texture drawn by `ezDrawTex` expects. No colour conversion.
* **Licence.** Both GPL-3.0-or-later, so linking in-process is fine.
* **Grading is frame-rate independent.** LATENCY.md: input is judged by
  SDL's event timestamp against the audio clock. A heavy frame delays the
  PICTURE, never the grade. Feel still matters (the port renders in
  0.3 ms today), which is why step 1 measures and step 3 adds a budget.

## The shape

    +---------------------------- ez2play (C) ---------------------------+
    |  session machine, scoring core, screens (unchanged)                 |
    |        |  per frame: clock + signals + events (+ snapshot, step 3)  |
    |        v                                                            |
    |  scene/scenehost.c --dlopen--> libez2embed (.so / .dll, Rust)       |
    |        |                         wgpu GLES backend ON THE PORT'S    |
    |        |                         GL CONTEXT, renders a Project,     |
    |        |                         copies `display` into ...          |
    |        v                                                            |
    |  an EzTexture the port owns  --ezDrawTex-->  the screen             |
    +---------------------------------------------------------------------+

### Where the Rust side lives: EZ2SKIN

(The owner, 2026-09-30.) Serving a rhythm game would specialise
EZ2DEMOSCENE and pull it off its aim - a tool for seamless loops, where a
loop is a pure function of its phase - so the skin work lives in a fork:
**`Roganis/EZ2SKIN`** (private), cloned at `../ez2skin` with two remotes,
`origin` = EZ2SKIN and `upstream` = EZ2DEMOSCENE. Upstream is merged in
whenever it gains something; every new effect there is skin material.

**Upstream is final (the owner, 2026-09-30, later).** EZ2DEMOSCENE's
`main` at its PR #20 (`da9c897`) is its last state; everything it gained
since the fork branched is merged into EZ2SKIN (201bb58), and EZ2SKIN is
the only line of development from here. Core changes go straight into the
core crates; the `upstream` remote stays for reference. EZ2-specific code
still lives in its own crates (`ez_embed`, `ez_game`) to keep the tool's
code and the game's apart. GitHub Actions is off on EZ2SKIN: the
inherited workflows publish (Pages, releases, the Android build).

What that final upstream brought for skinning (see the needs table):
one-shot ramps (need 4), numbers in text whose values are ordinary
animatable values - so a `{0}` can follow a live channel such as
`Combo count` (need 10) - screen projection and logos that follow 3D
layers (need 7), GIF and video textures (need 11, from files), and lazy
pipelines: the library opens in 19 ms instead of ~200 (need 16).
Live copies (step 3) went into EZ2SKIN only; its upstream branch
`feature/live-copies` was never proposed.

### The library: `crates/ez_embed` in EZ2SKIN

A `cdylib` beside ez_core/ez_render. It lives in the fork, not in the
port, because it depends on ez_render's internals and must move with
them. The port carries only the C header and the loader.

Output name `ez2embed` (`libez2embed.so`, `ez2embed.dll` - not
`ez2scene`, which is already the port's CMake library of the BGA
renderer), built for
`x86_64-unknown-linux-gnu` and `x86_64-pc-windows-gnu` (the port's Windows
build is mingw-w64, WINDOWS.md; the gnu target matches it).

### The C ABI (port: `scene/ez2embed.h`)

One exported symbol, a versioned function table, so the port can refuse a
library it does not understand instead of crashing on a missing symbol:

    (a quoted block of the reconstruction is left out of this copy)

Rules for the table: append-only within an ABI; `size` lets the port
read only the fields it knows; every entry is `extern "C"` and wrapped in
`catch_unwind` - a Rust panic becomes an error return, never an unwind
into C.

### The GPU seam

Plan A (spike step 1 proves or kills it):

* `host_new` builds a wgpu `Instance` for `Backends::GL` and an adapter
  over the EXISTING context with `wgpu::hal::gles::Adapter::new_external`,
  given `SDL_GL_GetProcAddress` from the port (platform call
  `ezPlatformGLGetProc`). The device is asked for no more than the
  adapter has (`Limits::default().or_worse_values_from`), as the
  EZ2DEMOSCENE app does.
* The port allocates the target as a normal `EzTexture`
  (`ezTextureFromPixels` of the scene size) and passes `ezTextureGL`'s
  name. The library wraps that name with `hal::gles::Device::texture_from_raw`
  + `create_texture_from_hal` (cached per name/size).
* `render` = `Renderer::render` into its own `RenderTarget`, then
  `copy_texture_to_texture(display -> wrapped)`, submit, and return with
  the port's context still current.
* GL state is shared both ways, and each side restores what IT assumes:
  * wgpu leaves its program, read framebuffer, viewport, a sampler object
    on unit 1 and blend off behind it. The port re-issues its own after
    every call (`ezPlatformGLStateReset`: framebuffer, viewport,
    capabilities a 3D renderer turns on, blend, clip, program, VAO,
    pixel store, samplers on its two units, texture stages).
    gl_platform.c caches state only in its g_ variables, so the reset is
    re-issuing what they say.
  * wgpu-hal binds its ONE vertex array object when the device opens and
    never again. After the port binds its own, wgpu's next draw rewrites
    the PORT'S attribute layout and every port quad after it reads the
    wrong buffers - a black screen. The library records wgpu's VAO at
    `host_new` and binds it on entry to every call (`Host::enter`). This
    is why the fix is in the library: only it knows wgpu's assumptions.
* The picture is drawn like any textured quad in the port: combiner 0,
  texture on stage 0, blend ONE/ZERO (`ezDrawTex` does not bind - the D3D
  shape; forgetting that drew the scene white).
* wgpu reports validation errors through a callback, not return values.
  The library keeps the first one and fails that `render`, so a scene
  using a pipeline this GL cannot build falls back instead of drawing
  nothing forever.

Plan B if A fails (wgpu's GL backend refusing a 3.3 core context, or
state it cannot share): the library renders with its OWN device
(Vulkan/DX12) and the port imports the picture through
`GL_EXT_memory_object` (fd on Linux, NT handle on Windows).

Plan C, always available: `Readback` (already in renderer.rs) into
`ezTextureUpdate`. One frame late and ~1 MB/frame at 640x480, 8 MB at
1080p - fine for a background, not for a play field.

### The clock

* **In a song:** `beat` from the chart's tempo map at the display clock
  (`ez2_tempo_tick_at_ms_f / chart_beat()`, the same tick the scroll uses).
  The library sets `EvalCtx.phase = fract(beat / loop_beats)` and
  `beat_phase = fract(beat)`, so a 4-bar scene cycles once every 4 bars of
  THIS song, on the beat. The loop guarantee does not matter live, but it
  keeps holding - a scene is still exportable as a video.
* **Outside a song** (menus, AND the ready count, when the chart's clock
  stands still): the scene's own BPM on a free clock (`dt_ms` from the
  wall clock). When the song starts the library joins the chart's beat a
  WHOLE number of beats on from the free one, so the scene neither jumps
  back nor loses the beat.

### Game signals (step 2)

Built as it was split between the two repositories:

* **Upstream, generic: live channels** (EZ2DEMOSCENE `ez_core::channels`).
  A project declares named channels (*Timing & music -> Live channels*),
  each a **value** or **hits**; any value links to one in its 🎵 row as it
  would to the kick (`AudioSource::Channel(n)` / `ChannelHit(n)`), and
  the signal graph's Wave node gets them the same way. A host feeds them
  through `ChannelInput` (`set` / `hit` / `advance`) and
  `EvalCtx::with_channels`. They answer with or without music; exports see
  them silent, so an export stays repeatable. The editor tries them with a
  slider or a hit button per channel. Links name a channel by POSITION and
  hosts find it by NAME; removing one re-numbers every link.
* **Fork, the game's vocabulary: `crates/ez_game`** in EZ2SKIN - the one
  list of names and ids:

  | values (`EZS_SIG_*`) | id | hits (`EZS_HIT_*`) | id |
  |---|---|---|---|
  | Combo (combo / the chart's notes) | 0 | Kool | 0 |
  | Combo count | 1 | Cool | 1 |
  | Gauge | 2 | Good | 2 |
  | Progress (start 0, last note 1) | 3 | Miss | 3 |
  | Rate (100 % = 1) | 4 | Fail | 4 |
  | Keys held (share of keys down) | 5 | Judgement (any) | 5 |
  | Lane 1 .. Lane 16 (held 0/1; 11..16 appended 2026-10-11) | 16..31 | Key press | 6 |
  | | | Combo break | 7 |
  | | | Combo 100 | 8 |
  | | | Stage clear | 9 |
  | | | Stage failed | 10 |

  A scene hears a channel only by declaring it, name and kind; ids are
  only ever appended. `ez_game::channel_defs()` is the whole list as a
  project declares it.
* **Port: `scene_feed` in play.c**, once a frame after the frame's
  judgements, before the scene draws. It COMPARES the score with last
  frame's instead of hooking the seven judgement sites: a `counts[]` that
  went up is a hit of that kind, the combo falling is a break, a lane
  going down is a key press, `stage_failed` rising is a failed stage.
  Player one only (a second field is step 3's).

Precision: a hit counts at the frame it is sent in, and several of one
kind in a frame (a chord) are one hit. `hit` carries the lane and song
time for when per-lane hits need them.

### Where scenes are named

A screen manifest role, resolved through the theme overlay like any file:

    ; themes/<name>/screens/play.ini
    [scene.background]
    file = scenes/neon-arena.ez2.json
    size = 1280x960            ; render size; drawn stretched to the canvas
    layer = under_bga          ; under_bga | over_bga | replace_bga

Assets a project references (models, pictures) are relative to the
project file, so a theme carries `scenes/` as a folder. An `.ez2pack`
(zip) is accepted too.

### Safety on a cabinet

* A scene that fails to open, panics, or errors in `render` is disabled
  for the rest of the session and the screen falls back to its C drawing.
  Logged once.
* A GPU hang cannot be caught in-process. That is the price of in-process
  rendering (PLUGINS.md's out-of-process argument does not survive a
  per-frame texture); the cabinet therefore runs scenes only when the
  theme asks AND `settings.ini` has `Scenes=1` (owner decision O3).
* Frame budget: the host measures each `render` call. Step 3 adds a
  budget: over it, the scene renders at half rate (the last texture is
  redrawn in between) before it is dropped.

## Step 1 results (2026-09-30, this machine)

**Plan A holds.** wgpu 30's GL backend runs on the port's own context;
the picture never leaves the GPU. Neon Arena, Synth Sunset, Retro Tunnel
and Sunbeam Peaks draw behind 5KeyMix `babydance` with the play field,
plates and options panel over them unchanged.

Machine: desktop GPU. SDL gives the port
a **4.6 core** context here (it asks for 3.3; Mesa answers with the
highest), so wgpu has compute shaders on it.

`render` cost with the GPU waited for on both sides (`EZ2_SCENE_TIMES=2`,
glFinish), mean over two-second windows of play:

| preset | 640x480 | 1280x960 |
|---|---|---|
| Synth Sunset | 0.78 ms | 0.94 ms |
| Retro Tunnel (raymarched) | 0.73 ms | 0.96 ms |
| Neon Arena (bloom, particles) | 1.02 ms | 1.70 ms |
| Sunbeam Peaks (volumetric clouds) | 1.84 ms | 3.04 ms |

Without the wait (how it runs in play) the CPU side is ~0.6 ms. Opening
the library and the device with every pipeline: ~200 ms, once.

Proven:

1. **Beat.** The chart's beat reaches the scene: 3.14 -> 6.85 over two
   seconds of `babydance` = 111 BPM, the chart's. Shots at frames 100 and
   300 of the ready count differ everywhere (the free clock runs).
2. **No scene, no change.** Without `EZ2_SCENE` nothing is loaded and the
   only new code on the path is `scene_drew = 0` and a false condition;
   with `EZ2_SCENE` but no library, one log line and the BGA as before.
   (Play shots are not reproducible run to run - the unpaced loop - so
   this is argued from the code plus check.sh, not a byte compare.)
3. **Fallback.** PSX Crypt's first frame hits the pipeline below; the
   render fails, the port logs `render failed ... drawing without it` and
   the BGA comes back for the rest of the stage.
4. **Windows.** The library cross-builds for `x86_64-pc-windows-gnu`
   (29.6 MB, imports only system DLLs incl. opengl32, one export
   `ez2embed_api`), and check.sh's mingw `ez2play.exe` loads it under
   wine: Neon Arena behind babydance, 0.87 ms a render, 226 ms to open.
   On the way: making wgpu's GL INSTANCE on Windows opens a hidden WGL
   context of its own and leaves the thread with none current, so glow's
   first `glGetString` returned null (a panic, caught). The library saves
   the host's context and DC before the instance and makes them current
   again after (`wgl_current`). Not yet run on the cabinet.
5. **check.sh** with the game data: Windows half 103/103; native 105/107,
   the two failures being `bga_video` and `video_decode`, which want
   `video/11alegend/11alegend.spv` - absent from the Documents game tree.
   Both pass against `/path/to/Final EX`, which has it.

Found and fixed (EZ2DEMOSCENE PR #17, and in EZ2SKIN's main):

* **`retro_up.wgsl` did not compile on GL.** It sampled a
  `texture_depth_2d` with a plain sampler; naga writes every depth texture
  as a GLSL `sampler2DShadow`, so that became
  `textureLod(sampler2DShadow, vec2, ..)`, which no GL or GLES compiler
  takes. The retro-resolution presets (PSX / N64 / Saturn / Quake / Mode 7)
  fell back to the BGA here. The depth is now bound as an unfilterable
  float texture; PSX Crypt and Mode 7 Circuit draw in the port (0.77 ms),
  and every retro preset matches its golden image on llvmpipe's GL.
* Its shader test now compiles the GLSL (ES 3.00 and desktop 3.30) with
  glslangValidator when installed, which also caught `logo.wgsl`'s `gl`
  coming out as the reserved `gl_1`.
* Not ours, noted: on llvmpipe's GL six non-retro presets differ from the
  (Vulkan) goldens - Vector Valley and C64 Title (its backdrop), Stormy
  Lake, Lava World, Sunbeam Peaks, Club Spotlights. Before the fix the GL
  run could not start at all, so there is no before to compare with.

## Steps

### 0. Exported loops as theme videos (no code)

`ez2demoscene --export "<preset>" loop.mp4 --size 1280x960 --fps 60` and
place the file where a theme's movie resolves (`ezPathHdVideo` walks the
theme list). Proves the LOOK on the cabinet today. Limit: no reaction to
play, fixed tempo.

### 1. The spike: one scene behind the play screen

Build:

* EZ2SKIN (then still a branch of EZ2DEMOSCENE): `crates/ez_embed` with `host_new`, `host_free`,
  `scene_open` (a project file or a preset name), `set_clock`, `render`,
  `last_error`. No signals yet.
* Port: `scene/ez2embed.h` (the ABI), `scene/scenehost.[ch]` (dlopen /
  LoadLibrary, ABI check, one host per context, the texture, fallback on
  error), `ezPlatformGLGetProc` + `ezPlatformGLStateReset` in
  gl_platform.c, and ONE call site: the play screen draws the scene under
  the BGA when `EZ2_SCENE=<project or preset>` is set (no manifest yet -
  the environment keeps the spike out of the theme format).

Prove:

1. A preset draws behind 5KeyMix play on Linux, beating in time with the
   chart (`--shot` at two beat phases).
2. Without `EZ2_SCENE`, `--shot` output is byte-identical to a build
   without the hook; check.sh passes unchanged.
3. Frame time of `render` for three presets (a cheap one, a mid one with
   bloom, a raymarched one) at 640x480 and 1280x960, on this machine;
   written into this file.
4. Plan A holds (or the reason it does not, and B/C measured instead).
5. The library cross-builds for `x86_64-pc-windows-gnu`. (Running it on
   the cabinet is the owner's, like every cabinet day.)

### 2. Game signals

The signal enum, `set_signal` / `hit`, the "Game" sources in
EZ2DEMOSCENE's menus, and the port feeding them from the session (the
judgement sink, the gauge, the lane state). Prove: a preset flashing on
KOOL and scaling with combo, shot at chosen ticks of a recorded play.

**Results (2026-09-30).** EZ2SKIN's `assets/ez2/game-demo.ez2.json` is
Neon Arena answering the game: bloom on every KOOL, the camera 25°
closer at a full combo, a colour split on every MISS.

* Deterministic: `cargo test -p ez_game` renders it at ONE moment of its
  loop four ways - nothing fed, just after a KOOL, a full combo, just
  after a MISS. Mean luma 26.2 quiet -> 32.2 after a KOOL; mean
  difference from quiet 28.9 at a full combo, 4.4 after a MISS; nothing
  fed twice is the same picture. The sheet: `target/ez2/game-demo-sheet.png`.
  (Chosen over shots at ticks of a play: a shot lands on a wall-clock
  frame, so two runs never compare the same moment.)
* Live: autoplay `babydance`, `EZ2_SCENE_TIMES=1` - the scene hears all
  27 channels; every two seconds of play carries its KOOLs (4 to 8) and
  the combo climbs 2, 6, 13 .. 137 with the gauge full.
* check.sh: 107/107 native against the Final EX tree (nothing skipped
  for missing data).

### 3. The play field as a scene

The port sends a per-frame SNAPSHOT of what the faithful renderer would
draw: visible notes (lane, time to judge line, type, long-note span),
lane states, judgement pops, gauge, score, combo. On the EZ2DEMOSCENE
side, a new copy layout "from game data" places any shape per note, so a
note can be a gem, a model or a sprite, with every material and effect.
The faithful note drawing stays the fallback and the reference. Adds the
frame budget. This is the step where the renderer stops being a
background and becomes the skin.

**Built (2026-09-30)**, split as the fork's rules say:

* **Upstream, generic: live copies** (EZ2DEMOSCENE branch
  `feature/live-copies`). `Instancer::Live { stream, size, preview }` is a
  copy layout another program places every frame: a host that owns the
  project calls `Project::feed_live` and answers, per live layer, with its
  stream's copies inside the layer's box. It reaches the layer list, the
  node graph's sources and the sequence's scenes; the copies are never
  saved; until something feeds a stream (the editor, an export) it shows
  stand-in copies so an author sees the look. It merged into EZ2SKIN.
* **Fork: `ez_game::field`** turns the port's field into streams:

  | stream | a copy per | placed |
  |---|---|---|
  | `Notes` | note head | at the head, the layer's own size |
  | `Notes lane N` | head in lane N (1 = leftmost on screen) | as `Notes` |
  | `Long notes` | hold body | head to tail, stretched along the depth |
  | `Long note ends` | hold tail | at the tail |
  | `Beams` | lane held | on the judge line, lane-wide |
  | `Lanes` | lane | the whole depth, lane-wide |

  The live layout's box IS the field: judge line on the near face (+z),
  the field's top on the far one, lanes across the width in screen order.
  Stretched copies divide out the layer's scale, so a unit Cube gets the
  field's lengths. `ez_embed` appends `set_field` to its table (ABI 1;
  the port checks `size`).
* **Port.** `scene_field_send` sends every note the 2D field would show -
  the same skips, and the SAME position: `note_field_y` is now one
  function for the 2D field and the snapshot - as fractions of its field
  (0 = judge row, 1 = the field's top), and every lane's centre and width
  across its player's field (`ez2_skin_lane_x/_w`). It runs BEFORE the
  scene draws, at the tick the 2D field then uses, so the 3D notes are not
  a frame late. `EZ2_SCENE_FIELD=1` hands the field over: the port skips
  its bed (the skin's bed art, key panel included), the measure grid, the
  notes and the press beams, and keeps judgements, combo, score and gauge
  on top. The handover is decided per frame (`g_scene_field`): a scene
  that fails gives the field straight back.

**Results.** EZ2SKIN's `assets/ez2/highway-demo.ez2.json` is the field as
a highway in Synth Sunset - lane strips, a judge line, glowing notes,
long-note bodies, light over held keys - plus the step 2 demo's KOOL and
MISS reactions.

* `cargo test -p ez_game`: the placement (head on the near face, a hold
  spanning head to tail whatever the layer's scale, lanes numbered in
  screen order); and on the GPU the demo with a made-up field against its
  lanes alone (mean difference 7.0, brighter). Sheet:
  `target/ez2/highway-demo-sheet.png`.
* Live, autoplay `babydance` with `EZ2_SCENE_FIELD=1`: the notes come down
  the 3D highway and are judged KOOL as they reach its judge line, under
  the port's combo, judgement, score and gauge; ~0.6 ms a render.
* The demo's highway is centred while the port's HUD stays where the 2D
  field was (left): lining the two up is the skin's call (or a theme's
  field anchor), not the mechanism's.

**Judgement bursts (2026-09-30).** `scene_judged_send` compares every
note's `judged` with last frame's (one byte a note, `g_scene_judged`) and
reports each newly judged note with its lane and grade - `head_grade`,
EZ2_J_NONE being a note that expired unhit, a MISS - through
`note_judged` (appended to the table). No judgement site changes; a stray
press (FAIL with no note) has no lane and no burst. EZ2SKIN keeps each
for 0.35 s and places it on the judge line in its lane: `Bursts` (every
note hit), `Kool bursts`, `Cool bursts`, `Good bursts`, `Miss bursts`; a
burst grows from half size past full, then shrinks away. The highway demo
pops a gold ring per hit, a red one per MISS. Live on `babydance`: one
burst per note (2, 4, 7 a window as the combo grows 2, 6, 13), where the
count-based KOOL hits merge a chord into one.

**The frame budget (need 17, 2026-09-30)**, in scene/scenehost.c:

* **The cost is measured, not guessed**: the thread's time around
  `render`, plus the GPU's from a GL timer query (`ezGpuTimer*`, new in
  the platform: four queries in flight, read when finished, never
  waited on) - 0.42 ms GPU and ~0.6 ms CPU for the highway here.
* **The budget** is half a frame of the display by default (500 /
  `ezDisplayRefreshHz`: 8.3 ms at 60 Hz, 2.1 ms on this 240 Hz screen);
  `EZ2_SCENE_BUDGET_MS` overrides it, 0 switches the governor off.
* **Over it for 60 renders in a row** (a smoothed cost; the first 90
  renders, which compile the scene's pipelines, and 30 after any change
  are not judged), the scene steps down: half size -> half size every
  other frame (the last picture shown between; the skipped time carried
  to the next render so hits and bursts age right) -> off, when the port
  draws its own field and BGA again. **Well under** (below 40 %) for 600
  renders, it steps back up (not from off).
* Measured: at the default budget the highway stays at full size. Forced
  to 0.3 ms it stepped half size, half rate, off, and the shot shows the
  port's own field and babydance's BGA back. At 0.95 ms it stepped once
  to half size (GPU 0.42 -> 0.21 ms) and stayed there.
* The Windows build (mingw, under wine) with the Windows library: the
  same figures (GPU 0.42 ms, a burst a note, full size); check.sh 107/107
  native, 103/103 under wine.

**The second player (need 8, 2026-09-30).** Every field stream has a
player-two twin behind a `P2 ` prefix (`P2 Notes`, `P2 Lanes`,
`P2 Bursts`, `P2 Notes lane 3` ...), placed on its own live layer's box
with its lanes across ITS width - the port already sent each note's and
lane's player, normalised within that player's field. A burst belongs to
the player whose lane it is in. The game's channels gain player two's
values and hits at player one's id plus `EZS_SIG_P2` (32) or
`EZS_HIT_P2` (16) - `P2 Combo`, `P2 Kool`, `P2 Lane 3`; the song's
progress and the stage's clear or failure stay one, player one's call.
`scene_feed` runs once a player, each with its own previous frame, its
lanes numbered within its own side, and its own share of the notes (the
result screen's t1 / t2 - player one's combo fraction had counted both
players' notes). The vocabulary is 51 channels now, so EZ2SKIN lets a
project declare 64. Live, `--players 2` on babydance with EZ2SKIN's
`highway-2p-demo.ez2.json`: two highways side by side under the port's
two HUDs and the battle meter; each player's KOOLs, combo and gauge
arrive apart, the bursts on each highway. check.sh 107/107 native, 103/103
under wine.

### 4. Screens and menus

Each manifest role may name a scene (`[scene.*]`), and text plates may be
drawn by EZ2DEMOSCENE's text/logo layers. The four C screens keep their
logic (MODDING.md rule 7) and get their look from scenes the same way.

**Built (2026-09-30), first part.** Starting it took O1 and O3 as
proposed (below; the owner may still overrule either):

* **A scene is a manifest role.** `ez2/screenspec` gains the `scene` kind:
  `[scene.background]` with `path = scenes/menu.ez2.json`. Unlike every
  other role, a theme's overlay may ADD one (a scene is new art; there is
  no port role to replace), and its path is relative to the folder
  holding the manifest's `screens/` - the theme's root - since the VFS
  overlay only resolves the game's own file types
  (`ez2_screen_scene_file`). test_screenspec covers both.
* **`Scenes = on` in settings.ini** (off by default, `EZ2_SCENES=1` for a
  run; never in faithful mode) - O3.
* **The menu screens** (`menu_scene_*` in tools/ez2play/screens.c): title,
  mode select and song select open their `background` scene role and draw
  it full-canvas in place of their own backdrop - the title's road, the
  mode select's movie, scanline and gradient, the song select's backdrop
  clip - and fall back to that art the moment the scene is absent, fails
  or goes over its budget. Everything else on the screen (plates, lists,
  the wheel, the jacket, prompts) is the screen's as before.
* **The menu state as channels** (need 14): `Menu item`, `Menu count`,
  `Menu position` (0..1), `Menu scroll` (the song wheel's own position,
  fractional while it moves) and the hits `Menu move`, `Menu decide`,
  `Menu back` (`EZS_SIG_MENU_*` 64.., `EZS_HIT_MENU_*` 32..). Like the game
  feed, each screen COMPARES its state with last frame's - the mode's
  `cur`, the wheel's cursor, the song select's phase and `picked`, the
  title's `go` - so no input handler changes. The mode select counts its
  13 entries (Andromeda is not in its table).
* **Script-only oracle runs**: `EZ2_ORACLE_SCRIPT` without
  `EZ2_ORACLE_OUT` now drives the session and records nothing. It is not
  faithful (faithful keys on the output), so a script can walk a THEMED
  port's menus - which is how this step is proven.

**Results.** EZ2SKIN's `assets/ez2/menu-demo.ez2.json` is Neon Arena as a
menu backdrop: the camera turns to the selection, a flash on a move, a
flash and a split on the decide. Its GPU test: first vs last entry differ
by 21.8, a decide raises the mean luma 25.7 -> 39.1. Live, a theme with
`[scene.background]` in `modeselect.ini` and `select.ini`, walked by a
script (coin, START, three turntable turns, key 1; two turns, key 1,
START): the mode select sent item 2 of 13, its moves and the decide; the
song select 186 songs, two moves, the decide as the difficulty page
opened and the back as START closed it; the library heard all seven menu
channels. The shots show the mode list and the song wheel over the scene.

**Second part (2026-09-30).**

* **The result screen** draws its `background` scene role in place of its
  movie, gradient and backdrop clip, and tells it the stage's outcome:
  `Grade` (0 = F .. 10 = S4), `Score`, `Max combo`, `Rate`, `Gauge`,
  `Cleared`, and the words `{grade}`, `{title}`, `{level}`, `{mode}`,
  `{tier}`, `{player}` - player two's too in a two-player result. The
  play screen sends `Grade`, `Score` and `Max combo` live (ids 6..9, so
  `P2 ` twins come with them; a project may declare 96 channels now).
* **The manifest screens** (warning, interlude, game over, ending, and a
  theme's or flow file's custom screens - `run_screen_spec`) draw their
  `background` scene first and each phase's clip over it: there the clip
  is the screen's content, not a backdrop.
* **The game's words** (the rest of need 10): `set_text` (appended)
  carries `EZS_TEXT_*`; EZ2SKIN fills `{title}` etc. into text and logo
  layers, touching a layer only when its words change. A song's title is
  the words of its title plate (`system/songname/<key>.abm` in the native
  text, `ez2_textspec_words`, new); the original game has no artist, so
  `{artist}` stays empty for its songs. The song select sends the words of
  the song under the cursor and its chosen chart; the play screen when its
  scene opens.
* EZ2SKIN's `result-demo.ez2.json`: the grade spelled by the logo, the
  song, level and score (exact, seven digits) scrolling, the mode and
  tier; live on a result screen (a session cut short by `--frames`: grade
  F, score 0000000 - the words and digits as sent).

**Scenes switched by game state (need 13, 2026-09-30).** In EZ2SKIN a
project's timeline can FOLLOW a live value channel instead of the beat
(`Sequence::follow`, the timeline panel's "Plays by"): the clip playing
is the one the channel's value names, and a change brings the new clip in
with its own authored transition, timed from the change - the entering
scene's loop, and a one-shot ramp in it, start there. It stays a pure
function of the moment: channel frames carry each channel's previous
value and the seconds since it changed. The port sends `Menu page`
(`EZS_SIG_MENU_PAGE`, 68): the song select's wheel 0 or difficulty page 1,
the mode select's page 0..4. EZ2SKIN's `select-demo.ez2.json` follows it:
Neon Arena on the wheel, an iris onto Synth Sunset for the difficulty
page, a wipe back. Its GPU test: wheel vs difficulty page 88.2, mid-iris
differs from both (50.1 / 45.6). Live, scripted: key 1 opens the
difficulty page and the scene behind it has become Synth Sunset under the
port's difficulty panel and ranking.

**The ranking board and the name entry (2026-09-30)** differ on purpose:
their backdrops ARE their layouts and carry the screen's words ("PROFILE
/ PLEASE ENTER YOUR NAME" is in the movie's frames). Replacing them would
drop an instruction, which a theme may not do (MODDING.md rule 8). So
there the scene takes only the widescreen SIDE COLUMNS: it is drawn
first, the backdrop keeps its native place in the middle with its words,
and the scaled copy the port fills the columns with is skipped. At 4:3
there are no columns and the scene is not seen. Shot at `--wide 1` on the
name entry (`--start name`): the columns show the scene, the middle the
movie and its words.
check.sh 107/107 native, 103/103 under wine.

### 5. Authoring

EZ2DEMOSCENE's editor previews the Game sources from a recorded play
(the scene tracer's JSONL, ez2/scenetrace.h, extended with judgements),
so a skin is built without launching the game. ez2edit's live screen
(EZ2EDIT-ROADMAP.md 7b) shows the result in the real screen.

**Done (2026-09-30), with one change from the plan:** the recording is
not the scene tracer's (that traces the port's own screen layout) but
the scene seam itself. `EZ2_SCENE_RECORD=file.ez2rec` makes scenehost
write, per frame, exactly what the scene was told through the ABI - so a
playback matches the game by construction, whichever screen or mode:

    {"ez2rec":1,"from":"ez2play"}
    {"t":16.7,"ms":1234.5,"b":2.5625,"bpm":111.00,"dt":16.67,
     "s":[[id,value],...], "h":[[kind,lane],...], "j":[[lane,kind],...],
     "x":[[id,"words"],...], "f":{"n":[[x,w,head,tail,lane,player,flags],...],
                                "l":[[x,w,lane,player,held],...]}}

`t` is ms since the recording began; `s` carries only the values that
changed; `f` (the field) is written at most at 60 Hz. With
`EZ2_SCENE_RECORD` and no `EZ2_SCENE` the port opens a record-only scene
(no library, nothing drawn), so any run - autoplay included - can be
recorded on a machine without the library. babydance on autoplay, whole
song: 28 597 frames, 3.8 MB, 119 s.

EZ2SKIN's side (71e86e9): `ez_game::record` reads a recording and plays
it into a project's live channels, field and words, hits aged from their
own frame's moment; seeking rebuilds what lasts (values, words, the
field) without replaying the hits before it; the scene's beat is the
embed's clock (free off the song, joining the chart's beat a whole
number of beats on). The editor's **Game preview** section (Timing &
music, above Live channels): open or drop a `.ez2rec`, play, scrub,
loop, declare the game's channels the project lacks. The preview draws a
copy of the project fed by the recording, so nothing it feeds reaches
the file or the undo history; the music waits while it plays.
`ez2demoscene skin.ez2.json play.ez2rec` opens one. Checked with the
highway demo (babydance's notes in its lanes, KOOL bursts on the judge
line, the loop on the chart's beat) and the result demo ("Baby Dance",
"LV 4", "5KeyMix NM" in its text).

**Every screen records (2026-09-30, the same day).** The recording is
the run's, not a scene's: the first scene starts the file, every later
one appends on the same clock, and its first line says which screen it
is (`"new":"select"`, the scene tracer's `g_screen` names). The menus'
`menu_scene_open` opens a record-only scene when there is no theme scene
(or `Scenes` is off), so a skin's menus are authored from a run of the
plain port. EZ2SKIN (f1edd1b) starts a fresh scene at each `new`, as the
game does, and the Game preview's **Screen** picker plays one alone. A
scripted cabinet-flow run (`ez2play --select --auto`, no `--mode`,
`EZ2_ORACLE_SCRIPT` driving the title, mode and song select): warning,
title, mode, select, play, result - 9 452 frames, 2.7 MB, 159 s. (The
autoplay title seats two players, so its play screen has both fields.)

That run showed the screens disagreeing on the song's words: the play
screen said level 1 (the chart .ini's) where the select and result said
2 (the song table's - which the game prints, measured 2026-09-08), and
the tier was "nm" on the menus, "NM" in play. Now the session hands the
play screen the table's level (`PlayOpts.table_level`) and
`scene_song_words` spells the tier one way, upper case, for every
screen.

**The scene in the real screen: ez2edit (2026-09-30, step 5 done).**
ez2edit's Screen panel runs the port's own screens in-process (a fiber,
EZ2EDIT-ROADMAP.md 7b), and the library draws there as it does in the
game: the editor's target is the current canvas target, which
`ezPlatformGLStateReset` rebinds after every render. What it took:

* **The scene's clock is the screen's tick under `--fast`.** A menu is
  paced to 60 ticks a second, so `menu_scene_draw` steps its scene 1/60 s
  a frame when `g_pace_fast` (the editor, the shots) and by the wall
  clock otherwise. On the wall clock, replaying to a frame - which is how
  the editor seeks - put the scene somewhere else every time.
* **`--scenes on|off`**, ez2play's flag over settings.ini's `Scenes`; the
  composer's theme shots (core/screens.c, the argv golden) and live screen
  (ui/live.cpp) pass `on`, so a theme's picture has its scene whatever the
  author's settings say.
* **The composer knows the role.** A theme's `[scene.background]` is the
  screen's first role, kind `scene` (it was "ignored by the port"): "+ a
  scene behind this screen" picks from the theme's own `.ez2.json` /
  `.ez2pack` files, the path is kept with `/` and inside the theme's
  folder, reset removes it, and either replays the live screen to its
  frame (a screen opens its scene once, at its start - the manifest
  watcher cannot re-lay it). The Themes panel lists scenes and the
  `scenes/` folder as "ez2skin scene / asset", not orphans. A missing
  library is said under the table (`ez2_scene_library_state`).
* **Tests.** `ez2edit_step5scene`: the composer adds the scene, the theme
  copy has it, reset takes it out (no library needed).
  `ez2edit_step5scene_live`, registered when `EZ2_EMBED_LIB` is set at
  configure time: the real mode select at frame 60 (hash 4793e697...), the
  menu demo added - replayed to 60 with the scene behind it (7fc83251...),
  replayed again - the same picture. Across processes too: a hand run
  hashed the same two.

MODDING.md 2.8 is the theme author's page for all of it.


## What the software needs, and where it lands

Everything steps 2-5 need from the Rust side, in the order it pays. "Up"
= what was generic enough for EZ2DEMOSCENE, "fork" = EZ2SKIN only; since
upstream is final (above), everything left lands in EZ2SKIN.

| # | need | today | side |
|---|---|---|---|
| 1 | DONE (step 2): game signals as sources (combo, gauge, rate, progress, lanes held; KOOL..FAIL, presses, milestones, clear/fail) in the `~` panel and Drive nodes | `AudioSource` + a fixed 5-entry `HitKind` | up: named live channels; fork: the game's names |
| 2 | hits and values carrying a lane / player index, readable per copy | none | fork |
| 3 | DONE (step 2): live input rather than a pre-analysed envelope | the live-mic preview only | up |
| 4 | PARTLY (upstream's one-shot ramps: a change once, timed from the timeline clip's start): time outside the loop: elapsed time, one-shot fades | loop phase; `FullTrack` for music only | fork |
| 5 | DONE (step 3): a copy layout placed by the host each frame (notes, beams, bursts) | 13 layouts, all self-computed | fork |
| 6 | DONE (step 3): long notes: shapes between two points per copy | ribbons/arcs come close | fork |
| 7 | PARTLY (step 3: the field is a box a layer places; upstream: screen projection and logos that follow 3D layers): 2D layers in the port's design space and widescreen anchors | only logos snap to the screen | fork |
| 8 | DONE (step 3): two players / two fields | - | fork |
| 9 | transparent output, so a scene can draw OVER the port | the final pass writes alpha 1.0 (post.wgsl) | up |
| 10 | DONE (step 4: `{title}` etc. filled from the game's words; upstream's numbers in text: a `{0}` value links to a live channel; with the link's `exact` option (EZ2SKIN 928bd5e) it shows the count the game sent on that frame - measured by ez_game's combo_digits test, where the eased link lagged 11 frames and a break counted down for 86; strings from the game do not yet): text bound to host strings and number formats (title, score, combo) - words from the game, never the theme | fixed `text: String` | up: variables; fork: the game's |
| 11 | PARTLY (upstream's GIF and video textures, from files): image slots the host fills (jacket, the live BGA frame, card art) | `UserTexture` is a file path | up: run-time images; fork: GL textures |
| 12 | the game's formats (.abm, .dds, fonts) through the theme overlay | png/jpeg/bmp/gif/tga/hdr | fork (or via 11) |
| 13 | DONE (step 4): scenes switched by game state, transitions on an event | timeline clips by beat count | fork |
| 14 | DONE (step 4, but flow timers): menu state as signals (selection, wheel scroll, flow timers) | - | fork |
| 15 | DONE (step 2): `set_signal` / `hit` wired to 1-3, ids shared with ez2embed.h | no-ops | fork |
| 16 | PARTLY (upstream's lazy pipelines: the library opens in 19 ms; a scene's own pipelines still compile on its first frames, in the ready count): pre-warming: open and bake during loading screens | ~200 ms open; bakes run live | fork |
| 17 | DONE (step 3): a frame budget with levers | measured only (EZ2_SCENE_TIMES) | fork |
| 18 | hot reload of a project while the game runs | - | up |
| 19 | PARTLY (step 4: theme-relative scene paths): theme packaging: `.ez2pack`, theme-relative paths, version gate | packs are unpacked on open | fork |
| 20 | DONE (step 5): game preview in the editor from a recorded play | - | fork |
| 21 | editor templates laid out on the port's screens (not step 5's: the port's screen is seen with the scene in ez2edit's live screen) | - | fork |

Order: 1, 9, 15 (backgrounds that answer the player, and drawing over
the port), then 5-7 (the play field), then 10-11 (the game's content),
then 13-14 (menus).

## Risks

* **wgpu on a borrowed GL 3.3 core context** is the unproven part; hence
  the spike first and plans B/C.
* **The cabinet's GPU is unknown.** Raymarched backgrounds, clouds and
  screen-space reflections may not hold the display rate there; the
  renderer's half-resolution backgrounds and the budget are the levers.
* **Two editors.** Scenes are authored in EZ2SKIN's editor (egui, Rust),
  clips in ez2edit (ImGui, C). Step 5 keeps them from drifting apart by
  sharing recorded plays, not code.
* **Binary size.** wgpu + naga add several MB to the optional library;
  the port itself does not grow.

## Decisions for the owner

* **O1** Scenes as a new theme file kind (`.ez2.json` / `.ez2pack`),
  an exception to MODDING.md rule 3. (Proposed: yes. TAKEN AS PROPOSED
  for step 4, 2026-09-30: `[scene.*]` roles in a theme's manifests; the
  owner may overrule.)
* **O2** DECIDED 2026-09-30: not in EZ2DEMOSCENE - in the fork
  `Roganis/EZ2SKIN` (see "Where the Rust side lives"). The retro shader
  fix went upstream on its own (PR #17); PR #16, which carried both, is
  closed.
* **O3** Scenes off unless `settings.ini` says `Scenes=1`, even when a
  theme names one. (Proposed: yes, because of the GPU-hang risk. TAKEN AS
  PROPOSED for step 4: `Scenes = off` by default; the owner may
  overrule.)
