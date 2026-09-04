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
