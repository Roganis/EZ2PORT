# The screen oracle - testing the port against the running original, alone

The port used to be checked by a person looking at the original and saying
what was right. This replaces that loop: a SCRIPT drives both games through
the same session with nobody at the cabinet, each side records what it
drew, and a comparer diffs the two recordings frame by frame.

    tools/oracle/oracle.py both scripts/title.osc --run title
    # -> /path/to/ez2oracle/title/{orig,port,report}

`orig` launches the real game through its launcher on the desktop - it
takes the screen for as long as the script runs - and `port` runs `ez2play`
headlessly (the SDL offscreen driver, no window). `report/report.md` is the
verdict, with side-by-side PNGs of the frames that differ most.

## The three pieces

**The script** (`ez2/oscript.[ch]`, one interpreter compiled into BOTH
sides so it cannot mean two things):

    screen title        # wait for the title; the frame cursor restarts at 0
    at 120              # frame 120 of that screen
    press start1 6      # START down for six frames
    screen mode
    at 300
    quit

A frame is one present. Actions land after the present of the frame they
are stamped for, so they are what the next frame's update sees - the same
relation a real press has to the frame it falls on. Nothing has a clock,
which is what makes the two sides comparable: menus in this game step per
frame, and the recording is keyed by frame.

Buttons are the cabinet's - `start1 start2 fx1..fx4 service test
p1k1..p1k5 p1pedal p2k1..p2k5 p2pedal`, plus `coin` and `tt p1|p2 UNITS
FRAMES` for the turntables.

**The recorder inside the original** (`third_party/2EZConfig-V2/src/2ez-dll/
oracle_screen.cpp`, riding the DLL the launcher already injects). It hooks,
by address in EZ2AC FINAL EX:

| address | what | why |
|---|---|---|
| 0x405d80 | `KGraphics::m405d80`, the present | one frame; the back buffer (+0x38) is locked and dumped before it |
| 0x408d00 | `KGraphics::loadTexture` | names the surface every later draw binds |
| 0x409200 | `KGraphics::findOrCreateTexture` | the video player's surfaces |
| 0x408130 | `KGraphics::m408130` | the combiner recipe a draw is issued under |
| `IDirect3DDevice7::DrawPrimitive` | every quad (via ddraw7_fix.cpp's hook) | texture, blend, four vertices |
| `IDirectDrawSurface7::Blt/BltFast` on the back buffer | the warning picture, the fades | the draws that never reach D3D |
| 0x401930 | `Obj401780::run`, the screen driver (via screen_trace.cpp) | which screen a frame belongs to |

Input goes through the launcher's own I/O-board emulation
(`ez2dj_io_input.cpp`): under a script the poll thread stands down and the
script's button levels, coin pulses and turntable positions are what the
game's `IN` instructions read. `quit` flushes and exits the process.

**The recorder inside the port** (`platform/common/ezoracle.c`) does the
same from the GL backend: every quad emitter reports to it, `ezPresent`
reads the frame back, each screen names itself through `ezOracleScreen`,
and the script's actions go in through `ez2_input_channel` and the
turntable mover.

## The recording

One folder per side:

    frames.txt     F frame screen_seq vft frame_in_screen ms draw_first draw_count pixel_index
                   S frame enter|exit vft name seq depth        I frame action
    draws.bin      116-byte records: frame type fvf tex0 tex1 mode src dst nverts, 4 x (x y u v argb)
    textures.txt   id \t name \t key \t how \t pointer
    pixels.raw     packed frames, format in frames.txt's header

`type` is 5 for a triangle strip (both sides), 1/3 for a Blt/BltFast and
2 for a COLORFILL (original), 0 for `ezFillRect` (port).

## What the comparer does, and the conventions it knows

Screens are paired by canonical name in order (`warning title mode select
play result ranking ...`), frame i with frame i. Per frame the draw lists
are diffed as multisets - a draw on one side only is reported with the
nearest same-texture draw on the other and the offset to it - and the
pixels, where both sides dumped that frame, as a mean difference and a
share of pixels off by more than 16.

Two conventions are folded before comparing, and both were measured, not
assumed:

* **Screen names.** The launcher's own labels for two vftables are wrong:
  0x48d40c ("FirstRound") is the health warning and 0x48d348 ("Round") is
  the title/attract loop. The port's `clip` helper screen is not a screen
  in the original and stays with the screen that ran it.
* **Half a pixel.** Direct3D 7 centres a pixel on the integer, so the
  original writes a sprite at x as a quad from x - 0.5; OpenGL centres it
  on the half, so the port writes x - 1 and covers the same pixels. The
  warning screen compares pixel-identical, so port + 0.5 = original is the
  rule, and the comparer applies it.

Texture names are normalised to `system/title/logo/ez2ac_logo` on both
sides (the original loads by relative and absolute path both, the port by
absolute path; case and extension vary).

## Pacing and clocks

Full screen, the game's loop is paced by the present alone (its own
17/17/16 ms sleep pacer is windowed-only), so under vsync it runs at the
monitor's rate - 234 fps on this 240 Hz desktop, four frames per cabinet
frame - and DXVK's own limiter did not take through the ddraw wrapper. The
DLL's present hook therefore holds the cabinet's 60 itself
(`oracle_screen_fps`, QPC-timed sleep and spin after the present). The
driver also turns the launcher's "VSync Frame Pacing" patch off for a
recording.

The port is run paced, not `--fast`, and on the WALL clock: under the
SDL dummy audio driver the audio clock moves but not at real time, and a
chart ran at half speed against the frames. Its late-present gate is off
too (`EZ2_VSYNC=0`): under it the play loop draws about ten passes per
swap and only the last is shown, so a frame's draw list was ten lists
deep. The recorder keeps only the pass that reached the present in any
case (`ez2_oracle_begin` discards the one before).

## Playing a chart

`gen_play.py --mode 5KeyMix --song 11stargazer --prefix scripts/head5k.osc`
turns every lane note of a chart (`ez2judge --dump-notes`) into a press on
its frame, so both sides are driven through the same performance and
their judgement, score, result and ranking can be compared. The presses are
stamped from the CHART'S OWN ZERO: both sides raise a pseudo-screen
`chart` when the song's clock starts (the original from
`KSongPlayerBase::start` @0x414630 while the play screen runs, the port
when its READY count ends), the script waits on `screen chart`, and from
there it advances by elapsed 60 Hz time rather than by presents - the
play screen is keyed on the clock, and under a loaded GPU the original
held 53 fps against the pacer's 60, which drifted frame-stamped presses
off their notes.

THE PORT'S MARK IS LATCHED, and has to be: `ready_frame` is derived from
the wall clock, so a single long frame steps it past the count's last one
and an equality test never fires at all. When that happened the whole
stage recorded as one `play` screen - 6782 frames of it on a catch run,
with no `chart` at all - and the comparer paired a chart against a READY
count, which reads as a collapse across every screen after it rather than
as the recording fault it is.

Frames re-base at `chart` in the recordings too, so the
comparer pairs play frames from the same note-clock zero on both sides
(the zero falls at play frame 316 on the original and 380 on the port;
SCREEN-AUDIT.md, the READY count).

## Navigating the mode select

Measured on the original: FX1 held while START is pressed steps to the
next page (LIGHT, STANDARD, COURSE, CASUAL, SPECIAL); the turntable moves
the cursor: a spin of ONE unit a frame for five frames moves exactly one
plate on both sides (a spin that crosses the screen's threshold of 20,
21 or 24 units, moves two - the digital edge and the accumulator both
step). Key 1 confirms. On the song select key 1 picks the song and opens the
difficulty page, and a second key 1 confirms it; a press during the entry
phase is ignored. `scripts/head*.osc` reach every mode this way.

## What the launcher adds, and is off for a recording

2EZConfig's own features - instant keysound, late input sampling, the 2P
ranking patch, the vsync pacing patch - are not the original's behaviour,
and the driver turns them off in game-settings.json for the duration of a
recording (and restores the file after, from a backup that survives a
killed run). Two of its features stay ON because they correct DXVK toward
the cabinet's own hardware rather than change the game: point filtering
(D3D7's default sampling, which the game never overrides) and texel
alignment. Measured: with them off the warning screen, pixel-identical
before, differed by a mean of 15.

## Limits

* **THE ORIGINAL'S RECORDINGS HAVE NO BGA, AND THE PORT'S DO.** Measured
  2026-09-08: the original draws NOTHING behind the field on any chart -
  its largest draw on a 5-key frame is the 155x372 lane fill, and the
  right half of the screen is black - while the port plays the song's
  `.spv` full screen. The song ships one (`video/11stargazer/`), the
  cabinet plays it, and the owner confirms the original is supposed to:
  the movie is ASF/WMV and wants Windows Media through the launcher's
  Proton prefix, which is not decoding it here. **So this is the
  HARNESS's limitation, not the port's, and the port must NOT be changed
  to match it** - matching would be a fidelity regression. It is why
  every chart row prints `video` in the pixel column instead of a
  number, and it costs one unmatched full-screen quad a frame in the
  draw list. Fixing it means giving that prefix a WMV decoder; nothing
  in this repo can.
* Recordings are the game's own pictures. They live outside the repo
  (`$EZ2_ORACLE_RUNS`, default `/path/to/ez2oracle`) and
  must never be committed. A frame is 1.2 MB; `--pixels N` dumps every
  N-th frame of each screen (3 by default).
* Random choices (song order, a random mode) are not seeded on either
  side yet; script around them.
* The original's I/O is the emulated board: nothing here tests a real
  HID device or a real turntable's encoder.
* Anything the original draws through a path not listed above would go
  unrecorded - the draw count per frame in `frames.txt` is the check.
