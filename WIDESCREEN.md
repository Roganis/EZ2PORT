# Widescreen, by anchoring

The `.ini`'s `Wide` key never did anything. This is the design for making it
mean something in the port - **without stretching the picture**, by moving the
play panels to the edges of a wider canvas and letting the background occupy
the room that opens up in the middle.

**Phase 1 is built** (2026-08-31). Parts 0-5 are the design and the evidence;
part 6 is what was done, and part 6e records what the renders changed. The
`Wide = 0` output is byte-identical to the pre-change build - checked, not
asserted (part 6d).

---

## 0. The short answer

| | 4:3 (`Wide = 0`, the fallback) | 16:9 (`Wide = 1`) |
| --- | --- | --- |
| canvas | 640 x 480 | **854 x 480** |
| art, coordinates, gameplay math | 640 x 480 design space | **unchanged, 640 x 480 design space** |
| 1P panel | x 0..220 | x 0..220 (anchored LEFT) |
| 2P panel | x 412..640 | x 626..854 (anchored RIGHT) |
| BGA slot between the panels | 192 px | **406 px (+111%)** |
| scaling of any game element | none | **none** |

Nothing is stretched and nothing is resampled. The extra 214 pixels are
*gutter*: the two panels each keep their own size and slide outward by the
gutter, and what was hidden behind them becomes background.

`Wide = 0` is not a compatibility mode bolted on afterwards - it is the
identity case of the same transform (gutter = 0 makes every anchor preset the
identity), so the 480p path cannot drift from what the port renders today.

---

## 1. What `Wide` was, and why it could only ever have stretched

Established by reading the original binary (addresses at image base 0x400000).

`Wide` is read in four places and its value is never consulted:

| site | what it does |
| --- | --- |
| `KEngineApp::create` @0x401450 | reads it into a **local**, picks the `CreateWindowExA` size (1 -> 854x480, 2 -> 1440x1080, else 640x480), stores it to `g_1b2eb64` @0x1b2eb64, logs `"Wide Num = %d"` |
| `EZ2AC::readSettings` @0x415a40 | `getInt("Wide", &g_wide)` into `g_wide` @0x16963e4 |
| `EZ2AC::loadCounters` @0x4156c0 | the same read again |
| `saveSettings` @0x415310 | `setInt("Wide", g_wide)` - writes it straight back out |

A scan of all 0x85ed1 bytes of `.text` for the two globals' addresses finds
**three** references to `g_wide` (the three `&g_wide` pushes above) and
**one** to `g_1b2eb64` (the store at 0x401570). Both are write-only. The
number is loaded, republished twice, logged, saved - and never read.

Even the window size cannot reach the screen in the shipped configuration:

* `FullScreen = 1` (the shipped value, and the default when the key is
  missing): `KGraphics::createPrimary` @0x405740 hardcodes `m_width = 640;
  m_height = 480;` and calls `SetDisplayMode(640, 480, 32, ...)`, presenting
  with `Flip`. The window's size is irrelevant.
* `FullScreen = 0`: `KGraphics::createWindowed` @0x405900 measures
  `GetClientRect`, so the back buffer and viewport really do become 854x480 -
  but the entire 2D game draws **pre-transformed** quads (FVF 0x1c4 / 0x244,
  `rhw = 1.0`, raw pixel coordinates, the vertical flip pinned to the literal
  `479.0f`). Pre-transformed vertices skip the projection, so a wider viewport
  buys a blank column, not more playfield. The few 3D elements would stretch
  instead: `setProjection` @0x40bb20 has no aspect term at all
  (`m[0] = m[5] = cos(fov/2)`).

Two more facts worth recording:

* `Wide = 2` is **1440x1080, which is 4:3** - a bigger window, not a
  widescreen one. Only `Wide = 1` was ever 16:9.
* The shipped `EZ2AC.ini` also carries `"Window Width" = 640` and
  `"Window Height" = 480`. Neither literal exists anywhere in the executable.
  They are dead keys from an older build; `Wide` replaced them.

So the feature was abandoned at exactly the point where it stops being a
config flag: making it work needs the 640x480 pixel grid to become something
other than the unit of every coordinate in the game. That is a change to the
presentation layer, which is precisely what the port owns and the original
did not.

## 2. Why anchoring is the right shape - measured from the shipped skins

Every play field is described by a `.pvi`
(`System\<mode>\panel\STYLE_<mode><style>_<player>.pvi`, `ez2/pvi.h`). Reading
the horizontal extent of the **enabled tracks** in all 712 shipped
`STYLE_*.pvi` files gives this - `Lgap` and `Rgap` are the empty margins to
the screen edges:

```
mode           p   minL  maxR  Lgap  Rgap  lanes
streetmix      0     18   200    18   440    7      \
streetmix      1    439   623   439    17    7      |
5keymix        0     40   180    40   460    5      |
5keymix        1    460   600   460    40    5      |
5radiomix      0     18   200    18   440    7      |
5radiomix      1    439   623   439    17    7      |  EDGE-ANCHORED:
7streetmix     0     18   242    18   398    9      |  one field per side,
7streetmix     1    399   623   399    17    9      |  the BGA in the middle
radiomix       0     18   242    18   398    9      |
radiomix       1    399   623   399    17    9      |
rubymix        0     22   236    22   404    7      |
rubymix        1    403   618   403    22    7      |
scratchmix     0     20   181    20   459    5      |
scratchmix     1    459   620   459    20    5      |
streetmix1st   0     24   173    24   467    7      |
streetmix1st   1    469   616   469    24    7      /

clubmix        0    169   472   169   168   13      \
10radiomix     0    169   472   169   168   13      |  CENTRED:
spacemix       0    137   505   137   135   16      |  one wide field,
14radiomix     0    137   505   137   135   16      |  gaps equal both sides
andromedamix   0    112   528   112   112   18      |
ez2catch     0/1    104   572   104    68   13      |
ez2dancer      0    104   572   104    68   13      |
CV2Mix         0    104   572   104    68   13      /
```

Two families, and no third. The two-player modes put 1P hard against the left
edge and 2P hard against the right; the single-field modes sit centred with
gaps that agree to within a few pixels. **That is what makes anchoring work
without touching any art**: each field already knows which edge it belongs to,
so widening the canvas means adding space between the two, which is where the
background lives.

The rule falls straight out of the table - no per-mode list is needed:

```
ratio = min(Lgap, Rgap) / max(Lgap, Rgap)
  ratio >= 0.5   ->  CENTER          (clubmix 0.99, catch 0.65, andromeda 1.00)
  Lgap <  Rgap   ->  LEFT            (streetmix p0 0.04)
  else           ->  RIGHT           (streetmix p1 0.04)
```

Every row above classifies correctly, and a skin nobody has seen yet - a
custom one, a mode added later - classifies itself.

One more measurement that matters: the lane fills are **translucent**
(`BkColor1 = 80,0,40,150` over `BkColor2 = 10,0,10,255` in
`STYLE_streetmix1_0.pvi`), so the background shows through the field itself,
not only between the panels. Whatever is behind the panels is visible, which
is why the background rule in part 5 is not cosmetic.

## 3. The model

Three concepts, one of which is new.

**Design space** - 640 x 480, forever. Every `.pvi`, `.gds`, `.str` and
hardcoded coordinate is in it; all gameplay math (judge line, scroll, the
catch paddle's lane pitch, hit boxes) stays in it. *The canvas width must
never leak into game logic.* If a formula needs to know the canvas is 854 wide,
that formula is in the wrong layer.

**Canvas** - what is actually presented: `W x 480`, `W = 640 | 854`.
`gutter = W - 640` (0 or 214).

**Anchor** - a draw-time affine applied at the platform seam, with a small
stack. A scope declares which anchor its draws belong to; the coordinates
inside the scope stay in design space and are not edited.

| preset | transform | for |
| --- | --- | --- |
| `LEFT` | `x' = x` | a field/panel that hugs the left edge |
| `CENTER` (default) | `x' = x + gutter/2` | everything not otherwise classified |
| `RIGHT` | `x' = x + gutter` | a field/panel that hugs the right edge |
| `CANVAS` | `x' = x`, and `W`/`H` mean the canvas | full-screen fills, fades, letterbox bars |
| `COVER` | `x' = (x - 320)*s + W/2`, `y' = (y - 240)*s + 240`, `s = W/640` | the background (part 5) |

Two properties make this safe to land incrementally:

1. **`CENTER` is the default**, so code that is never touched keeps its 640
   design pillarboxed in the middle of the wide canvas - correct, if
   unambitious. Screens get promoted to real anchors one at a time.
2. **At `Wide = 0`, `gutter = 0` and `s = 1`**, so every preset *is* the
   identity and `CANVAS` equals design space. The 480p output is not a
   parallel code path that has to be kept in sync; it is the same path with a
   zero in it.

**The switch.** *(Amended - see 6h. It reads the PORT's own settings file,
`~/.config/ez2port/settings.ini`, and never the game's `EZ2AC.ini`. `--wide N`
and `EZ2_WIDE` override it for one run.)* The three values:

| value | canvas | window | note |
| --- | --- | --- | --- |
| 0 | 640x480 | 640x480 | default; today's output exactly |
| 1 | **854x480** | 854x480 | the anchored 16:9 layout |
| 2 | 640x480 | 1440x1080 | the original's own meaning of 2 - a bigger 4:3 window |

Keeping 2 as "4:3, big window" costs nothing and means the port's `Wide` is a
superset of the original's, not a redefinition of it.

## 4. Per-element policy

| element | anchor | why |
| --- | --- | --- |
| play field: lanes, notes, press art, measure lines, bombs | the skin's own class (part 2) | it is one rigid group; it moves as a unit |
| key panel, groove gauge, groove light, score, max combo, target bar | **the same anchor as its field** | they are in the same `.pvi` and are laid out against it |
| combo, judgement flash | the field's anchor | `HotSpot` is relative to the field |
| BGA (video and `.scr` scene) | `COVER` | part 5 |
| fades, full-screen colour fills, letterbox bars | `CANVAS` | must cover the whole canvas or they leak |
| debug/HUD text pinned to a screen edge (`SCREEN_W - 16 - ...`) | `RIGHT` | it wants the canvas edge |
| centred captions (`SCREEN_W/2 - k`) | `CENTER` | unchanged by construction |
| song select, result, ranking, name entry, title, test menu | `CENTER` | 640 art with no separable edge groups; pillarboxed until each is done individually |

Non-play screens being pillarboxed is a deliberate phase-1 outcome, not an
oversight: they are single full-screen compositions and re-anchoring them
needs per-screen judgement against the real art (the category strip and the
rank table on the wheel are the obvious first candidates).

## 5. The background: what `COVER` costs, measured

With the panels anchored outward the background is the thing that has to fill
a 854-wide frame. Three ways, and the cost of each is measurable rather than a
matter of taste. Rendered 80 frames from 40 shipped `.scr` scenes with
`ez2bga --shot` and counted lit pixels (luma > 16) inside the crop.

**CORRECTED 2026-08-31.** The first pass measured 80-row bands on the 480-row
SOURCE and reported 22.1% mean / 32.4% median. That is the wrong band: 80 px is
the crop measured on the SCALED picture, and 80 / 1.334 = **60 source rows**.
Re-measured at 60, cover costs 15.3% mean / 21.0% median - meaningfully less
than first reported. The geometric floor for a frame that is lit edge to edge is
120/480 = 25%, not 33%.

| mode | what it does | measured cost |
| --- | --- | --- |
| **`cover`** (chosen default) | scale the whole background by `s = 854/640 = 1.334` about the canvas centre; it reaches both edges, and **the top and bottom 60 rows of the 640x480 design** are cropped (80 px of the scaled picture) | **the crop bands hold 15.3% of a frame's lit pixels on average, median 21.0%; 8 of 60 non-empty frames lose more than a quarter.** In the visible 406 px slot you also see *less* source art than at native size (406/1.334 = 304 design px, against 406) - it is a 1.33x zoom |
| `native` | draw it at 640x480, centred; nothing cropped, nothing zoomed | the outer 107 px each side are black, and because the lane fills are translucent that black is visible **through** the outer lanes |
| `backdrop` | `cover` in the two gutter columns ONLY, then `native` in the middle | no crop and no zoom in the visible slot, no black behind the panels; costs two extra passes over the same scene, and needs the clip - see part 6e |

`cover` is the chosen default and is what `--bga-mode` starts at. All three
are built, so this is settled by looking at a real song rather than on paper:
`--bga-mode cover|native|backdrop`.

Two notes specific to the two background layers:

* the **video** layer is already non-uniformly stretched by the game itself -
  every `.spv` is 256x256 drawn into a 640x480 quad (`scene/bga.c:449`), so
  `cover` there is simply a wider quad and crops nothing;
* the **`.scr` scene** layers are the ones that actually crop, and they all
  funnel through the single `ezDrawQuad` at `scene/bga.c:307`, so one scope
  around the scene covers every layer.

## 6. The work, as built

### 6a. The seam (`platform/`) - DONE, both backends

New API, next to `ezSetOutputRect` in `platform/platform.h`:

```c
/* The canvas. Design space stays 640x480; this is only how much of it the
 * presented frame is allowed to be. */
void ezSetCanvas(int w, int h);          /* default 640x480 */
void ezGetCanvas(int *w, int *h);

enum { EZ_ANCHOR_LEFT, EZ_ANCHOR_CENTER, EZ_ANCHOR_RIGHT,
       EZ_ANCHOR_CANVAS, EZ_ANCHOR_COVER };
void ezPushAnchor(int anchor);           /* stack depth 8 */
void ezPopAnchor(void);

/* Added while building - see part 6e. */
void ezSetClipRect(int x, int y, int w, int h);   /* canvas coordinates */
void ezClearClip(void);
```

Both backends apply the current transform in their vertex emit paths, which
is a small number of places because every draw already funnels through them:

*`platform/gl/gl_platform.c`*

| line | what | change |
| --- | --- | --- |
| 45-46 | `EZ_SCREEN_W/H` `#define` | become the canvas variables |
| 234 | `uScreen` uniform | set from the canvas, re-set on change |
| 355 | `update_letterbox` | scale by the canvas, not by 640x480 |
| 492 | `ezSetOutputRect` | unchanged semantics, canvas-aware default |
| 696 | `draw_quad` | apply the transform to `l, t, r, b` - this covers `ezDrawRect` (772), `ezDrawRectV` (781), `ezDrawTex` (815), `ezDrawText` (931) |
| 724 | `ezDrawQuad` | apply it to the four corners |
| 836 | `ezFillRect` | it computes its own scissor from `g_out_*` (859-865); the transform goes in there too |
| 983, 1006 | `ezFrameLuma`, `ezScreenShot` | read back the canvas size |

*`platform/sdl/sdl_platform.c`*

| line | what |
| --- | --- |
| 39-40 | `EZ_SCREEN_W/H` -> canvas variables |
| 74, 138, 151 | `SDL_SetRenderLogicalPresentation` takes the canvas |
| 417, 437, 460, 490, 548, 619 | `ezDrawRect`, `ezDrawRectV`, `ezDrawTex`, `ezFillRect`, `ezDrawQuad`, `ezDrawText` - the same transform |

The `479.0f` in `flip_edges` (`gl_platform.c:676`) is a *vertical* constant and
stays exactly as it is; it is the original's own off-by-one
(`KGraphics::m40a6a0` @0x40a6a0 mirrors about 480, `drawRect` @0x40a4c0 about
479) and nothing here touches y.

### 6b. The policy (`ez2/layout.c`, new) - DONE

```c
void ez2_layout_init(int wide);              /* 0|1|2 -> canvas + window */
int  ez2_layout_anchor_for_box(int left, int right);   /* part 2's rule */
int  ez2_layout_bga_mode(void);              /* cover | native | backdrop */
```

Its own TU, no dependencies beyond the platform header, so the oracle and the
unit tests can link it without dragging the renderer in.

### 6c. The play screen (`tools/ez2play.c`, `scene/skin.c`) - DONE

* `scene/skin.h` gains `ez2_skin_field_bounds(const ez2_skin *, int *l, int *r)`
  - the min/max over enabled tracks, which is the same walk part 2 did offline.
  The 12 draw sites in `scene/skin.c` (425-874) need no edits at all; they are
  inside the caller's scope.
* `tools/ez2play.c:314 draw_playfield` - push the skin's anchor around the
  whole body, including the no-skin fallback at :320 (`x0 = (SCREEN_W -
  field_w) * 0.5f` stays 640-based - design space).
* `tools/ez2play.c:7303` - the `ez2_bga_draw` call gets `EZ_ANCHOR_COVER`.
* The 36 `SCREEN_W` uses split three ways, and the taxonomy is mechanical:
  * **full-canvas** (`ezFillRect(0, 0, SCREEN_W, SCREEN_H, ...)` at 2963, 3707,
    3889, 4164-4165, 4229, 4412, 4619, 4808, 5036, 5078, 5176, 5545, 5927; the
    fades at 1349 and 2973) -> `CANVAS`, and `SCREEN_W` becomes the canvas
    width;
  * **right-edge** (421, 1915, 1925, 2533, 3743, 3768-3778, 4816, 7338) ->
    `RIGHT`;
  * **centred** (504, 3779, 5083, 5182, 7400) -> `CENTER`, no edit needed.
* `tools/ez2play.c:7784` - `ezPlatformInit(SCREEN_W, SCREEN_H, 0)` takes the
  canvas size.

### 6d. Verification - DONE

* **the identity test** - run, and it passes. A shot of StreetMix/babydance HD
  at frame 600 with the BGA on, taken before any of this existed and again
  after every change, `cmp`s byte-identical at `Wide = 0`:

      ez2play --mode StreetMix --song babydance --tier hd --auto --fast \
              --bga --frames 600 --shot before.bmp     # pre-change build
      ...
      cmp before.bmp after.bmp        # byte-identical

  That is the fallback guarantee measured rather than promised.
* **the anchor unit test** - `tests/test_layout.c`, ctest name
  `layout_anchors`: the 24 measured mode/player rows against the rule, the
  `Wide` switch's three values, and a check that `ez2/layout.h`'s anchor enum
  still matches the platform's (they are declared twice because ez2core must
  link without a renderer, and that test is the only place both are in
  scope). No window needed; it runs everywhere.
* **a wide shot** - `--wide 1 --shot` at a known frame, checked by eye once and
  then kept as a golden file; `ezFrameLuma` guards against the black-frame
  failure mode the port has hit before.
* the existing suite runs at `Wide = 0` and must be untouched.

### 6e. What building it changed (2026-08-31)

Three things the design got wrong or left out, each found by rendering it:

* **A BACKDROP HAS TO BE CLIPPED.** The design said `backdrop` was "cover,
  then native over it". It is not: a background is not opaque - its `.str`
  layers carry their own D3DBLEND pairs and most are alpha or additive - so
  the scaled copy shows THROUGH the native one and every sprite draws twice,
  offset and half-lit. The fix is a scissor: the platform layer gained
  `ezSetClipRect`/`ezClearClip` (canvas coordinates), and `backdrop` now
  paints the scaled copy into the two gutter columns only, then the native
  picture in the middle. Three passes over the scene instead of two.
* **`ezFillRect` OWNS THE SCISSOR**, so it has to put the clip back rather
  than call `glDisable(GL_SCISSOR_TEST)` when it is done. It is the one draw
  primitive that is a scissored clear rather than a quad.
* **A zero width or height means the CANVAS under `EZ_ANCHOR_CANVAS`** and
  design space under every other anchor. Without that rule every full-screen
  fill and the fade needed the canvas size passed in by hand at 15 call
  sites; with it they read `ezFillRect(0, 0, 0, 0, argb)` as before.

Still open, and visible in the renders: `backdrop` leaves a faint SEAM where
the gutter copy meets the native picture (the two are the same art at
different scales, so the edge column does not line up). It is one line of art,
it only exists in the non-default mode, and feathering it needs an alpha ramp
the clip cannot express.

### 6f. `--ui-mode`, and what the other screens said (2026-08-31)

The design put every non-play screen on `CENTER` - pillarboxed - and part 7
still says that is phase 1's answer. Before settling on `cover` anywhere, the
same treatment was applied to the other screens and rendered:
`ezSetBaseAnchor` sets the bottom of the anchor stack, `--ui-mode cover`
points it at `EZ_ANCHOR_COVER`, and the play screen is unaffected because
every one of its parts now pushes its own anchor explicitly (verified: the
`Wide = 1` play shot is byte-identical with and without `--ui-mode cover`).

The measurement, over the 640-wide design area of each screen, is the share of
lit pixels inside the two 60-row crop bands:

    title      24.9%       mode select   16.9%       song select   22.6%
    result     18.5%       name entry    18.2%

**The percentages undersell it, and the renders say why.** On a scene
background the cropped rows are sky and water. On these screens they are where
the game keeps its furniture, because a 4:3 arcade layout puts furniture at the
top and bottom edges by construction:

| screen | what cover removes |
| --- | --- |
| title | the version plate and half the copyright line - and nothing else |
| mode select | "SELECT A MODE", the credit timer, the LIGHT/STANDARD/COURSE/CASUAL row, PLAYER 1 |
| song select | the header, STAGE 2/3, NOTE OFF, and the ENTIRE button-hint bar |
| result | STAGE RESULT, the mode plate, TOP FIVE below its second row, ENTER CONTINUE |
| name entry | "PLEASE ENTER YOUR NAME", the sixth rank row, the key hints |

So `cover` is right for the **title** - a full-bleed art screen whose content
is centred - and wrong for every screen that has to tell the player something.

### 6g. The answer: cover the BACKDROP, leave the UI alone (2026-08-31)

Neither pillarboxing everything nor covering everything is right, and the
third option is what the play screen has done since 6c: **the background layer
takes the canvas and the furniture stays in design space.** `--ui-mode` now
has three values and `bg` is the default:

| `--ui-mode` | base anchor | background layer |
| --- | --- | --- |
| `bg` (default) | CENTER | COVER |
| `center` | CENTER | CENTER - pure pillarbox, nothing scales |
| `cover` | COVER | COVER - the whole composition, UI included |

Each screen's backdrop is the movie and the backdrop clip it draws before any
of its own art - one `ezPushAnchor(g_bg_anchor)` per screen, seven of them
(song select, result, ranking board, channel select, course wheel, name entry,
mode select) plus the title's road and scanline. Nothing else moved, and no
screen's coordinates changed.

**Two screens needed more than that, and only rendering them showed it.** The
ranking board's and the name entry's backdrops are not decoration: they carry
"PROFILE / PLEASE ENTER YOUR NAME" and the board's own frame *in the backdrop
art itself*, so covering the backdrop scaled the instruction off the top of
the canvas. Both now use the gutter treatment instead - the backdrop drawn at
its own size in the middle, a scaled copy clipped to the two side columns.
Nothing cropped, no black.

That needed one addition to the scene layer: **`ez2_bga_video_redraw`**.
`ez2_bga_video_draw` only paints when the decoder actually produced a frame,
so calling it three times in one frame paints once - the second and third
passes drew nothing and the middle kept showing the scaled copy. `redraw`
puts the frame already in hand on screen without advancing.

The result, screen by screen: every header, hint bar, stage counter, credit
timer and rank row is where it was, at the size it was, and the background
reaches both edges. The renders are in the artifact.

### 6h. Where the settings live, and the audio path with them (2026-08-31)

The first cut read `Wide` from the operator's `EZ2AC.ini`, because the key is
already there. That is the wrong home and it is now gone:

* it is the GAME's file, encrypted with the game's own table, so setting a
  PORT preference meant a decrypt / edit / re-encrypt round trip against a
  file that also holds the machine's coin counters;
* it is per-INSTALL, and these are per-MACHINE preferences - which display you
  are sitting at, what your sound card wants;
* and the port already had a config directory with the key map in it.

So there is now **`ez2/portcfg.[ch]`** and
`$XDG_CONFIG_HOME/ez2port/settings.ini` (else `~/.config/ez2port/settings.ini`)
- plain text, never encrypted, and the game tree is not touched:

    [Port]
    Wide        = 1          ; 0 = 640x480, 1 = 854x480 16:9, 2 = big 4:3
    Fullscreen  = off        ; off | on
    BGA         = cover      ; cover | native | backdrop
    UI          = bg         ; bg | center | cover
    Audio       = shared     ; shared | exclusive
    AudioDevice =            ; empty lets the backend choose

Every one of them has a row on the test menu's **PORT SETTINGS** page (which
already existed for the key map), and a row writes the file the moment it is
stepped - there is nothing to save and nothing to lose by walking away. The
four presentation rows apply on the frame they change, through
`layout_apply()`; the platform gained `ezSetWindowSize` and `ezSetFullscreen`
so the window follows the canvas and the mode follows the row.

**FULLSCREEN is on that page for the same reason the other rows are.** The
port could always open fullscreen - `ezPlatformInit` has taken the flag since
the seam was written - but nothing ever passed anything but 0, so it was
reachable only by editing the source. It defaults to a window, and it is the
row most likely to be the first thing anyone touches.

**AUDIO is on that page for the same reason widescreen is.** The port could
already take the ALSA device outright (`--audio-exclusive`, worth ~2.9 ms of
output latency - LATENCY.md), but only as a launch flag, which is no use to
someone playing from the desktop entry. It is a real trade - exclusive means
nothing else on the machine can make a sound - so it is a setting, defaulting
to `shared`, and it is the one row that says *takes effect at the next
launch*: `ezAudioExclusiveDevice` has to be called before the device is
opened.

Precedence throughout: **flag > `EZ2_WIDE` > settings file > default**, and
the defaults are what the port did before any of this existed. With no
settings file at all the 4:3 output is byte-identical, which is checked the
same way part 6d checks it.

## 7. What this does not do

* **It does not widen any art.** No asset is scaled, redrawn or replaced. A
  16:9 panel skin would be a separate (and much larger) project; this makes
  room, it does not fill it.
* **It does not give 2P more room in a two-player match** - both fields keep
  their exact size. The gain is entirely background visibility and the
  breathing space between the fields.
* **Single-field modes gain nothing but framing** - clubmix, spacemix,
  andromeda, catch and friends are centred, so the extra pixels are pure
  background either side. That is the correct outcome, not a gap.
* **Non-play screens stay 4:3** in phase 1 (pillarboxed inside the wide
  canvas), so a run alternating between the wheel and the play screen will
  change effective aspect at the transition. Worth seeing before deciding
  whether phase 2 is wanted.
* **Nothing here is matching work.** This is port-side presentation only; it
  touches no reconstructed function and changes nothing the decomp side
  measures.
