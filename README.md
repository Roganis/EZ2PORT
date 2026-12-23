# EZ2PORT

A native, portable engine that plays EZ2AC's charts and data, built from the
reconstructed sources in `EZ2DECOMP/src` with modern APIs in place of DirectDraw7 /
DirectSound / DirectInput.

**It is called EZ2PORT, not EZ2AC.** EZ2AC is the original game and its rights
holder's mark; this is a separate program that reads its files. Use the
original's name only where it refers to the original — the executable you
supply, the charts you own — and never as the name of this thing. See
`EZ2DECOMP/docs/DISTRIBUTION.md`.

**It ships no game content.** You supply your own `EZ2AC_Unpacked.exe` and your
own data; even the cipher key tables are read out of your executable at run
time. See "The key tables are not here" below.

**`EZ2DECOMP/` below is the decomp** - the reconstructed sources and their
docs, a repository of its own since the split (2026-09-28). On the machine
this was written on it sits beside the projects folder, `../../EZ2DECOMP`
from here; every `EZ2DECOMP/src/...` and `EZ2DECOMP/docs/...` in these
files means that checkout, wherever yours is.

**Start here:** `EZ2DECOMP/docs/PORTING.md` (the analysis and the seams), then
`OWNERSHIP.md` (the rules for working alongside the decomp session), then
`EZ2DECOMP/docs/PORT-ROADMAP.md` (what matters next) and
`EZ2DECOMP/docs/PORT-WORKQUEUE.md` (what is cheapest next).

## Play it

Take the Windows or the Linux download from the
[releases](https://github.com/Roganis/EZ2PORT/releases), copy what is in it
into your own EZ2AC Final or Final EX folder - the one with `sound` and
`system` in it - and run `ez2play`. The `EZ2PORT-README.txt` in it has the
keys, the settings and the rest. A release says on its title when a newer one
is out, and installs it from the test menu's UPDATES page.

## Status

**A chart is playable.** `ez2play` scrolls notes, fires keysounds, judges
presses, moves the gauge and produces a grade - see section 15. Everything
below is what it is built from.

* **The file cipher.** `ez2/crypt.c` decrypts the game's `.ini`, `.ez` and
  `.ezi`, ported from `../wip/crypt.cpp`. Validated against the real game: the
  actual `EZ2AC.ini` comes back as readable INI whose keys are exactly the ones
  the decomp's *matched* readers ask for, and re-encrypting reproduces the file
  byte for byte.
* **The graphics seam, on OpenGL 3.3 core.** `platform/gl/` is the project's
  chosen renderer. It emulates the two-stage fixed-function pipeline in one
  shader driven by the sixteen combiner recipes transcribed from `m408130`, so
  all sixteen work rather than the five `SDL_Renderer` can express — and it
  loads the game's `.abm` textures directly. It is the only backend: the
  SDL_Renderer fallback that proved the seam was retired on 2026-09-06 once it
  had nothing left to prove and every renderer change was being paid twice.
  While it existed the same scene through both agreed to within
  blending and filtering (1.9% of pixels, mean channel-sum difference 6 of
  765), and the same chart autoplays to the same score, combo and grade on
  both. Input and audio are backend-independent and live in
  `platform/common/`; only drawing differs. Audio,
  input, the cabinet and the 3D camera are stubs marked TODO with the address
  each owes.
* **Text, in the game's own font.** `ez2/font.c` reads the two files the game
  ships — `system/common/fontEn.dat` (8x16, proportional) and `fontkr.dat`
  (16x16, the 2,350 KS X 1001 Hangul syllables) — so menus and titles are real
  text rather than a 3x5 HUD approximation. The format is read off
  `KGraphics::drawText` @0x406f50, down to the LSB-first column order and two
  of the original's own bugs. Section 16.
* **`.abm` textures.** `ez2/abm.c` decodes the game's texture format (there is
  not one `.bmp` in the asset tree) at every depth it ships — 1, 4, 8, 16, 24
  and 32 bits — including the border colour-key that stands in for the alpha
  channel it does not have. Verified across the whole game: **62,201 of 62,201
  textures**, and 37,238 of 37,239 encrypted files — the one holdout is a
  corrupt asset in the shipped game. `EZ2DECOMP/docs/PORTING.md` section 8 records
  what the tail of that sweep taught the decoder.
* **`.str` clips and `.scr` timelines, and the BGA they make.** `ez2/str.c`
  handles all three `.str` variants the game ships (10,593 of 10,593 files);
  `ez2/scr.c` reads the background scene timelines (311 of 314 — the 3 holdouts
  are developer leftovers named `sdfdsfsdf.scr`). `ez2bga` **draws** a clip —
  layers composited, keys ticked as the engine ticks them, textures resolved
  beside it. Sections
  9 and 17. The video layer (`.spv`) is ASF/WMV and decodes through ffmpeg —
  `ez2bga --video` plays one.
* **EZFF charts.** `ez2/chart.c` reads the `.ez` note data — the one format in
  the *must be exact* column. 12,359 of 12,361 charts, 27.5 million notes; the
  two holdouts are one corrupt song. Section 10 has the details.
* **Audio.** `ez2/ssf.c` reads the sample format (178,470 of 178,474 — 38.7
  hours) and `ez2/ezi.c` the keysound index (12,359 of 12,359). `ez2render`
  puts the whole chain together and mixes a chart to a WAV with no window and
  no audio device — the first artefact you can check by ear. Section 11.
* **Judgement, scoring and the gauge.** `ez2/score.c` + `ez2/songini.c` — the
  "must be exact" column. The windows are per-chart data (327 distinct sets
  across the library) measured in **chart ticks of 1/192 beat, not
  milliseconds** — so they are beat-relative and a port that judges in ms plays
  a different game on every chart. The score formula is transcribed from the
  matched `rank()` @0x472b40 rather than paraphrased. `ez2judge` plays a chart
  with synthetic input and reports the result. Section 13.

  **There are three scoring models, not two.** The keys modes score flat by
  tier; EZ2CATCH scores logarithmically by combo; and **CV2Mix** is its own —
  a smaller value table multiplied by a combo curve, a GOOD that scores
  without advancing the combo, and a grade taken from the hit percentage on a
  seven-step ladder instead of from the score on an eleven-step one. All four
  differences were read off the judgement sink @0x42e620 and the keys rank
  @0x42e190, both of which branch on the flag `runCv2Mix` sets.

  **The play field is the game's own skin.** `System\<mode>\panel\
  STYLE_<mode>1_<player>.pvi` — the CP949 INI `Panel::LoadPVI` @0x42d700
  reads — names every lane's coordinates, colours, press art and note bars,
  the key panel, the gauge, the score/combo fonts and the judgement clips;
  `ez2/pvi.c` parses it and `scene/skin.c` draws from it, so `ez2play`'s
  field looks like the cabinet's on every keys mode. Section 15.

  **Long notes are paid in instalments, and every instalment is a scored
  note.** The keys hold machine (`src/holdtick.cpp` — start @0x42fbf0, the
  pump @0x42f880 while held, the tick @0x42f4e0 once released) is modelled
  in `ez2_score_hold_press/_set_held/_advance`, in chart ticks: a hold of
  record length L pays `L/step − 1` instalments (step = a sixteenth for the
  common kind), each through the sink at the head's grade with COOL promoted
  to KOOL, and letting go early turns the remainder into FAILs. The
  arithmetic is pinned by a live trace of the real game — 242 heads + 309
  instalments on one stage, replayed with zero divergences, and the same 551
  the port now counts as that chart's total. `docs/PORT-DELTAS.md`.
* **The operator TEST MENU.** `ez2/testmenu.[ch]` is SystemMenu @0x4747a0's
  page model - rows, a cursor that skips captions, and the value steppers
  (`nextRow` @0x4744c0, `prevChoice` @0x474490, and update2 @0x474660's own
  up-cursor and value-up arms). The bindings are the cabinet's: **SERVICE or
  P2 START** move down, **P1 START** up ("1P Start Button to Up, 2P Start
  Button to Down" is the director's own hint), **FX1 or TEST** step the
  selected row's value up and **FX4** down, with TEST opening a row that has
  none (a sub-page, the key map, BACK, EXIT). Every sub-page opens on its
  EXIT row, as the page constructors do. The
  top level follows `TestModeSink::onMenu` @0x4763e0 row for row. Press TEST
  (F1) on the attract screen, or `ez2play --test`. **It is where the port's
  own settings live** - they get a page of their own at the end, marked as
  not being in the original, so nothing above it is an invention. Its KEY MAP
  row rebinds any of the 29 channels live: TEST arms the row, the next key
  pressed takes it (bound or not - `ezKeyCapture`, because a channel-level
  event cannot see an unbound key), FX1 saves. Without `--keys` that goes to
  `$XDG_CONFIG_HOME/ez2port/keys.ini`, which a plain launch also reads, so a
  remap survives the next run. The port's machine settings live beside the key
  map in `$XDG_CONFIG_HOME/ez2port/settings.ini` (`ez2/portcfg.h`), and the
  test menu's **PORT SETTINGS** is a hub of four pages over them
  (`tools/ez2play/portmenu.c`): **DISPLAY** (widescreen, fullscreen, the play
  background's and the menus' use of the extra width, vsync, hard GPU sync),
  **SOUND** (output and device, master volume, the attract volume - a
  quieter cabinet until a START is taken -, the compressor, even loudness
  with its target and boost cap and the MEASURE LOUDNESS run that feeds it,
  the FX boosts' strength and slope), **THEMES
  AND TEXT** (theme, its scenes, the text language) and **INPUT** (the input
  map, switch and release debounce). A row writes the file as it is stepped
  and applies at once where it can - the output and device at the next
  launch, the loudness from the next song, the theme and language from the
  next screen, as each page says; the game's own `EZ2AC.ini` is never written.
  `--wide`, `--fullscreen` / `--windowed`, `--bga-mode`, `--ui-mode` and
  `--audio-exclusive` override the file for one run.
* **Widescreen, by anchoring.** The `.ini`'s `Wide` key is one the original
  reads four times and never uses. The port makes it mean something without
  stretching anything: design space stays 640x480, the canvas may be 854 wide,
  and each play field anchors to the screen edge its own `.pvi` says it
  belongs to (measured over all 712 shipped skins). The background fills the
  width; the UI keeps its size. At `Wide = 0` every anchor is the identity and
  the output is byte-identical to before. `WIDESCREEN.md`.
* **Modes and lanes.** `ez2/mode.c` maps a chart's filename to its mode and
  that mode to the tracks it plays. Verified against all 12,361 charts by
  `ez2lanes`: 12 of 13 modes clean, CV2Mix has no single layout. Section 14.
* **The note-order options — all ten of them.** `ez2/noteorder.c` has
  `RANDOM`, `SRANDOM`, `PS`, `FR`, `MRANDOM`, `HRANDOM`, `MIRROR`, `MIRROR_A`,
  `KEY` and `SP`, which is the game's own list in the game's own order: the
  option value indexes the effector's icon table directly, so the icons name
  the values. This is a *must be exact* item — a shuffle changes which lane a
  note is in, so the same chart with the same inputs diverges if it is wrong.
  Three of the ten are another one with the scratch-and-pedal veto turned off,
  the two windowed ones re-shuffle every beat and every eight measures, and
  they stretch a window rather than cut a hold in half. `--order OPT` on
  `ez2play` and `ez2judge`; `--order-seed N` makes a run repeat. Section 18.
* **The play loop.** `ez2play` + SDL3 audio and timestamped keyboard input in
  `platform/gl/`. Time comes from the audio device, not the frame loop.
  Section 15.

Reading `KGraphics` against the seam changed it materially - `platform.h` is at
revision 2 and `EZ2DECOMP/docs/PORTING.md` section 7 records what was wrong and why.
Short version: the boundary was in the right place, but the seam described a 2D
sprite blitter and `KGraphics` is a fixed-function multitexture D3D7 device.

* **The READY sequence.** A stage does not begin on the frame it loads: the
  original creates `BattleMode` @0x41c1a0 as the director's `pending` object
  and `update2` @0x4249e0 returns before `start()` until it is done - so the
  clock, the scroll, the keysounds and judgement are all held while
  `READYCOUNT.str` runs its 380 frames of GET / READY / START, with three
  sound cues 60 frames apart. `GAMEPLAY-AUDIT.md`.

* **Per-player options, and two players not being faked.** Each side has its
  own set - the dial, the arrangement and its seed, the note skin, the black
  panel, the fader and the panel row, REVERSE turning only their field
  (`ez2/playeropts.h`) - and player two's arrives UNSET, meaning "follow 1P", so a credit where nobody opens the 2P panel behaves *exactly* as it did
  before any of this existed. That is not a convention, it is the rule the play
  loop branches on: resolve 2P against 1P, compare, and when they match take
  the single-skin single-scroll path that predates per-player options.
  `--p2-speed`, `--p2-note-style`, `--p2-order`, `--p2-black`,
  `--p2-fader`, `--p2-panel`, or 2P's own
  panel on the song select (their START + KEY3).
  An order of 2P's own rearranges their own copy of the chart. The test for which
  modes even take two players was *inverted* - a mode using player two's key
  bank is a WIDE ONE-PLAYER layout and ships no second field at all, which is
  why ClubMix, SpaceMix, 10RadioMix, 14RadioMix and EZ2Catch are one-player
  and the other seven are not.

* **Choosing which card exclusive audio takes.** `hw:0,0` is card zero -
  whatever the kernel enumerated first, which on a machine with a USB DAC or
  HDMI in the mix is not the output anybody meant, and getting it wrong is
  quiet: exclusive falls back to shared and the latency work does nothing.
  `ez2play --audio-devices` lists what is actually here (no window, no `--exe`,
  nothing opened), and the same list is the **AUDIO DEVICE** row on the test
  menu's PORT SETTINGS → SOUND page. `LATENCY.md`.

* **Binding to real hardware, to 2EZConfig's scope.** A channel takes a key, a
  pad **button** or a hat **direction**, and the two turntables take an axis
  (with `reverse`), the **mouse**, or the **virtual** turntable driven by that
  side's own scratch keys - the whole of what 2EZConfig binds for the EZ2DJ/AC
  family, in the port's own `keys.ini`. Pad input arrives on the same
  timestamped event path the keyboard does, so a pad player is not judged worse
  than a keyboard player. Bind it on the machine's own screen (TEST MENU →
  PORT SETTINGS → INPUT → **INPUT MAP**) or with `ez2input --watch`, which prints what
  to write for whatever you just pressed. `BINDINGS.md`.

* **The cabinet's lamps.** `ez2/lamps.c` is the original's lamp logic
  transcribed - 32 output channels in the four bytes `tick @0x40cc90` pushes at
  ports `0x100`..`0x103`, the slot routing that makes a key lamp follow the
  hand under it (`applyOutputs @0x40c940`, claim rule and all), and the four
  screen shapes: the title's blink, the select screen's *different* blink, the
  START lamps' invitation and `setPlayerLamps`' per-mode rows. Bindings are
  **2EZConfig's**, on purpose - the same light names and the same output
  numbering, so a board mapped there carries over unchanged - in
  `~/.config/ez2port/lights.ini`. `ez2lights --walk` flashes every output in
  turn so you can map one in a minute, and the test menu's **LIGHTING TEST**
  row - visible and unserved until now - is the original's own page
  (`TestLighting @0x476020`). `LIGHTS.md`.

## Build

    cmake -S port -B port/build
    cmake --build port/build
    ctest --test-dir port/build

**Before claiming the suite passes, run `./port/check.sh` instead.** It
configures, builds and tests in a throwaway directory it deletes first. That is
slower on purpose: an incremental `cmake --build` can fail to RECONFIGURE and
leave the previous binaries in place, so `ctest` then reports green against a
build of code that no longer compiles. That happened twice in this tree — once
from a duplicate `add_test` name, which makes `CMakeLists.txt` fail outright
while every stale test binary still runs and passes. The script is checked
against exactly that case: with a duplicate name injected it exits 1.

    ./port/check.sh                              # game-dependent tests SKIP
    EZ2_ROOT=... EZ2_EXE=... ./port/check.sh     # and they RUN

It prints which of the two it did, because "30/30" means different things.

**It also runs the whole suite a second time as WINDOWS binaries**, through
wine, whenever the mingw-w64 cross toolchain and SDL3's Windows package are
present (`port/thirdparty/fetch.sh`). That is not belt-and-braces: nothing in a
Linux build fails when somebody adds a POSIX call to `ez2core`, a fourth
hand-rolled copy of a settings path, or a `mkdir(dir, 0777)` - all three of
which were really there, and all three of which the cross build is where you
find. `EZ2_CHECK_WINDOWS=no` turns that half off. See **port/WINDOWS.md**,
which is the whole Windows story: how it is built, what a drop-in folder is,
and the three-way audio switch - shared, WASAPI exclusive, ASIO.

**`tools/release.py`** is the packaged end of that: the Windows and the Linux
download, each copied into a game folder as it is, and the source both were
built from. The three travel together because the licences require it - GPL-3
for the port, LGPL-2.1 for the ffmpeg statically inside `ez2play`.

**Plugins.** `--plugin CMD` runs a program of your own and writes one JSON line
per finished stage to its stdin - see **port/PLUGINS.md**, and
`port/plugins/ez2rank.py` for a worked example that keeps a best-score table
and can POST scores to a server. It is a separate process on purpose: a plugin
cannot take a cabinet down, and it can be any language under any licence
despite the port being GPL-3.

SDL3 is optional - without it the core and the crypt tools still build, which
is what keeps the cipher testable on a machine with no graphics.

**ffmpeg** (libavformat / libavcodec / libswscale / libavutil) is optional the
same way, and only the video layer needs it: the BGA's `.spv` movies are ASF
carrying WMV1/2/3, for which there is no small standalone decoder. Without it
the build says so and everything else still works. It is LGPL-2.1-or-later, or
GPL-2.0-or-later when built `--enable-gpl`; `port/` is GPL-3.0-or-later, which
is compatible with either.

The **differential oracle** (`port/oracle/run.sh`, also a ctest) compiles the
decomp's own reconstructed code with the period VC7.1 toolchain and diffs it
against the port's C — 6,912 cases, no game data and no window. Three of its
arms run *byte-verified* functions, so they are the original's behaviour
rather than a description of it; two more (`Judge::grade` and
`PlayerSlot::commit`, the judgement sink) run parked reconstructions and say
so, because an arm is only as strong as the function behind it. The sink arm
found a real defect on its first run — a combo counter one too high — that
every unit test in the file had passed over.

The `oracle_ini` test skips itself unless you point it at the real game:

    EZ2_EXE=original/EZ2AC_Unpacked.exe \
    EZ2_INI="/path/to/Final EX/EZ2AC.ini" ./port/build/test_oracle

## Layout

    ez2/crypt.[ch]        the file cipher (from ../wip/crypt.cpp)
    ez2/keytable.[ch]     key tables, loaded at runtime from the game exe
    ez2/abm.[ch]          .abm texture decoding, colour key, PNG output
    ez2/str.[ch]          .str layer-animation clips (three variants)
    ez2/scr.[ch]          .scr background scene timelines
    ez2/chart.[ch]        .ez EZFF charts - notes, holds, BPM changes
    ez2/ssf.[ch]          .ssf keysound samples, and WAV output
    ez2/ezi.[ch]          .ezi keysound index (note -> sample)
    ez2/font.[ch]         the game's own fontEn.dat / fontkr.dat, CP949 text
    ez2/keyconf.[ch]      which physical keys raise which input channel
    ez2/ranking.[ch]      rank_<mode>_<chart>.bin - a chart's local top five
    ez2/songini.[ch]      per-chart .ini: judgement windows and gauge rates
    ez2/score.[ch]        judgement, combo, score, gauge, the grade ladders
    ez2/mode.[ch]         modes, the 64-track layout, per-mode lane sets
    ez2/stageini.[ch]     stage.ini - the Radio modes' courses and their stages
    ez2/speed.[ch]        the speed modifier - 21 steps, and CV2Mix's percent
    ez2/alsadev.[ch]      the machine's sound cards, out of /proc/asound
    ez2/bindspec.[ch]     one binding as text: key, pad button, hat, turntable
    ez2/lamps.[ch]        the cabinet's 32 lamp channels, and what lights them
    ez2/lampcfg.[ch]      which device output drives which lamp (lights.ini)
    ez2/hidout.[ch]       HID output reports: what a board's lamps are, and the
                          output numbering 2EZConfig's bindings use
    ez2/playeropts.[ch]   what ONE player chose, and the equality rule the
                          play loop branches on
    tools/ez2crypt.c      decrypt/encrypt CLI
    tools/ez2asset.c      asset inspector: info / png / sweep
    tools/ez2render.c     mix a chart's keysounds to a WAV, headless
    tools/ez2judge.c      play a chart with synthetic input, report the result
    tools/ez2lanes.c      check every mode's lane set against the whole library
    tools/ez2play/        the game, one file per screen, sharing ez2play.h:
      main.c                the command line and the session loop
      core.c                config, layout, fades, credit plate, frame pacer
      play.c                the playable loop: notes, sound, judgement, score
      select.c              the song select
      title.c               title, mode select, mode hold, channel select
      result.c              stage result, total result, game over, ending
      ranking.c             the ranking screen and name entry
      clips.c               mode intro, interlude, eyecatch, warnings
      testmenu.c            the operator test menu and the port's settings
    tools/ez2lights.c     find a cabinet's lamp outputs and bind them
    tools/ez2input.c      find a controller's buttons and axes, and bind them
    tools/ez2bga.c        draws a .str background clip; dumps a .scr timeline
    tools/vsr/            upscale the .spv movies into the HD pack (ComfyUI)
    tools/ez2gfxdemo.c    drives the platform seam; also the headless smoke test
    tests/                golden-file (self-contained) and oracle (skippable)
    platform/platform.h   the seam - everything the game needs from the machine
    platform/gl/          the OpenGL 3.3 core backend
    media/video.[ch]      .spv (ASF/WMV) decoding, via ffmpeg - its own target
    scene/bga.[ch]        the .scr scene composited - ten sections, one clock
    scene/lights.[ch]     the lamp path wired up: model + bindings + hardware
    platform/common/      backend-independent pieces: paths, input, pads and
                          turntables, audio, lamp output
    platform/win32/       DDraw7/DSound/DInput reference implementation (todo)
    shims/                COM-shaped adapters so reconstructed code compiles
                          unchanged against the seam (todo)

The documents, all at this level (the audits are cited by name from source
comments, so they stay where they are):

    OWNERSHIP.md          who may edit what, and why
    REQUESTS.md           changes the port needs in src/ or include/
    NEEDS-OWNER.md        decisions only the owner can settle (empty when clean)
    FIDELITY-REVIEW.md    the 2026-09-28 whole-port review against the original
    ATTRIBUTION.md        what came from 2EZConfig, and the licence terms
    BINDINGS.md           binding the port to real hardware
    LIGHTS.md             the cabinet's lamps: model, bindings, output
    LATENCY.md            latency, measured
    WIDESCREEN.md         the wide canvas, by anchoring
    UPSCALING.md          the HD pack: how the art is upscaled and loaded
    TEXT.md               native text: the manifest and the strings
    BMSON.md              adding songs: bmson into the port
    BMSTWO-EZ2.md         the BmsTWO editor's EZ2 profile, what it lacks
    PLUGINS.md            the per-stage plugin protocol
    WINDOWS.md            the Windows cross build, the drop-in folder and
                          the release bundle (tools/release.py)
    MODDING.md            modding tools, reviewed and deferred
    GAMEPLAY-AUDIT.md     play against the decomp, mechanic by mechanic (2026-08-30)
    SCREEN-AUDIT.md       every screen against the decomp (2026-09-03)
    SCREEN-ROADMAP.md     the ordered list that closes SCREEN-AUDIT.md
    DONE-ROADMAPS.md      finished roadmaps, removed: what each did, where to read it

## The key tables are not here, and must never be

The cipher needs 512 bytes of the original executable's `.rdata`. Those are the
game's data: `ez2/keytable.c` extracts them at run time from a copy you already
own, and the repo carries only their addresses and a digest. Same rule as
`original/` - no bytes, ever.

## Principle

One codebase, two targets. The port builds from the **same** `EZ2DECOMP/src` and
`../include` as the decomp, with the platform layer swapped:

    PLATFORM_WIN32_ORIGINAL   the original behaviour, kept for diffing
    PLATFORM_PORTABLE         SDL + a modern renderer

Do not fork the sources. The moment there are two trees, the decomp stops
feeding the port and both rot.

## Two things that will save you a week

1. **Read `../wip/` first.** 27 functions there are fully decoded and merely
   un-*matched* — stalled on register allocation, which a port does not care
   about. For this project they are finished code. Several are on the critical
   path.
2. **You have an oracle, and it is not in this repo.** The full runnable game,
   its data, and an open-source launcher WITH SOURCE are at
   `/path/to/Final EX/`. See docs/PORTING.md section 5 for how it
   boots (GE-Proton + pwasio + DXVK) and what is there. Never commit anything
   from it.

   Cheapest first validation: `EZ2AC.ini` there is encrypted with the game's own
   cipher, and the decomp already has that cipher in `../wip/crypt.cpp`. Decrypt
   the real file and check you get readable INI - no window, no audio, no
   graphics needed.

## Playing a chart

Run from the REPO ROOT - `--exe` is a normal path and a relative one resolves
against your current directory, not the chart's:

    ./port/build/ez2play \
      --exe original/EZ2AC_Unpacked.exe \
      --root "/path/to/Final EX" \
      "/path/to/Final EX/sound/6dancewith/streetmix1p-6dancewith.ez" \
      --speed 0.8

Keys: `Z S X D C` are the five keys, `Left Ctrl`/`Left Shift` the scratch,
`Space` the pedal,
`Esc` quits. `--auto` plays it perfectly, `--fast` runs a whole chart in a
second for testing.

`--name ROGANIS` (or bare `--save`) writes the result into that chart's own top
five — `sound/rank_<mode>_<song>.bin`, the same sixty-byte file the game reads.
**It writes into the data tree you point `--root` at**, so point it at a copy if
you would rather not touch your game. `ez2judge` takes the same two options and
needs no window or audio device.

## Sharper art: an HD pack

The game's textures are drawn for 640x480. A folder named `hd/` beside the
executable (or `--hd DIR`) holding upscaled copies at the same relative
paths is used automatically, at the originals' sizes, for whatever it has;
everything else still comes from the game tree, which is never modified.
`tools/hdpack.py` builds one, with any PNG-to-PNG upscaler or a plain
resample; `UPSCALING.md` has the details and the other routes considered.

The pack carries the **movies** too, under the same rule with the extension
swapped: `Video/10chiara/10chiara.spv` is answered by the pack's
`Video/10chiara/10chiara.mp4`, and the screens' looping backdrops
(`system/SongSelect/bg/SongSelect_BG.spv` and the nine beside it) the same
way. `tools/vsr/upscale_pack.py` builds that half with a temporal
super-resolution model in a local ComfyUI - 256x256 to 512x512, one movie at
a time, resumable - and `UPSCALING.md` section 12 has the settings.

And some of the game's animation is video shipped AS textures: a `.str`
layer flipping through a numbered run of full frames, the 150-frame attract
loop among 56 of them. `tools/vsr/flipbook.py` upscales each run as one
video and puts it back as frames, so the pack holds temporally coherent
texels while the `.str` keeps driving playback unchanged (`UPSCALING.md`
section 13).

## Themes

A theme is a folder shaped like the game tree that holds ONLY the files it
changes: clips (`.str`, `.scr`), textures (`.abm`, `.bmp`, `.dds`, `.png`),
sounds (`.wav`, `.ssf`), movies (`.spv`, `.mp4`) and play-field skins
(`.pvi`). Whatever a theme does not carry comes from the next theme down and
finally the game's own file, so an empty theme is the original. A theme never
changes a mode's `.gds`, a chart, an `.ini` or a timer - those are the game.

Themes live beside the port's `songs/` folder, in `themes/<name>/` under the
config directory (`~/.config/ez2port/`), and `Themes = a,b` in `settings.ini`
enables them in order, earlier winning. `--theme DIR` adds one for a run. The
HD pack is the last theme in the list, so a theme's art beats the pack's
upscale. `EZ2_TRACE_THEME=1` prints every file a theme takes over. Faithful
mode (`EZ2_FAITHFUL=1`, and every oracle run) registers no theme at all.
`MODDING.md` section 5 has the rules, and `.str`/`.scr` clips can be written
back byte-exact (`tools/ez2roundtrip.c` proves the writers over the library).

The flavour screens - the boot warning, the short warning, the mode intro,
the ranking's interlude, GAME OVER and the ENDING - are manifests under
`screens/` beside the executable (`ez2/screenspec.h` has the vocabulary). A
theme's `screens/<name>.ini` replaces their clips, cells, offsets and sounds;
their ticks and keys are the port's and a theme's copy of them is ignored.
A theme may ship a clip as text: `NAME.str.json` (from `ez2asset to-json`)
stands in for `NAME.str`, and the same for `.scr`. The title and the mode
select name their art by role in `screens/title.ini` and
`screens/modeselect.ini` (the logo, the prompts, every mode plate with its
position, every sound), so a theme can restyle them while the code keeps
their rules. The song select, result, ranking and test menu list every
asset they draw in `screens/select.ini`, `result.ini`, `ranking.ini` and
`testmenu.ini`, keyed by the game path; `tools/screenroles.py` regenerates
those four from the code.

A theme may also INSERT screens of its own between the game's - a tutorial
after the title, a hint over the first stage - through `screens/flow.ini`
(`[insert.NAME]` / `[overlay.NAME]`, additive only; `ez2/flowspec.h`) and a
custom manifest of clips, sounds and native text plates such as the shipped
`screens/tutorial.ini`. The game's own sequence never changes.

Press **F12** on any screen for the inspector (or start with `EZ2_INSPECT=1`):
it lists every clip on screen with its game path and offset, the last inputs
and the themes in force, and it reloads a clip, a texture or a sound whose
file you save - a `.str`, `.str.json`, `.abm`, `.dds` or `.ssf` in a theme -
in place, so an edit shows without leaving the screen. A theme's folder may carry a `theme.ini` card (Name, Version,
Author, GameVersion); a card built for other game data is refused.

To edit a theme visually, `./ez2edit.sh` (or `build/ez2edit [--root ROOT]
[--theme DIR] [CLIP...]`) opens the native theming editor (EZ2EDIT-ROADMAP.md):
the game's tree with every screen's roles, a clip's timeline, keys, textures
and a preview drawn by the port itself; a scene's ten sections on a tick
axis; textures, flipbooks, movies and sounds out of and into the theme; the
screens themselves running inside the editor, their layout edited on the
running picture; the text plates' styles; and the themes as objects - card,
play list, what each changes. Save writes the theme's `.str.json` for the
running game to pick up, Export the `.str`. `--script FILE [--shot OUT]` runs
a list of actions headless (tests/ez2edit/*.ezs). The browser editor
(tools/clipedit.py) is retired.

## Native text

The select's category strip, the version badge under a title, the stage
plates and the countdown's two lines are no longer bitmaps: `text/` beside
the executable holds a manifest of plain-text plates and their words, and
the port renders them from a TrueType face at the window's scale. A
`text/strings.<lang>.ini` translates them (the TEXT LANGUAGE row on the
test menu's port settings page, `Language = en` in `settings.ini`, or
`--lang en`; English, French, Spanish, Portuguese, German, Chinese in both
scripts and Japanese ship), and a
modder edits the manifest instead of repainting art. Only plain text is
done this way, so the game keeps its styled type; see TEXT.md.
Modding tools (writers, a mod overlay, scene manifests, a tutorial screen)
are designed but deferred until the port has no open issues: MODDING.md.
What the BmsTWO editor's EZ2 profile still lacks against the original's chart
model, for a later editor session: BMSTWO-EZ2.md.

## Adding songs (bmson)

Drop a bmson song folder - the format the rizu fork plays for EZ2AC - into
the songs directory and start the port with `--songs DIR` (or put it under
the config directory's `songs/` and pass nothing). The folder is converted
on that start into a package beside it, named by the song key, and the song
is on the wheel of every mode its charts name. `BMSON.md` has the design,
the package layout and what a bmson can carry that EZ2AC cannot.

    ./port/ez2port.sh StreetMix --songs /path/to/songs

`ez2play --songs DIR --import FOLDER` converts one folder and exits;
`tools/bmson2ez.py` is the same converter as a Python tool. Imported songs
get their own **CUSTOM** category, the last bank on the strip (one step left
of HOT), and wear a "CUSTOM SONG" version badge under the name.

## Even loudness

Imported banks were mastered for other engines: measured, the DJM previews
sit 8.3 dB under the game's own, BM3's 5.8 dB, and both banks play a little
under EZ2's charts. The port levels them with a gain at playback, worked out
from measurements. **No file is changed**, so deleting the measurements gives
back every song as shipped.

The measuring is in the test menu: **PORT SETTINGS > SOUND > MEASURE
LOUDNESS**. It measures every chart (mixed as the game mixes it) and every
preview, in LUFS (BS.1770, `ez2/loudness.h`), on all but one of the CPU cores,
and writes `<songs root>/loudness.ini`. It takes ~15 minutes for the whole
library the first time on a 16-thread machine; after that only new or changed
files are measured (the results are cached in the settings folder's
`loudness.cache`), so run it again after importing songs. TEST stops a run
part way and keeps what was measured, so the next run measures only the rest.
The levelling uses the new file from the next song, without a restart.

The same sweep runs without a window, for a script:

    build/ez2render --library --root "/path/to/EZ2AC"   # [--songs DIR] [-j N]

Three `settings.ini` keys decide what is done with it:

    Loudness         = imported   ; off | imported (user songs to the game's
                                  ; level, the game as shipped) | all (the
                                  ; game's own songs evened out too)
    LoudnessTarget   = game       ; game (its own median) | a LUFS figure (-6)
    LoudnessMaxBoost = 10         ; dB a quiet song may be raised, at most

The gain is set per CHART, not per song, because a shipped song folder holds
remixes with their own keysounds. It goes on that chart's keysounds and on the
song's preview only; menu sounds keep their level. It is applied before
`Volume` and the output knee.

On top of that, and off unless asked for, is a gentle three-band compressor
on the whole mix (`ez2/mbcomp.h`):

    Compressor       = off        ; off | light (2:1) | firm (3:1)

It evens out a song's quiet and loud stretches. Over 240 levelled charts
(median) it narrows the loudness range (EBU Tech 3342) from 4.95 LU to 4.38
(light) or 3.57 (firm). Its makeup gain is calibrated so a song's overall
loudness stays the same. It has no look-ahead, so it adds no latency and a
hit's attack passes through. It comes before the FX1/FX2 tone boosts, so it
never pushes back a boost the player pressed for. To hear a preset before
choosing one, render a chart with it:

    build/ez2render --exe EZ2AC_Unpacked.exe CHART.ez out.wav --seconds 60 \
        --gain -12 --comp light       # off | light | firm

## A whole session

    ./port/build/ez2play --exe original/EZ2AC_Unpacked.exe \
      --root "/path/to/Final EX" --mode StreetMix --select

Song select, play, result, back to select. `A`/`Q` move the cursor, `S`/`K`
change the difficulty, `Enter` plays and `Esc` leaves — the cabinet's own
controls, because song select on the real machine scrolls with the turntable.

`--bga` draws the song's background behind the notes — the `.str` scene (283
songs have one) or the `.spv` movie (152 do, and only three have both). Same
renderer `ez2bga` uses; the movie needs the ffmpeg build.

`--keys FILE` rebinds the keyboard — copy `keys.example.ini` and edit it. The
bindings are *yours*; which lane a key drives is the mode's `.gds` and is not
configurable, because it is the game's own data.

`--song KEY` starts on (and immediately plays) that song, which is also how the
session is smoke-tested with nobody at the keyboard. `--select` does **not**
imply `--save`; add `--name` if you want the run recorded.

The list shows each song's key and BPM, and the highlighted song's **title
artwork** — `system/songname/<key>.abm`, which is where the real title lives.
The song table's name field is empty in twelve of the thirteen modes because
song select never reads it: it formats the key into a path and loads a picture
(`EZ2DECOMP/docs/PORTING.md` section 16).

Expect a **3-second lead-in**, and note that a chart's first note can be much
later still - this one starts at 12.6 s. Both are printed at startup, along
with that chart's own judgement windows, so nothing has to be guessed at.

## Testing against the running original, alone

`tools/oracle/` drives the ORIGINAL (through the launcher's injected DLL)
and the port through one input script, records what each drew - every
quad, every blit, the pixels - and diffs the two frame by frame:

    tools/oracle/oracle.py both tools/oracle/scripts/mode.osc --run mode

The report names the texture, the offset and the frame of every
difference. The port runs in FAITHFUL mode for it (`EZ2_FAITHFUL=1`): the
build number on the title, the native text plates, the HD pack and the
play readouts are switched off together, so a reported difference is a
defect and not a choice. `tools/oracle/README.md` has the design and the
conventions it measured (screen names, the half pixel, pacing).

## What a screen opens, plays and receives

`EZ2_TRACE_SCENES=run.jsonl ez2play ...` records every clip a screen opens
(with its first-draw frame and offset), every sound it plays, every movie,
every input it drains and every screen change, one JSON object per line,
from the code paths themselves. `python3 tools/scenetrace.py run.jsonl`
turns that into per-screen tables and a Mermaid flow graph; it is what the
screen manifests in `MODDING.md` 2.4 are written from.

## Seeing a screen WITHOUT opening a window

Every screen can be captured headlessly, which is how a visual change gets
checked without putting a window on the owner's desktop. The suite already
runs this way (`SDL_VIDEODRIVER=offscreen` in `CMakeLists.txt`); the same two
variables work by hand:

    cd build-check
    env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy \
      ./ez2play --root "$EZ2_ROOT" --exe "$EZ2_EXE" \
      --select --auto --fast --frames 3 --shot /tmp/shot.bmp

`--shot` fires **once**, at `frames - 1` of whichever screen reaches it
first, so with no `--mode` you get the title. To reach a later one, **name
it**:

The version number on the title (and the result) is the port's **build
number**: the repository's commit count, generated into the executable at
build time (`cmake/version.cmake`), spelled through the game's own version
clip - 1510 shows as 15.10. The same number is printed at start-up
(`ez2play build 1510 (ab41c9b)`, a `+` when the tree has uncommitted changes). Built without git it falls back to the
data's own GameVersion.

    --screen ranking

The names are the `run_*` suffix: `title mode select result ranking name
channel course clip test`. Each of those functions sets `g_screen` at its
top and `take_shot` only fires on a match, so the flag keeps working when a
screen gains or loses a shot point - which is the failure mode of
`--shot-skip N`, still there for when you want the Nth opportunity rather
than a particular screen.

The frame is a 640x480 BMP. `--title-probe` is the other half of this: it
reads the framebuffer back and judges itself rather than needing an eye.

This found two things the unit tests could not: that the version plate really
does render "VER 1.50" in the corner, and that `system\title\Common\
scanline.str` references a `ver.bmp` **the tree does not ship** - one layer
of the scanline overlay draws nothing, on the cabinet as here. Harmless, and
not the port's doing.

## Running many charts at once

The play loop has only ever been exercised by hand on a handful of songs. To
push a spread of the library through it:

    find "$EZ2_ROOT/sound" -iname '*.ez' | sort | awk 'NR % 62 == 1' |
    while read -r c; do
      env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy timeout 25 \
        ./ez2play --root "$EZ2_ROOT" --exe "$EZ2_EXE" \
        --auto --fast --frames 30 "$c" >/dev/null 2>&1 ||
        echo "FAILED $c"
    done

**2026-08-31: 197 of 200 ran clean**, across all thirteen mode families. The
three that did not are the same thing, and it is not a crash - the mode is
inferred from the chart's FILENAME, and two conventions in the library do not
carry it that way:

* **112 CV2Mix charts** name the container, not the sub-mode whose layout
  they actually play;
* **10 charts** use `#<tag>-<song>.ez` (`#5k`, `#7k`, `#7s`, `#o2christ`,
  `#12yog`) instead of `<mode>1p-<song>.ez`.

Every one of those songs carries 23 or more ordinary charts beside them, so
nothing is unreachable in a real session - this only bites when a chart is
handed to `ez2play` by path. **`--mode` now overrides the inference** for
exactly this case (a CV2 chart wants its SUB-mode: `--mode AndromedaMix`),
and the error says so when it cannot work it out.

## Looking at assets

`ez2asset` needs your own game data and your own unpacked executable. Nothing
it reads or writes may be committed.

    ez2asset info  "…/Final EX/system/modeselect/0_black.abm"
    ez2asset png   "…/Final EX/system/BattleMode/count_mask.abm" /tmp/out.png
    ez2asset sweep "…/Final EX/system" --exe original/EZ2AC_Unpacked.exe

`sweep` is the real test. The game ships ~290,000 files and every one is a
free test case; the format rules in `EZ2DECOMP/docs/PORTING.md` section 8 were all
found by sweeping, not by reasoning about three sample files.
