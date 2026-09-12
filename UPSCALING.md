# Upscaling the art (exploration, 2026-09-04)

The question: the game's textures are authored for a 640x480 screen and look
pixelated on a high-resolution one. What could make them smoother, offline
or on the fly, and what does each route cost? A design note, not a plan.

## 1. Where the pixels come from today

* The canvas is 640x480 in logic and drawn at the WINDOW's resolution:
  `platform/gl/gl_platform.c` maps the canvas onto the viewport with a plain
  orthographic projection, so lines, quads and the port's own text land on
  real pixels. Nothing is rendered small and blown up.
* Every texture is uploaded as decoded (`texture_from_rgba`: RGBA8) and
  sampled with `GL_NEAREST` for both magnification and minification, no
  mipmaps. At 1440x1080 a 640-space texel is a 2.25-pixel block; at 4K it
  is six. That is the pixelation, and it is the same for the Windows build.
* The art itself: 62,201 `.abm` in the tree (4.0 GB under `bg/`, 7.7 GB
  under `system/`); under `system/` the common sizes are 128x128 (4,308),
  64x64 (3,811), 256x256 (2,552), 32x32 (2,450), 1024x512 (1,947, the
  eyecatches), 128x32 and 256x32 (the plates). Most of a screen is small
  sprites; the eyecatches and discs are the only photograph-like pieces.
* The videos are 152 `.spv`, WMV3 at 256x256, stretched to the screen.
* Transparency is the black COLOUR KEY (abm.c), turned into alpha at load.
  Keyed texels are black with alpha 0 - which matters for any filter that
  averages neighbours (section 2).
* The texture object already keeps two sizes apart (`w`/`h` the logical
  size the draws use, `tex_w`/`tex_h` the texels), `draw_texture`'s
  "natural size" uses the logical one, and every UV - the `.str` keyframes',
  the draws' - is normalised. An HD texture can therefore stand in for a
  low one without touching a single draw call.

## 2. The routes

### A. Filter the magnification (runtime, an afternoon)

Switch the magnification filter to linear and build mipmaps for
minification. Smooth instead of blocky, no data, no CPU. Two catches:

* **Dark fringes.** A linear sample at a sprite's edge mixes its colour
  with the keyed neighbour's BLACK, so under the ordinary alpha blend the
  edge darkens. The fix is premultiplied alpha - store `rgb * a` and blend
  `ONE / ONE_MINUS_SRC_ALPHA` - and since the engine's blend factors come
  from the `.str` keyframes (D3D pairs), the shader has to output
  premultiplied colour and the factor table map accordingly. Additive draws
  (the strip, the badges) are unaffected: black adds nothing.
* **Atlas bleed** (found 2026-09-12, FIXED). Half a texel past a uv rect is
  not "more of the same texture" - the BGA's art ships as merged sheets and
  a `.str` pose key names one CELL of one (`0, 0, 0.5, 0.5` of
  BeMyBaby's `_merged0000`, four 32x32 sprites in a 64x64 file). At 1:1 the
  sample lands on a texel centre and the neighbour never matters; magnified,
  the far tap of the filter belongs to the next sprite, and a bright
  neighbour paints a white line down the edge - which is what "strange lines
  at the edges of the turtle" was. `GL_CLAMP_TO_EDGE` cannot help: the
  cell's edge is not the texture's. The sampler is clamped to the DRAW's own
  rect, inset by half a texel (`uv_clamp_stage` in `gl_platform.c`), which is
  a no-op for a whole-texture draw and off entirely for one that repeats.
  `ctest -R gfx_uvclamp` is the regression test; it draws its own atlas, so
  it needs no game data.
* **Blur.** Linear at 2-3x is soft. "Sharp bilinear" (sample at the texel
  centre, blend only across the last fraction of a pixel - the emulator
  trick) keeps the pixel look crisp at non-integer scales without the
  shimmer of nearest. A few shader lines, and a good default even if
  nothing else below is ever done.

Result: cleaner, not more detailed. The right first step because every
later route wants the premultiplied pipeline anyway.

### B. Pixel-art scalers on the fly (runtime, days)

xBR, HQx, ScaleFX, Scale2x: edge-directed interpolation that turns pixel
art into smooth curves. Two ways in:

* **In the fragment shader** (xBR-lv2 is ~100 lines of GLSL): applies to
  everything, costs a few texture taps per pixel, works at any scale.
* **On the CPU at load**, 2x-4x per texture, cached to disk: 16x the memory
  at 4x, tens of milliseconds per 256x256, and the cache is a second asset
  tree.

They shine on hard-edged UI art (plates, glyphs, panels) and do nothing
good for the discs and eyecatches, which are photographs and gradients: a
photo through xBR looks posterised. A per-texture choice (by folder) is
possible but is a policy to maintain.

### C. An offline AI-upscaled pack (offline hours, port work of a day)

Run a super-resolution model over the tree once - Real-ESRGAN (the
`realesrgan-ncnn-vulkan` binary runs on this machine's GPU), waifu2x, or
Anime4K for a lighter touch - and keep the result as an HD PACK beside
the game data: the same relative paths under `<pack>/system/...` and
`<pack>/bg/...`, one file per texture, 2x or 4x, as 32-bit `.abm` with a
real alpha channel (the decoder already honours varying alpha) or PNG
(the ffmpeg image decoder in `media/image.c` reads it).

* **The port's side is small**: `ezTextureLoad` asks the pack first; the
  logical size is the ORIGINAL's, read from the original `.abm` header
  (fourteen bytes) so `draw_texture`'s natural size and every offset stay
  in 640-space. One function, plus a `--hd DIR` option and a settings key.
* **The tool's side is the work**: punch the colour key BEFORE upscaling
  (feed the model RGBA, or the black fringe gets baked in), keep the tiles
  of an atlas aligned (a 1024x512 eyecatch is one picture, a 128x16 glyph
  strip is sixteen cells - upscale by an integer factor and the cell grid
  survives), and decide the scale per size class (4x for the sprites, 2x
  for the 1024x512 art, which is already close to a 4K screen's need).
* **Budget**: 34,210 files under `system/` alone. At roughly fifty small
  textures a second on this GPU that is a quarter-hour for the sprites and
  a few hours for the big art; the 4x pack is on the order of 20-30 GB as
  PNG, less as 32-bit `.abm` (uncompressed, but no decode cost). VRAM per
  screen stays reasonable - a few hundred textures at 512x512 is a few
  hundred megabytes - because screens load what they draw.
* **What it cannot do**: invent text that was rasterised at 12 px. A model
  makes plausible strokes, not the designer's letters; the plates are the
  case where route D wins.
* **Licensing**: the pack is derived from the game's copyrighted art and
  lives in the user's tree like the game data. The REPOSITORY holds the
  tool and the loader, never a pack (the rule already applied to every
  asset here).

This is the route that makes the discs, eyecatches and backgrounds
genuinely sharper, and the only one that does.

### D. Re-render what the port already rasterises itself (runtime, hours)

The port draws text through its own TrueType path now - the imported
songs' plates, the version badge, the CUSTOM label - and it renders them
at 640-space size into 128x16 and 256x32 tiles. Rendering those at the
window's scale (a 3x tile for a 1440-wide window) is a parameter, and the
same TrueType path could replace the game's bitmap-font text (the test
menu, the HUD) at any resolution. It only covers what the port generates,
but that set grows.

### E. The videos (runtime an afternoon; offline a project)

256x256 WMV3 stretched to the screen is the softest thing in the game.
Runtime: a bicubic or Lanczos sample in the shader, or an Anime4K-style
GLSL pass on the decoded frame - cheap, noticeably cleaner, no data.
Offline: per-frame super-resolution re-encoded to MP4 in the HD pack
(`<pack>/video/<song>.mp4`), which the movie path already plays. A
152-video pack at 1024x1024 is a multi-hour render and tens of gigabytes.

### F. Vector re-creation of the play skin (weeks)

What the rizu fork did for its 1080p mode: rebuild the playfield - lanes,
judgement line, gauge, buttons - from SVG and vector primitives at the
original's geometry, so it is sharp at any size. Highest quality for the
one screen a player looks at most, and the most work; it replaces art
rather than scaling it, so it never quite matches the original's look.

## 3. Recommendation

In this order, each usable on its own:

1. **A** - linear magnification with premultiplied alpha, mipmaps, and
   "sharp bilinear" as the default filter, behind a settings key with
   `nearest` kept for anyone who wants the original's blocks. Every
   screen improves at once, and C needs the same alpha pipeline.
2. **C** - the HD-pack loader (`--hd DIR`, pack-first `ezTextureLoad`,
   logical size from the original) and a `tools/hdpack.py` that drives
   `realesrgan-ncnn-vulkan` over `system/` and `bg/` with the colour key
   punched first and integer factors per size class. Start with the disc,
   eyecatch and background folders, where the gain is largest, and judge
   the model on them before committing hours to the sprites.
3. **E's runtime half** - a bicubic sample on the movie layer.
4. **D** for the port's own text, as the scale of those tiles becomes a
   parameter anyway.

B stays an option for people without a pack: an xBR shader toggle is
cheap once A's pipeline exists, and it looks good on exactly the sprites a
model does worst on.

## 4. Questions that change the plan

* Which screen size is the target - the 1440x1080 window, or a 4K
  fullscreen? It decides 2x against 4x for the pack, and whether A alone
  is already "good enough" for the sprites.
* Is disk space for a pack (20-30 GB) acceptable, or should the pack be
  limited to the folders that matter (discs, eyecatches, backgrounds,
  the play skin)?
* Should the original's pixel look remain selectable? (A `nearest` filter
  setting costs nothing and keeps the cabinet's appearance available.)

## 5. Route C, implemented (2026-09-04)

**The pack.** A folder mirroring the asset tree's relative paths - the
same `system/...` and `bg/...` - holding upscaled textures as 32-bit `.abm`
with a real alpha channel. It is found automatically as `hd/` beside the
executable, or named with `--hd DIR`. It is never required, it never
replaces a game file, and it may be partial: a texture the pack lacks
comes from the game tree as before.

**The port's side** (`platform/common/ezpath.c`, both backends'
`ezTextureLoad`): the game-tree path is resolved first - the game's file
is still what decides whether a texture exists - then the pack is asked
for the same relative path (case-insensitively, with the `.bmp` -> `.abm`
rule). A pack texture keeps the ORIGINAL's logical size, read from the
original's header, so every draw, offset and natural-size quad stays in
640-space; only the texels are more. It is sampled linearly with mipmaps,
where the game's own art keeps nearest. Its alpha is taken as-is (32-bit
with varying alpha); a flat 24-bit file in the pack gets the colour key
punched like a game file.

**The tool** (`tools/hdpack.py`): for every `.abm` under the chosen
folders, `ez2asset png --key-black` decodes it with the game's own key
(exact black -> transparent) BEFORE upscaling, an upscaler makes it
larger - any command that takes a PNG in and writes a PNG out, `{in}`
`{out}` `{scale}` substituted, e.g. Real-ESRGAN's
`realesrgan-ncnn-vulkan -i {in} -o {out} -s {scale} -n realesrgan-x4plus-anime`;
with none given, Pillow's Lanczos, which smooths without adding detail -
the transparent texels get the nearest opaque colour bled under them so a
linear sample at the edge does not darken, the size is checked to be an
integer multiple so an atlas' cell grid survives, and the result is
written as 32-bit `.abm`. `--scale 4` for the sprites and `--big-scale 2`
from 512 px up by default; `--only system/disc,system/eyecatch,bg` limits
the run; `--limit N` is a trial.

    tools/hdpack.py --root "<game root>" --out port/build/hd --only system/disc
    tools/hdpack.py --root "<game root>" --out port/build/hd \
        --upscaler "realesrgan-ncnn-vulkan -i {in} -o {out} -s {scale} -n realesrgan-x4plus-anime"

First result: the disc folder (1,763 textures) at 4x through Lanczos in a
minute; on the select the disc's edge and its title text lose their stair
steps against the untouched screen beside it. No AI upscaler is installed
on this machine yet - Real-ESRGAN's ncnn build is the one to try first.

Second result, Real-ESRGAN (2026-09-04): `realesrgan-ncnn-vulkan` with the
`realesrgan-x4plus-anime` model over the 115 textures the play screen
loads - `EZ2_TRACE_TEXTURES=1` makes the GL loader print every texture it
opens, and that list, saved to a file, is what `--list FILE` builds instead
of a whole folder (the Panel folder alone holds 1,810 variants; the play
draws 81 of them). Two things made the batch practical:

- **Directory mode, `--upscaler-dir`.** Spawning the upscaler per texture
  loads the model per texture (~3 s each; the Panel folder timed out at 186
  files in ten minutes). `--upscaler-dir "realesrgan-ncnn-vulkan -i {indir}
  -o {outdir} -s {scale} -n ... -m ..."` decodes the batch into one folder
  per scale and runs the upscaler once per folder: the 115 textures took
  four seconds on the desktop GPU.
- **`--model-scale` (default 4).** The upscaler is always run at the
  MODEL's factor and the result resized to the target. `-s 2` on a x4 model
  is not a downscale in the ncnn build: it wrote the READY plate shifted
  and cropped (content at x 400 instead of 216, the bottom rows gone).

    tools/hdpack.py --root "<game root>" --out port/build/hd --list play_abm.txt \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} \
                        -n realesrgan-x4plus-anime -m <models dir>"

What it looks like: the plates and text (KOOL, READY, the effector panel's
labels, the score and combo digits) come out clean, with every stair step
gone and the letter edges crisp; the note flares and other soft glows come
out slightly darker and more contoured than the originals, which is the
anime model's taste for edges and shows on additive art as a dimmer flash.
A photographic model (`realesrgan-x4plus`) or Lanczos for the glow textures
and the anime model for the plates is the obvious next split; the tool's
per-file decision only knows the size today.

Third result, text (2026-09-04). Two things made text behave strangely:

- **Text a few pixels high is below what the model can read**, so it
  reinvents the strokes: the SCORE / COMBO labels baked into the panel came
  back as blobs, and the effector's speed-font glyphs are the same class.
  Large glyphs (the score digits, READY, START) survive. `--plain PATTERNS`
  (default `*font*`) routes a texture through Lanczos instead: honest
  letterforms, only softer. The play batch adds `*/fnex/panel_1p.abm` and
  `*/fnex/combo.abm`.
- **A colour plate and its `_mask` were upscaled apart**, so the two
  silhouettes no longer coincided and the plate got fringes; with the mask
  polarity wrong the countdown's whole backdrop went black. The tool now
  pairs `X_mask.abm` with `X.abm`, sends BOTH through the same operator
  (the mask as a grey RGB image - the ncnn build resamples an alpha channel
  with bicubic, not with the model, so folding the mask into alpha does not
  give coincident edges; measured: the output alpha is within 0.3 levels of
  bicubic and 4.8 from the model), then writes the mask file in its OWN
  polarity and gives the colour an alpha of plate = opaque, whichever way
  the mask reads (decided by where the colour is bright).

Route D grew into a general mechanism the same day: **TEXT.md** - a
manifest names a plain-text bitmap and the port renders it from a
TrueType face at the window's scale, translated by a strings file. The
first batch covers the select's category strip, the version badges, the
stage plates and the countdown lines; the labels that stay art are listed
there with the reason.

Not done: the videos (route E), a mixed pass that keeps the model
everywhere except named label rectangles, and a settings key for the pack
folder (it is the executable's `hd/` or `--hd`).

## 6. Three defects the owner found in the first pack (2026-09-04)

Played, not inspected: *not all noteskins have been upscaled, the panel is
blurry compared to the texture that replaces it when buttons are pressed,
and some textures have borders that don't blend seamlessly with the rest.*
All three were real, and all three were the tool's, not the port's.

### 6.1 The pack held ONE noteskin of one mode

The first pack was built from `--list play_abm.txt`, the texture trace of a
single play — so it held `system/streetmix/Panel/note/bar_default` and
nothing else. The `.pvi`'s `NoteAniTexture` is a `;`-separated LIST and the
tree ships **thirteen skins per mode, 189 note folders, 5,808 textures**;
every one but `bar_default` fell back to the game's 640-space art and drew
blocky beside an upscaled panel. Switching the note style switched the
upscaling off.

A trace is the wrong selector for anything the player can change. `--only`
now takes GLOBS as well as prefixes, matched against a directory's relative
path, and `--dry-run` prints what a selection covers before an hours-long
run:

    tools/hdpack.py --root "<game root>" --out <exe dir>/hd \
        --only "*/note/*" --dry-run          # 5808 textures
    tools/hdpack.py --root "<game root>" --out <exe dir>/hd --only "*/note/*"

Done: **5,808 of 5,808**, 757 MB of pack. The play screen's remaining gap is
the song's own background (`bg/<song>/`), which is 4 GB of source and a
separate run.

### 6.2 The panel was blurry because `--plain` meant Lanczos

`--plain` exists because a super-resolution model cannot read text a few
pixels high - it invents strokes. The key panel is a 256x128 plate of art
carrying `SCORE` at x 86..117, y 52..55 and `COMBO` at x 85..118, y 104..107,
**four pixels tall**, so the whole file went on that route. But that route
resampled with **Lanczos, a soft filter**: the panel came out mushy while the
press art, the score digits and the judgement plates beside it - the model's -
came out crisp. That difference is exactly what the owner saw.

Lanczos is the wrong tool for hard-edged art: it invents intermediate values
where the artist drew an edge. **`--plain-filter sharp` is now the default** -
'sharp bilinear' offline: each output pixel takes its source texel flat, with
the transition confined to one output pixel. The letterform is the one that
was drawn, the stair step is gone, nothing is softened. `--plain-filter
lanczos` keeps the old behaviour, and it is the better choice for the
photographic art - the discs, the eyecatches, `bg/` - where there is no edge
to preserve. The same filter now covers the no-upscaler case, so a pack built
with no model at all is sharp rather than soft.

Also `--plain-rect PATTERN:x,y,w,h[;x,y,w,h]`: the model everywhere, the
plain resample composited back inside named rectangles with a `--feather`
cross-fade - a mixed pass, for a plate of art with a caption in it. No
default rectangles ship: a panel's labels are somewhere else on every mode
(2P is mirrored, `tt` reads MAX COMBO, the panels are 256x128, 331x111 and
512x128), and a rectangle aimed at the wrong place is silently wrong.
Measure with `ez2asset png --key-black` and the ink's bounding box, as
TEXT.md section 4 does.

### 6.3 The dark border: the key's BLACK was upscaled with the art

`ez2asset png --key-black` turns a keyed texel into alpha 0 and leaves its
RGB at the key's own colour - **black**. Upscaled, any filter mixes that
black into the texels either side of the edge, so a hard edge becomes a ring
of half-transparent near-black texels; the port blends straight alpha, and
every sprite gains a dark border. `bleed()` did not catch it: it only filled
texels that were FULLY transparent.

Measured on the first pack: **62 of its 115 textures**. The clearest case is
`back_line_keyboard`, a lane line that ends in bright red - its last four
rows read (255,3,57) a=228, (255,21,55) a=163, **(54,0,1) a=92**, (19,0,3)
a=27. A dark soft band across the bottom of a bright line.

Two fixes, both in the tool:

- **The source is bled BEFORE the upscaler** (`one`, `batch_dir`), so the
  filter never sees the key's black. This is the cure; it needs no model.
- **`--repair`** fixes a pack that already exists, with no upscaler and no
  rebuild: within two source pixels of the fully opaque art, the colour
  comes from the nearest opaque texel. Alpha is never touched.

      tools/hdpack.py --repair --out <exe dir>/hd --root "<game root>"

  71 of the 115 repaired; `back_line_keyboard`'s last rows are now
  (255,3,48) at every alpha, an ordinary antialiased edge. The 46 textures
  whose edge is still dark are dark AS ART - the measure lines, the flares,
  the judgement glows fade to black before the key eats them, and their
  opaque bodies read 15, not 135.

  **The repair must be BOUNDED.** Flooding the whole non-opaque region
  instead ruins any plate whose alpha is a shade rather than a cutout:
  unbounded, it smeared `typo_ready.abm` - a READY plate whose alpha comes
  from its `_mask` twin, so 95% of it is partial - into garbage. `unfringe`
  now stops after `2 * scale` rings and declines outright when more than 40%
  of the texels are partial.

Two smaller things came out of the same pass:

- **`decode(key=False)` was not `--no-key`.** It passed no flag, and
  `ez2asset png` with no flag keys by a border HEURISTIC that includes white
  and overwrites a 32-bit file's existing alpha - so reading a pack texture
  back replaced its antialiased edge with a cutout derived from its colours.
  It now passes `--no-key`.
- **A rerun SKIPS what exists**, so a policy change (a new `--plain` set, a
  new filter) does not reach the textures already built. `--force`, or a
  `--list` of just the files whose policy changed.

### 6.4 Still open

- The pack on this machine is a MIXTURE: 115 textures from Real-ESRGAN's
  `realesrgan-x4plus-anime`, and 5,775 noteskins from the sharp resample,
  because the ncnn binary is no longer installed here. Reinstalling it and
  re-running `--only "*/note/*" --force` with `--upscaler-dir` gives one
  pack from one operator.
- `bg/<song>/` - the play screen's background, 83 of the textures a play
  loads and 4 GB of source.
- The videos (route E), and a settings key for the pack folder.

## 7. The model, chosen by looking (2026-09-04)

`realesrgan-ncnn-vulkan` is installed permanently now:
`~/.local/share/realesrgan-ncnn-vulkan` holds the binary and the models, and
`~/.local/bin/realesrgan-ncnn-vulkan` is a wrapper that supplies `-m` so the
models are found from any directory. It is upstream **xinntao/Real-ESRGAN
v0.2.5.0**, the `realesrgan-ncnn-vulkan-20220424-ubuntu` build - that is the
one that ships the models; the standalone repo's own v0.2.0 zip is the binary
alone, 3.6 MB, and its `models/` folder does not exist.

**The model is `realesr-animevideov3`, not `realesrgan-x4plus-anime`.** Three
were built over the same ten representative textures and compared at the
size the window actually draws them:

| | `realesrgan-x4plus-anime` | `realesrgan-x4plus` | `realesr-animevideov3` |
|---|---|---|---|
| the panel's art (buttons, bevels) | very good | very good | very good |
| the panel's 4 px `SCORE` | **"℞CORG"** - mangled | mangled | **legible, correct** |
| a note sprite's edge | **a hard black contour** the art does not have | a fainter contour | clean |
| 472 small textures | 21 s | 45 s | **21 s** |
| native scales | x4 only | x4 only | **x2, x3, x4** |

The anime ESRGAN model's taste for edges is what section 5 saw as "slightly
darker and more contoured" on the glows; on a star note it draws an outline
outright, and on small type it invents strokes. `realesr-animevideov3` is
the conservative one - it smooths without deciding what it is looking at -
and it is the right default for a game whose art is flat, hard-edged and
small. Because it has a real x2 model, `--model-scale 0` now runs the
upscaler at the GROUP's own factor and the x4-model workaround (section 5)
is not needed for the big art.

`--plain "*font*"` is still worth keeping: those files are whole glyph
atlases and masks, and the sharp resample is exactly faithful there. The key
panel is off the plain route entirely - it is art with a caption, and this
model keeps the caption.

The pack rebuilt from this one operator:

    tools/hdpack.py --root "<game root>" --out <exe dir>/hd --force \
        --model-scale 0 --batch 400 \
        --only "*/panel,*/panel/*,system/InGameEffector,system/InGameEffector/*,system/BattleMode" \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} \
                        -n realesr-animevideov3"

**20,517 textures - every mode's play field**, not one mode's one noteskin.

### Two things that run had to teach

- **`--batch N` (default 400).** Directory mode decodes a whole run into a
  temp folder before the upscaler sees it, and `/tmp` here is a 16 GB
  **tmpfs - RAM**. 20,517 textures at 4x would not fit. The run is chunked,
  and a colour plate and its `_mask` are kept in the same chunk, because
  `batch_dir` re-derives the pairing inside the chunk and a split pair would
  be silently lost.
- **THE BLEED MUST BE BOUNDED, AND NOT FOR SPEED.** Filling the whole
  transparent region with the nearest art colour is the thorough-looking
  thing to do - it makes every mipmap level clean - and it is wrong for this
  engine. Several of the original's blend modes IGNORE ALPHA and rely on the
  colour key alone, so any texel the linear filter drags in paints its colour
  at FULL strength. Black adds nothing, which is why the game's own art gets
  away with it; the art's colour does not. Filled, the score digits grew
  **white tick marks above every digit and a bracket at each end of the row**,
  plainly visible at 1024x768 - and it took a screenshot to see it, because
  the texture files themselves looked fine (the same alpha as the good pack,
  only `RGB where alpha==0` mean 107 instead of 0). Clamping the sampler to
  the edge changed nothing, which ruled out the wrap and pointed here.
  `bleed` now stops after a couple of source pixels - all the filter can
  reach, and all the dark border ever needed.

  It was quadratic as well: rings of neighbours cost O(the gap's width) full
  passes, **over ten minutes on one 4096x2048 plate**, and the first attempt
  at the run was managing 150 textures a minute with all of it in there. A
  push-pull pyramid fill fixed that in 0.99 s and was still the wrong answer.
  Bounded, the same plate takes 6 s and the run takes thirteen minutes.

## 8. The whole tree, and what covering it turned up (2026-09-05)

Two more passes, split by what the art IS:

    # the art and the photographs - realesrgan-x4plus, at the MODEL's factor
    tools/hdpack.py --root "<game root>" --out <exe dir>/hd --tmp <a disk> \
        --model-scale 4 --batch 300 \
        --only "bg,system/disc,system/discsmall,system/resultdisc,system/eyecatch,\
system/Channel_Disc,system/Channel_Eyecatch,system/songname,system/RSname,system/preview,\
system/preview_10radio,system/preview_14radio,system/preview_5radio,system/preview_radio" \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesrgan-x4plus"

    # everything else under system/ - realesr-animevideov3, native factors
    tools/hdpack.py --root "<game root>" --out <exe dir>/hd --tmp <a disk> \
        --model-scale 0 --batch 400 --only system \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesr-animevideov3"

**62,151 of the tree's 62,201 textures, 115 GB.** The 50 that are not there
are 25 colour plates whose `_mask` twin is a different SIZE (`difficulty.abm`
is 64x64, `difficulty_mask.abm` 32x32 - the tool declines the pair rather
than guess) and a handful the decoder cannot read. Every one of them falls
back to the game's own file, which is what a partial pack is for.

**`realesrgan-x4plus` MUST be given `--model-scale 4`.** It has no native x2,
and `-s 2` on a x4 model writes a shifted, cropped image (section 5). The
first art sample came back with the eyecatch's content moved sideways;
`realesr-animevideov3` is the one that can take `--model-scale 0`.

On the art the split is worth having: on `system/disc/10anti` - a parody
medicine label, dense with small type - x4plus keeps "Active Ingredient /
Purpose" legible where animevideov3 goes soft and noisy, and on a `bg/` LCD
clock face its segment edges are cleaner.

### 8.1 The pack must be keyed the way the GAME path is keyed

Mid-run, the decomp side landed `00d22c9` - *the game path keys exact black
on every texture, whatever its border* - which is right (the loader @0x408d00
sets a zero key on every surface) and which changed `ez2asset png
--key-black` under the tool. **7,197 pack textures had been built through the
old border vote**, from a source decoded as fully opaque: the model saw the
black as content, and the bleed and the fringe repair never ran on it. The
port would then punch the key at load, on the MODEL's output, cutting only
the texels that happen to land on exactly zero and leaving a near-black ring
- the dark border again, by another route.

Finding them cost nothing: a pack texture built from an unkeyed source has NO
transparent texel at all, so the 62,151 were scanned for that (16,096
candidates), and each candidate's source re-decoded to see whether the
current decoder keys it. 7,197 did; rebuilt with the right model each, and
the scan now reports **0 of 16,096**.

The lesson is the check, not the count: **the pack and the game path must
decode with the same rules, and only a re-decode proves they do.**

### 8.2 A one-pixel seam down the disc: GL_REPEAT meets GL_LINEAR

The song select's disc grew a dark line down it, one pixel wide, full
height - 52 of 255 where its neighbours read 88 and 78, and absent without
the pack. It is not in the disc texture (whose sharpest column step is 16,
against the original's 30). It is the sampler.

The engine asks for `D3DTADDRESS_WRAP` globally (Obj405F80::v2 @0x406170) and
the art relies on it - the title's scanline asks for ten vertical repeats of
a 32x32 texture. With `GL_NEAREST` that costs nothing at a texture's edge, a
texel being a texel. With `GL_LINEAR`, which is what a pack texture is
sampled with, the sample at u = 1 blends the LAST column with the FIRST.

Clamping outright is not the fix - it flattens the scanline's repeats.
`wrap_for` in the GL backend now decides per draw, from the draw's own UVs:
inside [0, 1] cannot be relying on the wrap, so it clamps; anything reaching
outside keeps `REPEAT`. The mode is cached on the texture (and on the PARENT
of an atlas sub-rect, which shares the GL object), so a run of draws in one
mode costs one call. Measured on the select screen: 2,640 pixels of 786,432
changed, and the only column with a vertical run of them is the seam.

### 8.3 What the play screen draws now

Every texture of it: **283 used from the pack, 0 without a counterpart**,
BGA included, on every note style. The song select is 274 from the pack plus
66 native-text plates, also 0 missing.

Still not done: the videos (route E, `.spv` at 256x256), and a settings key
for the pack folder.

## 9. Text is not for the model, and a mask can hide its mark in the middle (2026-09-05)

The title's copyright line came out unreadable: two-pixel text, which the
model reads as shapes and reinvents, under a mask named `copyrights_m_tex`
with the `_m` in the MIDDLE - which the pairing did not match, so the mask
went through alone as a blur. Two rules in the tool now:

- **Mid-name masks pair.** `X_m_Y.abm` is the mask of `X_Y.abm` (287 in the
  tree, animation frames mostly), same as `X_m.abm` and `X_mask.abm`.
- **Thin strokes on a flat ground go to the sharp resample**, automatically:
  ink that mostly vanishes under a 3x3 erosion, covering under a quarter of
  the tile. The copyright line, the song-name plates, the category labels,
  the countdown; discs, panels, eyecatches and scene art stay with the
  model. `--no-text-rule` turns it off; `--list-text FILE` scans an
  existing pack's sources and writes what the rule would route, so only
  those are rebuilt:

      tools/hdpack.py --root "<game root>" --out <exe dir>/hd --tmp <a disk> \
          --model-scale 0 --batch 400 --only "bg,system" --list-text text.txt \
          --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesr-animevideov3"
      tools/hdpack.py --root "<game root>" --out <exe dir>/hd --tmp <a disk> \
          --model-scale 0 --batch 400 --list text.txt --force \
          --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesr-animevideov3"

  On this tree: 5,255 textures flagged, 7,115 with their pair partners, the
  scan 7 minutes and the rebuild 22, no model involved.

A pair whose mask is another size than its plate is no longer declined:
the mask is resampled alone, unkeyed, and the plate goes on keyed like any
sprite. An `_m` pair's plate keeps its own alpha rather than the mask's
silhouette - measured against the game's keyed plates, neither way cuts an
art texel, but the plate's alpha is not the mask's business: the game lays
the mask under it at DESTCOLOR and draws the plate additive on top.

**The title logo: raw colour through the photo model (`--on-black`), and
the port filters linearly and premultiplies.** Three findings, in the order
they were forced. The port drew the game's own textures with NEAREST
filtering ("a fixed 640x480 target"), where the cabinet's device sets
LINEAR (@0x405f80:169) - every sprite not in the pack was blocky at any
real window. Linear now, in both backends. Then: logo.str draws the logo
ADDITIVE over its mask at DESTCOLOR, so the file is colour times coverage
on black, and black is the neutral of an additive draw - punching the
key, bleeding colour under it and repairing the fringe put light where
there should be none and left every model a ragged edge to chase; the raw
colour through `realesrgan-x4plus` at its native 4x, downsampled to the
pack's 2x, comes out with a clean ring and clean faces. That is
`--on-black PAT`: no key, no bleed, no fringe repair, alpha 255. And the
GL shader multiplies a sampled colour by its alpha under every blend that
does not read the source alpha itself (2/2, 2/1, 9/6, 1/3 - not 5/6), so
a pack texture with a soft edge adds colour times coverage: the coloured
lines round the FREE PLAY box's rounded ends were the tool's bleed under a
half-transparent edge adding at full strength. `EZ2_NO_PREMUL=1` turns it
off to compare.

    tools/hdpack.py --root "<game root>" --out <exe dir>/hd --tmp <a disk> \
        --model-scale 4 --batch 10 --list logo.txt --force \
        --on-black "*title/logo/ez2ac_logo*" \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesrgan-x4plus"

Read a clip's blend before deciding how a plate's edge should be built:
a viewer shows the file on a colour, the game shows it through the blend.

## 10. The blend decides the preparation (2026-09-05)

What the pack tool does to a texture before the model sees it - punch the
key, bleed colour under it, repair the fringe after - is right for a
sprite the game alpha-blends and wrong for one it draws additive. The
clips say which: every pose key carries its D3DBLEND pair, and
`ez2bga --blends ROOT CLIP.str...` prints them per texture. Over the whole
tree (system/ and bg/, 131,481 references, 31,232 textures):

| drawn under | textures | preparation |
|---|---|---|
| 2/2 only (additive) | 15,288 | `--on-black`: raw colour, no key, no bleed, alpha 255 |
| 2/1 only (opaque) | 8,522 | the key - black IS transparent there |
| 2/2 and others | 3,710 | the key and the bleed; the shader premultiplies under the additive draws |
| 9/6 only (a mask) | 1,686 | the mask pairing |
| 5/6 only (alpha) | 150 | the key and the bleed |

The additive-only set is 12,756 scene textures under bg/ and 2,392 under
system/, after dropping 140 the player's own code also draws by name
(those may go under another blend there). Rebuilt in place:

    find "<root>/system" "<root>/bg" -iname "*.str" -print0 \
        | xargs -0 -n 2000 build/ez2bga --blends "<root>/" > blends.txt
    # classify (a few lines of python: a texture whose every pair is 2/2)
    tools/hdpack.py --root "<root>" --out <exe dir>/hd --tmp <a disk> --force \
        --list onblack_sys.txt --on-black "*" --model-scale 0 --batch 400 \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesr-animevideov3"
    tools/hdpack.py --root "<root>" --out <exe dir>/hd --tmp <a disk> --force \
        --list onblack_bg.txt --on-black "*" --model-scale 4 --batch 300 \
        --upscaler-dir "realesrgan-ncnn-vulkan -i {indir} -o {outdir} -s {scale} -n realesrgan-x4plus"


## 11. The pack at a tenth of the size (2026-09-05)

The pack was 123 GB: every texture raw 32-bit at four times the source, and
64% of it per-frame background art whose frame-by-frame upscale had
temporal artefacts anyway. Three changes, in the order they were made:

1. **The background sequences are gone from the pack.** `bg/` and its
   78.7 GB were deleted; when they come back it will be through a video
   upscaler, as video, not frames. The game's own frames are used meanwhile.
2. **Stored at 2x, not 4x.** The cabinet draws 640-space at 2.25x, so a 4x
   texture carried pixels the screen never showed. The model still runs at
   4x, where it cleans best; the copy is halved (a 2x2 box) before it is
   stored. Textures from sources of 512 px and up were 2x already.
3. **BC3 (DXT5) with a mip chain, in .dds.** A fixed 4:1 over raw RGBA that
   every desktop GPU decodes in hardware, uploaded as it is
   (`glCompressedTexImage2D`, level by level), a quarter of the VRAM too.
   The software backend decodes it in `ez2/dds.c`, which also holds the
   port's own encoder: a principal-axis fit of each block's colours to two
   565 endpoints refined by least squares, and an eight-step alpha ramp.
   Raw against BC3 on a text plate, a soft mask, the S rank and the result
   panel: no visible difference (scratch sheet, 2026-09-05). A mask's
   soft edge keeps 8 alpha levels per block, which is what the game's own
   (8,8,8)-on-white masks had.

The loader takes `.dds` first and `.abm` second for the same name
(`ezPathHdResolve`), so an old pack and a new one, or a mix, both work.

    tools/hdshrink.py --root "<game root>" --pack <exe dir>/hd      # an existing pack
    tools/hdpack.py ... --dds                                       # a new build

The whole pack was 42 GB after step 1 and lands near 8 GB after 2 and 3
(34,210 textures, 29,103 of them halved; `hdshrink.py` resumes if stopped,
skipping any texture that already has its .dds). The per-song art (eyecatch,
disc) is 28 GB of that 123 as raw and about 1.7 GB now; a lossy JPEG/WebP
tier would take it near 0.5 GB for a decoder the port does not have yet, so
it was left at BC3. Junk variants (`_org`, `.512`, copies) in the pack come
to 28 files and 40 MB, not worth a prune.

## 12. The videos, done the same way (2026-09-06)

Route E's offline half, built. The pack now carries movies as well as
textures, and the same rule finds them: `ezPathHdVideo` takes a resolved
`.spv` and looks in the pack for the same relative path with `.mp4`.

    game   system/SongSelect/bg/SongSelect_BG.spv
    pack   system/SongSelect/bg/SongSelect_BG.mp4

    game   Video/10chiara/10chiara.spv
    pack   Video/10chiara/10chiara.mp4

Every path that plays a movie goes through one `open_video` in `scene/bga.c`,
so the song BGA, the looping screen backdrops and `ez2_bga_open_movie` all
pick the pack up together; a movie the pack lacks plays from the game tree as
before. The frame is stretched to 640x480 with normalised UVs either way, so
the pack's copy does not have to be 256x256 - and is not: it is 512x512.

### 12.1 The model, and why not 1024

**SeedVR2 3B fp16** (`numz/ComfyUI-SeedVR2_VideoUpscaler`), temporal - it
upscales a batch of frames together and carries detail across them, which is
what the 256x256 source needs and what a per-frame image model cannot do.
FlashVSR was tried and rejected: without SageAttention its sparse mask falls
back to dense attention and the CG clips come out smeared at both 2x and 4x.

1024 works and looks slightly better, but it costs **3.1 s/frame** against
**0.7** - 26 GPU-days for the library against 6 - because the VAE decode is
1.8 s of it, and on ROCm there is no lever left there (ComfyUI disables
MIOpen on AMD, so torch's fallback 3D conv im2col-expands its input ~27x;
`configs_3b/main.yaml` has `conv_max_mem` capped at 0.16 to stop the VAE's
own splitter asking for 9 GiB). 512 is also the honest target for a cabinet
whose CRT is 480p.

### 12.2 Three things sit between the .spv and the model

`tools/vsr/upscale_video.py` does one movie; `tools/vsr/upscale_pack.py`
walks the tree into the pack, system backdrops first, songs shortest first,
resumable (a movie whose `.mp4` exists is skipped).

* **Duplicate frames - OFF by default, and section 12.3 says why.** Some
  60 fps clips are 30 fps content stored with frames repeated, and upscaling
  only the unique ones would take 15-25% off the batch. Deciding WHICH clips
  those are turned out not to be decidable, and a wrong answer is judder in a
  shipped asset. It is `--dedup`, per clip, after looking.
* **Shots - but a strobe is not a shot.** A batch that straddles a cut
  carries the old shot's detail into the new one, so the clip is split on
  scene cuts. The threshold matters more than it looks: at 0.3 Modeselect_BG
  reports 114 cuts in 1500 frames and becomes 42 jobs; at 0.5 it reports 5,
  at 0.7 one. A cliff that steep is the flashing, not the editing. It also
  costs directly - a job pays ~10 s of model upload whatever its length, and
  those 42 ran at 1.26 s/frame where a 594-frame job runs at 0.55. Now 0.5,
  with shots under two seconds merged (`--minseg 60`).
* **Pixel art.** The model softens hard pixel edges and leaves ghost trails
  on scrolling backgrounds - 9dream is the clear case. Those take
  `--lanczos`, a plain sharp resize, listed in `tools/vsr/lanczos.txt`.

### 12.3 The two settings that decide temporal coherence (2026-09-06)

The owner watched the first backdrops and said they were not very temporally
coherent. Right twice, and neither cause was the model.

**`temporal_overlap` was 0** - the node's default, which stitches one batch of
33 frames to the next end to end with no blend. Measured on SongSelect_BG:
mean absolute change between consecutive frames, output minus source,
averaged by position modulo the batch stride.

| | stride-33 excess, peak | mean | spread |
|---|---|---|---|
| overlap 0 | **+0.15** | +0.01 | 0.04 |
| overlap 4 | +0.05 | +0.01 | 0.02 |

On a clip whose source moves by 0.21 a frame, a +0.15 excess at one phase of
every 33 is a picture that visibly pulses twice a second. The node's own
tooltip says 1-4; 4 costs `batch/(batch-overlap)` = 14% compute.

**AND THE BLENDING IS INSIDE ONE JOB.** Nothing blends across two ComfyUI
jobs, so every segment boundary stays a hard seam - SongSelect_BG's largest
frame steps sat at 607-643, just past its job boundary at 594. Hence
`--maxseg 1782` and the scene threshold above: few, long jobs.

**And the dedup was eating real frames.** SongSelect_BG is 1,978 frames of a
backdrop so slow that its LARGEST inter-frame step in the whole clip is 0.65
out of 255, and only 13 frames repeat the one before exactly. `mpdecimate`,
at thresholds picked to be strict, dropped 109 - so 96 frames of genuine slow
drift were replaced by a hold, and smooth motion became micro-judder. Three
rules were tried and all three failed:

* an absolute threshold ate those 96 frames;
* a threshold relative to the clip's own motion then said "no" to 10diamond,
  which really IS 30 fps in a 60 fps container (62% of its steps are under
  0.1, and its even-indexed steps average twice its odd-indexed ones);
* periodicity does not separate stored duplicates from quiet passages -
  10chiara, genuine 30 fps, shows the same 42% near-zero step fraction as the
  clips that are duplicated.

Exact frame identity IS decidable (`ffmpeg -f framemd5`) but finds almost
nothing: the repeats are re-encoded, so they are not bit-identical after a
WMV decode - SongSelect 99% unique, 10diamond 98%. The saving is real only
under a perceptual test and no perceptual test could be trusted, so dedup is
opt-in. The 152-song batch is ~6 GPU-days rather than ~4-5. Compute is the
cheaper thing to spend.

### 12.4 A movie beside a screen's art is not necessarily ON the screen

`SongSelect_BG.spv` was upscaled twice and analysed at length before the
owner pointed out it is a dev placeholder that never appears: the port opened
it AND `songselect_bg.str`, whose 75 `loop####` frames are 512x512 drawn
`2/1` - opaque - over the whole screen. The movie was decoded every frame to
be painted under an opaque layer. It is now out of the port
(tools/ez2play/select.c and title.c) and out of the batch
(tools/vsr/skip.txt), along with the veil that existed only to darken it.

CHECK THE BLEND OF WHAT IS DRAWN OVER A MOVIE BEFORE SPENDING TWENTY MINUTES
ON IT. `ez2bga --blends` answers it in one line, and the five other movies
the port opens all pass:

| screen | over the movie | |
|---|---|---|
| song select | `loop####` **2/1**, full screen | hidden |
| mode select | `e_scanline` 9/6 | visible |
| ranking | `scanline` 9/6 | visible |
| v-ranking | `scanline` + name panel 9/6 | visible |
| result | `scanline` 9/6 | visible |
| total result | `scanline` 9/6 | visible |

9/6 is `DESTCOLOR`/`INVSRCALPHA` - a multiply that MODULATES what is behind
rather than covering it. Rendered on its own each of those clips comes out
100% black, which is the proof rather than a failure: it has nothing of its
own to draw and needs the movie underneath to show anything at all. 2/1 is
`ONE`/`ZERO`, a straight copy, and that is the one that hides.

Four more movies have no call site anywhere in the port - `VRanking_bg2`,
`Course_BG`, `TotalResult`, `Result_Gameover`. `result.c` names the last two
as the 2P course and 2P game-over backdrops, so those are screens not yet
built rather than dead assets; the other two are unaccounted for.

### 12.5 ONE MOVIE, MANY NAMES

162 `.spv` files hold **124 distinct movies**. One generic BGA is shared by 25
songs, another by 7, a third by 6, and three of the ten `system/` backdrops
are byte-identical to another (Ranking_bg = VRanking_bg, TRCourse_bg =
TotalResult, Course_BG = Result_bg - each upscaled twice before this was
noticed). `upscale_pack.py` hashes the source, renders one per hash and
copies the result to the other names: **139,093 frames**, 19% of the batch,
~27 GPU-hours.

The flipbooks are the same story - 56 runs, **44 distinct**. One 8-frame
panel effect ships in eleven folders (every 14radiomix and spacemix panel
tier, plus CV2Mix's), and CV2's title and extra sequences each ship twice.
`flipbook.py` copies those frames rather than re-running the model.

Both dedupe on a byte-identical source, so the copies are exact.

### 12.6 The five-movie trial (2026-09-07)

Five songs first, chosen for coverage rather than convenience - the three
movies that many songs SHARE, plus the 60 fps case and a plain 30 fps
baseline. 21,912 frames, 4.1 GPU-hours, and they fanned out to **40 of the
152 songs** because of section 12.5.

| | frames | | |
|---|---|---|---|
| 11spoint | 3,966 | 43.4 min | + 24 copies |
| 12basic | 3,839 | 42.8 | + 6 |
| 11forbidden | 4,098 | 46.1 | + 5 |
| 10diamond | 7,699 | 86.5 | the 60 fps wmv2 case |
| Dieoxin | 2,310 | 27.7 | |

The owner's verdict: good on all five, **10diamond included**, and no fizzle
anywhere - which is the answer to section 12.3's worry. The placeholder that
fizzled was a smooth gradient with nothing for the model to recover; dense
art has real detail and the model resolves it rather than inventing it.

**And the `--lanczos` route was finally exercised**: 9dream, the pixel-art
case, took **9 seconds** against the ~75 minutes the model would have cost.
Anything else in the library that is pixel art is nearly free, so the list is
worth extending if more turn up.

The remaining 112 songs are ~110 GPU-hours and are NOT started - the owner
holds that signal.

### 12.7 The pixel-art sweep, and two detectors that do not work

`9dream` is the ONLY pixel art in the library. All 111 remaining movies were
swept on contact sheets - one frame each, eight to a row - and nothing else
resembles it. Worth doing (a Lanczos render is 9 seconds against ~75 minutes
of model), but the answer was no additions.

Two automatic detectors were tried first and both failed, in the same way the
dedup classifier did: they rank the KNOWN case below its opposites.

* **block phase**, looking for nearest-upscaled k x k blocks, scored 9dream
  1.00 - last of six. It is not upscaled low-res art; it is drawn at 256x256.
* **flatness / palette size** scored 10diamond 0.367 against 9dream's 0.337.
  WMV compression flattens everything at this resolution.

111 thumbnails take a minute to scan by eye, and that is the tool:

    for each distinct .spv:  ffmpeg -ss <40% of duration> -i X.spv \
        -vf scale=170:170 -frames:v 1 thumb.png    # then tile with labels

Six clips ARE flat vector/graphic art - `11houseplan`, `10rebel`, `7mm`,
`7espresso`, `12CtrlAltDel`, `15mac` - the same class of risk (the model
inventing detail in a plain fill) but milder. They go through the model and
get looked at afterwards rather than being routed away in advance.

### 12.8 Running it

ComfyUI is not a service; the server line, the ROCm settings and the models
are in the memory note and in `tools/vsr/`. `--dedup` is off; add it only for
a clip you have checked. In short:

    cd ~/ComfyUI && PYTORCH_HIP_ALLOC_CONF=expandable_segments:True \
        .venv/bin/python main.py --bf16-vae &
    tools/vsr/upscale_pack.py --root "<game root>" --out build/hd --only system
    tools/vsr/upscale_pack.py --root "<game root>" --out build/hd

## 13. The sprite runs that are really video (2026-09-06)

Some of the game's animation is neither a `.spv` movie nor a tweened sprite:
it is a numbered RUN of full frames that a `.str` layer flips through, one
per frame. `system/title/titleloop/title0000.abm .. title0149.abm` is the
attract loop - 150 frames of 256x512, 59 MB of textures - and there are 55
more runs: the mode-select transitions, the gameover and gauge-over
sequences, the ending, the course-select backdrop. 2005 hardware had no
video decoder to spare for them, so a video shipped as textures.

The pack already upscaled every one of those frames. It did it ONE AT A
TIME, with an image model that cannot see the frame before or after - which
is exactly the case a temporal model is for. `tools/vsr/flipbook.py`
assembles each run into a video, upscales it as one sequence with the same
SeedVR2 the movies go through, and **puts it back as frames**. Nothing about
playback changes: the `.str` still drives it, every keyframe, blend and
position still applies, and the pack simply holds better texels. Baking the
composite to a movie instead would have thrown away the layer blends, the
tweens and the resolution independence.

### 13.1 Finding them: the clips are the oracle, similarity is not

A run is a flipbook when ONE `.str` draws every one of its frames -
`ez2bga --blends` says which textures a clip draws. That is what separates
`title0000..0149` from `Ranking/Font/r_fon_00..49`, which is a glyph atlas
the CODE indexes; feeding letters to a temporal model would smear one into
the next. 105 numbered runs exist under `system/`; 56 of them, 1,888
frames, are animation.

A similarity test was tried first and is not reliable in either direction.
The title loop STROBES, so its consecutive frames differ more than its
distant ones (adjacent 8.6, distant 6.4 on a 32x32 luma) and it classified
as a set; a digit font's frames barely differ at all and classified as an
animation. Both wrong, and the errors are the expensive ones.

### 13.2 Three rules the pack already had, and one it did not

* **The blend decides the preparation** (section 10), and the title loop
  needs both halves at once: `title####` is drawn `2/1` and `2/2` and takes
  the colour key; `part####` is `2/2` alone - additive, stored ON BLACK -
  and keyed it decodes 99.8% transparent. The tool reads each run's blend
  pairs from the same `--blends` map it found the runs with.
* **Type goes round the model** (section 9), decided per RUN rather than per
  frame: a run half modelled and half resampled would change texture
  halfway through the animation. It fires on more than type, and rightly:
  `TT_Inout/bgform05_` is 19 frames of a magenta DOT GRID on black and reads
  as text on all 19, because `looks_like_text` really asks "sparse fine ink
  on a flat ground" - and a sharp resample is what keeps dots as dots.
* **...but not on an additive layer.** `looks_like_text` asks whether thin
  ink sits on a flat ground, and on a `2/2` layer everything bright IS thin
  ink on black: the title's `part####` sparkle field came back "79/150
  frames read as text" and went round the model, the opposite of the rule's
  intent. A caption is drawn opaque or alpha-blended; an additive-only run
  is a light or particle effect. That exemption is the one rule this file
  did not already have.
* **The batch seam is here too** (section 12.3): a 150-frame run at batch 33
  has five batch boundaries inside it, every one a hard stitch at
  `temporal_overlap: 0` - which is more seams per second than a movie has.
  `--overlap 4` here as well.
* **The alpha is not the model's job.** SeedVR2 returns RGB - `convert
  ("RGBA")` on its output would make every keyed sprite fully opaque. The
  cutout comes from a sharp resample of the alpha channel, which is exact
  for a hard edge, and the colour is bled before and unfringed after exactly
  as `hdpack.py` does it (its helpers are imported, not reimplemented).

### 13.3 What it costs, and the one setting that had to change

The pack stores **2x everywhere** - `hdpack.py` builds small art at 4x but
`hdshrink.py` halves those on the way to BC3 - so this goes straight to 2x,
four times cheaper and without a resample the model's output does not need.

|  | frames |  |
|---|---|---|
| 512x512 -> 1024 | 838 | ~6.3 s/frame |
| 256x512, 512x256 -> 2x | 432 | |
| 256x256 -> 512 | 380 | |
| 64x64 -> 128 | 88 | |
| 8x8 | 100 | skipped - nothing there for a temporal model |

**`conv_max_mem: 0.16 -> 0.04`** in the node's `configs_3b/main.yaml` is
required for this path and was not for the movies. THE ENCODE IS SIZED BY
THE INPUT, THE DECODE BY THE OUTPUT: a movie is 256x256 in, so its VAE
encode is never the wall, but a 512x512 sprite is four times that and
Phase 1 dies with `OOM during InflatedCausalConv3d.pad_and_forward: tried to
allocate 2.66 GiB`. Capping the VAE's own conv splitter lower splits that
convolution further; it was measured to cost nothing at 512 (section 12).
`--enc-tile` tiles the encode as well, if a bigger run ever needs it.

**One job at a time**, and *killing a driver does not stop its job* - ComfyUI
keeps running the prompt it was already handed, so the next run queues behind
a zombie and looks hung. `curl -X POST -d {} http://127.0.0.1:8188/interrupt`
cancels it. This and `upscale_pack.py` must not run together either:
ComfyUI serialises the prompts but the model stays cached in VRAM between
them, so the second run finds ~1.9 GB free where it needs 2.7 and fails
with an OOM that reads like a bad tile setting rather than contention.

### 13.4 Running it

    tools/vsr/flipbook.py --root "<game root>" --pack build/hd --list
    tools/vsr/flipbook.py --root "<game root>" --pack build/hd

Finished runs are recorded in `<pack>/.flipbook-done` and skipped on the
next run - presence of the output file proves nothing here, since every
frame already has a pack entry from the per-texture build. ~2 GPU-hours for
all 56, which is long enough to be interrupted.
