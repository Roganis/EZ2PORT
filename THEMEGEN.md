# Theme generation - a ComfyUI pipeline over the theme layer (started 2026-09-15)

The theme layer (MODDING.md sections 2.2 to 2.7, decisions in section 5) is
built and no custom theme exists. This is the plan for making one from a
concept ("medieval", "heroic") or a sentence ("a poetic view of the moon")
with the ComfyUI install that already does the port's upscaling, and the
state of the tools that implement it. `tools/theme/` is the code.

## 1. The rule that shapes everything: restyle in place

A theme changes art, layout, clips and sounds and nothing else (decision 1),
and it is a diff over the game's tree (decision 11). The code, the clips and
the skins assume every texture's size, silhouette, atlas cell grid and the
quad it is drawn into. So the pipeline never invents a layout: for each
texture it produces a picture of the SAME size with the SAME alpha
silhouette, restyled to the brief. That is what makes the job bounded and
what lets the port's own tools carry the result: `hdpack.py` already does
decode, key, unfringe, upscale and write for the HD pack, and this pipeline
is that loop with a diffusion step where the upscaler is.

Words are never generated (decision 8). A plate the text manifests already
render from a font (TEXT.md) is themed by picking a face and a style; a
plate that is lettering as art keeps its letters and has its surroundings
restyled, or stays original.

## 2. Stages

1. **Brief.** The concept goes to an LLM once and comes back as an editable
   `theme_brief.json`: palette, materials, motifs, a font pick for the
   native text plates, mood and negative words, and one prompt template per
   texture class. One brief is what makes thousands of outputs cohere; it is
   also the human edit point.
2. **Census** (built, section 3). Which textures a theme needs at all, what
   kind of picture each one is, who draws it, and a first decision per
   texture. Written before any GPU time, because the count is the job.
3. **Generate by class.** Backdrops: text-to-image from the brief at the
   quad's aspect, the seamless-tiling node for loops. Plates, icons and
   frames: img2img over the original at moderate denoise with the original
   alpha re-applied, so silhouette and cell grid survive. Glows: blurred
   derivatives of the generated base. Play-skin sprites: a palette remap
   only, legibility is gameplay. Flipbooks (video shipped as textures, the
   title loop, the coin intro): original, or one still with a slow tween
   in the clip's JSON, until a video model is added. Sounds: original.
4. **Package.** `hdpack.py`'s unfringe and writer, into
   `<config>/themes/<name>/system/...` with a `theme.ini` card carrying the
   GameVersion, and `screens/*.ini` overlays only where something moves.
5. **Review.** Every screen shot with `--theme` and `--shot`, a contact
   sheet of original against theme, the inspector's hot reload to redo one
   role at a time. Accept / regenerate / keep goes back into the census
   file; the seed is derived from the path so a rerun reproduces.

Consistency without a reference model (ComfyUI here has Z-Image Turbo with
its Qwen encoder, CCSR, SUPIR, SeedVR2, seamless tiling, resynthesizer and
TextureAlchemy, and no ControlNet, IP-Adapter or LoRA): generate the hero
backdrop first, approve it, colour-match every later output to the brief's
palette in a post pass. A small LoRA trained on the approved hero set is
the next step if that is not enough.

## 3. The census - `tools/theme/census.py`   [BUILT 2026-09-15]

    tools/theme/census.py --root "<game root>" --csv build/theme/census.csv

writes `build/theme/census.json` (and the CSV for reading): one record per
texture under `system/` with the survey `ez2asset stats` makes (size,
depth, alpha cover and box after the game's black key, distinct colours,
luma, saturation), who draws it (the clips that name it, the skins, the
screen roles, the C sources' own literals, the text manifests), the blends
the clips draw it with, a class and a decision. `ez2asset stats` is new:
one process over 34,000 textures instead of 34,000 `png` runs, and one
line per texture a clip names with the layer's blend, because a mask is
told by how the clip draws it (D3DBLEND 9/6 multiplies the destination)
when the name does not say.

Classes and first-version decisions, with the 2026-09-15 figures (all
textures / unique bytes - the mode folders share most of their art):

| class | decision | all | unique | what it is |
|---|---|---|---|---|
| play-skin | remap | 14,487 | 3,986 | a mode folder's panel art, the .pvi's textures |
| per-song | keep | 8,783 | 7,665 | disc, eyecatch, songname, Channel_*: content |
| digit-font | derive | 3,584 | 482 | runs of glyph tiles (combo, counters) |
| flipbook | keep | 2,648 | 2,101 | numbered runs of 8+ frames: video as textures |
| tiny | keep | 2,264 | 604 | 16 px or less on the long side |
| mask | keep | 800 | 485 | `_m` / `_mask` / `-m` twins, or drawn multiplicatively |
| plate | generate | 655 | 437 | a sprite with alpha: frame, tab, cursor, plate |
| native-text | font | 441 | 337 | the text manifests already render its words |
| icon | generate | 343 | 297 | a small alpha sprite, 64 px or less |
| solid | keep | 307 | 106 | a fill of one or two colours |
| glow | derive | 35 | 17 | a `_glow` twin of another texture |
| backdrop | generate | 16 | 16 | a near-opaque picture 256 px or bigger |

The diff budget that falls out: **523 unique textures to generate**, plus
227 in the generate classes that no clip, skin, role, source literal, text
manifest or drawn state twin (`_black`, `_on`, `_off`) is known to draw
(`orphan`: worked last, and a theme that skips them shows the original,
which is the safe failure). 3,578 to
derive, remap or refont. The big visible surfaces are mostly flipbooks -
the title loop, the mode select, CV2's screens - which is why stage 3
collapses a flipbook to a still before a video model exists.

Flags on a record: `orphan` as above; `additive` when every clip draws it
with D3DBLEND 2/2, so black is transparent and alpha is ignored, which a
generator must respect (a dark background, no alpha); `words` when the
name says lettering (txt, typo, logo, copyright, font) or a text manifest
covers it; `dup_of` pointing at the first texture with the same bytes.

Known gaps: the class rules are name and pixel heuristics, not a viewing
of every texture - review the CSV per folder before generating a folder;
`words` is by name until an OCR pass (textlift.py has one) is added; the
skins' `%s` patterns and composed paths in C leave real drawers unknown,
which is what the orphan count measures.

## 3b. The generator and the proof - `tools/theme/gen.py`   [BUILT 2026-09-15, proof half done]

`tools/theme/comfy.py` drives the local ComfyUI (Z-Image Turbo int8, the
stock template graph, text-to-image and img2img over the HTTP API);
`tools/theme/gen.py` takes a brief (`tools/theme/briefs/moon.json`, the
owner's own example "a poetic view of the moon") and a targets file
(`tools/theme/targets/proof-title-modeselect.json`, eleven textures on the
title and the mode select) and writes a theme under `<config>/themes/<name>`
with its `theme.ini` card. Modes: `t2i`, `img2img` (silhouette-locked:
luminance for an additive texture, alpha for a keyed one), `still` (one
picture for a flipbook clip, with the clip's `.str.json` rewritten so the
layer's 150 cells become that one, optionally over the full screen with
the mirrored twin layer cleared), `gradient` and `line` (palette-derived,
no model). Output is 24-bit .abm on black at the original size; the seed
is the brief's plus the path's CRC.

PROVEN END TO END: the theme's `Title.str.json` and its `title0000.abm`
are what the port draws on the title (`ez2play --theme DIR --screen title
--shot`), the two palette-derived mode select textures load, and
`EZ2_TRACE_THEME=1` shows the redirect. Review recipe:

    SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy ./build/ez2play \
        --exe ROOT/EZ2AC_Unpacked.exe --root ROOT --theme DIR --select \
        --fast --frames 1 --screen title --shot-skip 200 --shot out.bmp

The title shot must skip PAST the coin intro (119 frames under free play,
the corridor art), so no `--auto` there (it starts at frame 30); the mode
select and mode intro shoot on one exact frame, so `--shot-skip 0` for
them, with `--auto`. Give `--theme` and its path as two arguments.

STATE 2026-09-16 morning: ALL ELEVEN TEXTURES OF THE PROOF ARE MADE AND
DRAWN BY THE GAME (`tools/theme/review.py` shoots title, mode select and
mode intro, original beside theme, into one sheet). What the proof taught,
each now built into the tools:

* ONE FRESH ComfyUI PROCESS, ONE PROMPT. On this box (16 GB VRAM shared
  with the desktop, 32 GB RAM) the first prompt after a start runs at
  full speed (a batch of six img2img pictures in 76 s) and the SECOND
  prompt in the same process, needing a reload, stalls in a swap storm
  for good - with the default pinned memory, without it, with the apps
  closed, every time. So `gen.py --batch` puts every model target into a
  single prompt (`comfy.run_batch`: shared loaders, per-picture
  encode/sample/decode/save, tiled VAE decode, and a partial result is
  kept when one picture fails so only the rest is retried), and the
  driver restarts ComfyUI between batches:

      systemd-run --user --unit=comfyui-ez2theme --working-directory=$HOME/ComfyUI \
          $HOME/ComfyUI/.venv/bin/python main.py --bf16-vae --disable-pinned-memory --reserve-vram 2
      systemctl --user restart comfyui-ez2theme   # before each batch

* LETTERING WANTS THE LUMINANCE LOCK. Plain img2img at denoise 0.45
  redrew the logo's letters into gibberish; `"lock": "luma"` keeps the
  original's luminance (letters, edges) and takes only the generated
  chroma, and the logo, the key panel and every plate with words go
  through it. The result is a recolour, which is what decision 8 allows.
* TINY BITS WANT NO MODEL AT ALL. A hairline ring, a thin bar and a
  32 px badge came back from img2img nearly unchanged: there is nothing
  for diffusion to restyle. `tint` (the original's luminance in one
  palette colour) does those, which is the census's "remap" decision.
* A 1024x1024 texture must render BELOW its size beside the resident
  models (`working_size` scales down to EZ2GEN_HI and back up); the
  plain VAE decode OOMs with 1.1 GB free, the tiled one does not.
* THE STILL FOR A MIRRORED PAIR IS ONE FULL-SCREEN PICTURE: `full` and
  `clear` on the still target, otherwise two moons.
* The mode intro shoots at its frame 26, where the dial ring is still
  faded in; `ez2bga --theme ... intro_5keymix.str --frame 90 --shot`
  shows the themed ring itself.

The generator's cost: about 20 s per picture at 768 px working size once
the models are resident, so the 523 generate-class uniques are roughly
three GPU-hours in batches of six to ten per fresh process.

## 4. Order of work

1. Census (done). 2. A ten-texture proof: the title and mode select's
generate-class plates and the modeselect backdrop, driven end to end into
the game with `--theme` (DONE 2026-09-16, section 3b). 3. Alpha-locked restyle for the plate and icon
classes, folder by folder, songselect and result first (they hold 451 of
the 750 generate-class uniques). 4. Font picks for the 337 native-text plates. 5. Glows, digit
fonts and the play-skin remap. 6. Flipbooks, when a video model is in.

NOTHING THE CENSUS OR THE GENERATORS WRITE MAY BE COMMITTED: the census
lists the user's own game data, and a generated theme belongs beside the
game data in `<config>/themes/`, never in the repository (decision 11).
