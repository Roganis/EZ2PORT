# Benchmark & troubleshoot - the cabinet's own test tools (roadmap, written 2026-10-09)

What to build, in order, to give the test menu's PORT SETTINGS a fifth page,
**BENCHMARK & TROUBLESHOOT**: a suite of tools that measure frame rate,
frame pacing, motion, input and audio latency **on the cabinet, with the
cabinet's buttons**, and write what they found to one file that can be sent
back. Each step says what to change, where, and how to prove it, so it can be
done without the history behind it.

Read first: LATENCY.md (what has been measured and how), PERF-REVIEW.md, and
the frame-pacing notes in WINDOWS.md (the switches tried on the cabinet).
`tools/ez2play/portmenu.c` is the page model this hangs off.

## Status (kept current as steps land)

| step | state |
|---|---|
| 0. owner's decisions (Q1-Q8 below) | DECIDED 2026-10-09 (see "Owner's decisions") |
| P. platform prerequisites (P1-P6) | DONE 2026-10-09 (tests: frame_stats, bench_report, input_channel) |
| 1. the page, the tool harness, SYSTEM INFO, SAVE REPORT | DONE 2026-10-09 (screenshots; a scripted SAVE REPORT in a scratch config; frame_stats' hitch rule) |
| 2. FRAME PACING | DONE 2026-10-09 (screenshot; a scripted 20 s play-loop recording into a saved report, scratch config) |
| 3. MOTION TESTS | DONE 2026-10-09 (screenshots of the four patterns, a scripted run cycling them) |
| 4. PERFORMANCE OVERLAY | DONE 2026-10-11 (screenshots in play and on the DISPLAY page; portcfg test) - with a per-song line in ez2play.log |
| 5. PLAY BENCHMARK | not started |
| 6. INPUT CHECK | not started |
| 7. AUDIO & A/V SYNC | not started |
| 8. docs, and what happens to the environment switches | not started |

## Why (the owner, 2026-10-09)

The cabinet's judder has been chased for a week through **environment
variables and phone photos of a log**: `EZ2_TRACE_FRAMES=1` for the `frames:`
and `clock:` lines, `EZ2_TEST_SCROLL=1` for the white and yellow bars,
`EZ2_REFRESH_HZ`, `EZ2_GL_HARD_SYNC`, a dist zip per idea, and a visit to the
arcade to learn what each one did. Every round trip is a day. The owner's
verdict on the last build was "still not great", with no numbers attached,
because getting numbers off the cabinet is the hard part.

What that needs is not more instrumentation - most of it exists - but a
**place on the machine** where an operator can:

* see the numbers live, and change a setting and see them change;
* run a test that answers one question ("is the display chain dropping
  frames, or is our clock uneven?") without knowing which variable to set;
* save everything to one file that can be copied off on a USB stick.

And the same page answers the questions a player asks ("is my pedal
chattering?", "how late is the sound?") without a developer present.

## What exists today (and is reused, not rebuilt)

| piece | where | what it gives |
|---|---|---|
| frame trace | `platform/gl/gl_platform.c` `ezBeginFrame`, `EZ2_TRACE_FRAMES` | per 2 s: frames, fps, mean, swap vs rest split, worst; presented/skipped/missed from the late present. **Only to the log.** |
| clock trace | `ezTraceClock` (same file), fed by play.c | the steps of the play picture's clock: mean, spread, min, max. **Only to the log, only in play.** |
| late present | `platform/common/ezlate.[ch]` | the refresh estimated from swaps that blocked; presented/skipped/missed counters |
| display refresh | `ezDisplayRefreshHz()` | what Windows/SDL reports for the mode (the rational where given) |
| vsync state | `ezVsyncActive()`, `ezSetVsync`, `ezSetHardSync` | live-switchable (the DISPLAY page does it) |
| scroll bars | `tools/ez2play/play.c`, `EZ2_TEST_SCROLL=1` | white bar = 4 px a drawn frame; yellow = same speed from the play clock |
| inspector | `platform/common/ezinspect.[ch]`, F12 | an overlay drawn over any screen, after it, before the shot - the place a HUD goes |
| input events | `ezInputEvents`, `EzInputEvent.time_ms` | timestamped presses and releases - **whole milliseconds only** |
| audio clock | `ezAudioTimeMsF()`, `ezAudioActiveBackend()`, `ezAudioAcquiredExclusive()` | the device position; which backend actually came up |
| settings writer | `ez2/portcfg.[ch]`, `portmenu.c` | the page model: rows name settings, steps apply and save |
| test hooks | `EZ2_TEST_PAGE=port.<page>`, `--frames`/`--shot`, `EZ2_ORACLE_SCRIPT` | a page opened directly, screenshotted, and driven by scripted buttons in a scratch `XDG_CONFIG_HOME` |

## Ground rules (every step keeps these)

1. **Cabinet buttons only.** No keyboard on the machine. Every tool uses the
   test menu's own keys: 1P START up / 2P START (and SERVICE) down, FX1 /
   TEST to enter or step, FX4 to step back, and **TEST leaves a tool**. A
   tool that needs more inputs (the input check) says on screen which button
   does what. Nothing may need F12, Escape or a mouse.
2. **A tool changes nothing outside itself.** Toggles a tool offers for an
   A/B (vsync, hard sync) are in force while the tool runs and put back when
   it leaves, unless the operator saves them (Q1). No tool writes the game's
   files; the report is the only file a tool writes.
3. **The numbers are the platform's, not re-derived.** Statistics live in
   ONE place each (the frame ring, the audio stats, the input log) and both
   the screen and the report read them, so the page and the file cannot
   disagree.
4. **Pure arithmetic goes in ez2core and is tested there** (percentiles,
   spread, chatter detection, tap offsets, the report's text). The tool
   screens are thin.
5. **Faithful mode hides it**, as it hides PORT SETTINGS.
6. **Nothing here costs a frame when it is not open.** The rings the tools
   read are fed always (they are a few stores a frame); everything else runs
   only while its tool is on screen. The overlay (step 4) is off unless set.
7. **English, the test menu's font and colours**, the page's footer saying
   what the buttons do. Screens draw with `ezFillRect` / `ezDrawLine` /
   `ezDrawText` only - no art, no theme - so they work with an empty tree.

## P. Platform prerequisites

Small, separate commits; each one useful on its own.

**P1. A frame-time ring.** `ezFrameHistory` in platform.h: the last 1024
PRESENTS - the interval since the previous present's return, the swap's own
time and the work before it - written in `ezPresent` **always**. A reader
copies a window out (single writer, the game thread). The figures are
`ez2_frame_summarize` (ez2/framestats.h). *As built:* the per-present sample
is what the eye sees, so the ring is of presents, not of `ezBeginFrame`
passes; `EZ2_TRACE_FRAMES`'s own counters are left exactly as they were, so
the `frames:` lines cannot change. *Proof:* test_framestats.

**P2. The clock ring.** `ezTraceClock`'s steps into a ring of the same shape,
fed always while play runs (today only with the trace on). *Proof:* the
`clock:` line unchanged; the ring's spread equals it.

**P3. The refresh as measured.** *As built:* `ezlate.c` does not measure
the refresh - it takes the mode's - so the measurement is in the summary
instead: `blocking`, the share of presents whose swap took 2 ms or more (came
back on a vblank), and `measured_hz`, the median interval between those,
given only when at least half block (a queueing swap says nothing about the
screen). Shown beside `ezDisplayRefreshHz()`. *Proof:* test_framestats (a
59.94 Hz screen read as 59.94 where the mode said 60; repeats ignored; a
queueing driver gives no figure).

**P4. Sub-millisecond input timestamps.** `EzInputEvent` gains `time_ns`.
*As built:* the entry points keep their millisecond signatures (judgement and
debounce unchanged); `ez2_input_stamp_ns` stamps the next call with the SDL
event's own nanoseconds (keys, pad buttons and hats - the cabinet's bridge
arrives as a pad) or the frame's settle time, and an unstamped call carries
its milliseconds' worth. *Proof:* test_inputchannel.

**P5. Audio statistics.** From the mixer (`platform/common/ezaudio.c`, all
three backends share `mix_into`): the period in frames, the interval between
mix calls (mean, spread, worst), and the **drift** of the device clock
against the wall clock in ppm. `ezAudioStats()` / `ezAudioStatsReset()`.
*As built:* lateness, not underruns - a mix call more than two periods after
the last counts LATE; whether the device actually ran dry cannot be told the
same way on every backend, so the page says "late", not "underrun".
*Proof:* numbers on the home machine against LATENCY.md's measured 11 ms /
128-frame figures; a forced stall (sleep in the game thread) does not move
them, a forced stall in the mixer does.

**P6. Report text.** `ez2/benchreport.[ch]` in ez2core: append sections and
`key = value` lines to a buffer, write it to
`<config>/benchmark-YYYYMMDD-HHMMSS.txt`. Every tool adds its section;
SAVE REPORT writes the lot. *Proof:* tests/test_benchreport.c.

## 1. The page, the harness, SYSTEM INFO, SAVE REPORT

**The page.** `portmenu.c`: a fifth hub row, **BENCHMARK & TROUBLESHOOT**,
and a `P_BENCH` page of door rows (`PR_TOOL`, one per tool) plus captions and
BACK, following the other pages' table form. Steps 2-7 each add a row.

**The harness.** `tools/ez2play/bench.c`: `bench_run(tool)` owns the loop
every tool shares - pump, the tool's `frame()` and `draw()`, the footer with
its button legend, TEST to leave, the cabinet's menu keys routed to the tool,
`--frames`/`--shot` honoured so each tool can be captured, and the
restore-on-leave of anything the tool changed (rule 2). `EZ2_TEST_PAGE`
learns `port.bench` and `bench.<tool>` so a tool opens directly.

**SYSTEM INFO** (a tool, one page of text, FX1 for a second page):
build and git hash; OS; CPU; GPU vendor, renderer and GL version (from GL);
display: the mode, reported and measured refresh (P3), fullscreen mode in
force, window and canvas size, vsync and hard sync in force; audio: backend
asked for and **in force**, device, exclusive acquired or not, period (P5);
input: bound devices (pads, the HID bridge, turntable mode); every
settings.ini value in force, marking the ones a launch flag overrode; theme
chain and whether scenes may draw; the songs root, user-song count,
loudness.ini count.

**SAVE REPORT** (a row on the bench page): writes SYSTEM INFO plus every
tool's last results (P6) to the report file and shows its path, the way the
settings footer does. Also copies the last 500 lines of `ez2play.log` in.

*As built:* frames are judged for HITCHES against the loop's own median
interval, not the screen's refresh - the menus run 60 fps on a 240 Hz
monitor and are not late every frame (framestats.h `late`). Page 2 lays the
settings out in two columns, a launch flag's override marked in yellow.

*Proof:* screenshots of the page and both SYSTEM INFO pages (EZ2_TEST_PAGE);
a scripted run (scratch config) that enters SAVE REPORT and a check that
the file exists and holds every section; test_benchreport.

## 2. FRAME PACING

The answer to "is it smooth, and if not, where does the time go" - live.

* A **frame-time graph** across the screen: the last ~300 frames as
  vertical bars from the frame ring (P1), a horizontal line at the refresh
  interval (16.7 ms at 60 Hz) and at twice it; a bar is coloured by what the
  frame was: presented on time (green), presented late (yellow), a missed
  refresh (red).
* Below it, the numbers, refreshed twice a second: fps; mean, p50, p99,
  worst frame; the **swap / rest split** (GPU-or-vsync wait against our own
  work - which of the two is the budget); presented / skipped / missed;
  refresh reported vs measured and whether swaps block (P3).
* **Live toggles on FX buttons**, each shown with its state: FX2 vsync, FX3
  hard sync, and (Q1) fullscreen mode. A toggle starts a fresh 10 s window
  so before and after compare cleanly.
* **A load slider** (SERVICE/START): draw N extra full-screen quads a frame
  (0..64) to find the headroom - at what load does `missed` start rising.
  The cabinet's margin is the number that says whether a theme's 3D field
  is affordable there.
* RECORD (FX1): a fixed 20 s capture into the report: the per-frame series
  as a compact histogram plus the summary, for each toggle state that was
  tried.

*As built:* the buttons are FX1 record, FX2 vsync, FX3 hard sync, FX4 the
loop (MENU = frame_pace's 60, PLAY = unpaced with the late present choosing
the passes that draw, as play.c runs), 1P/2P START the load in steps of 8
blended full-screen layers, SERVICE saves vsync and hard sync (Q1's SAVE
THESE). No fullscreen toggle: Q1 was answered "temporary" without it, and a
mode switch re-syncs the CRT. A recording reads the presents it has not seen
through `ezFrameHistorySeq`, so 20 s at any rate is whole. The bars are
coloured against the window's own median (green, over 1.5x yellow, over 2.5x
red), with lines at one and two refreshes. "Before the swap" is said to hold
the menu's 60 fps sleep or the play loop's passes, not only the game's work.
Under the oracle's scripted input every present is paced to 60 Hz, so a
scripted run proves the mechanics, not the screen.

*Proof:* screenshot; on the home machine a scripted run toggling vsync shows
the measured fps change (144 -> unpaced) and the report holds both windows;
unit tests for the percentile/histogram helpers in ez2core.

**At the arcade (2026-10-09, b2656)** - FRAME PACING, play loop: 83 fps with
vsync and hard sync off, 60 with vsync, 73 with hard sync, **30 with both**.
Two findings, both fixed in b2657:

* The page measured ITSELF: `ezDrawText` is a quad per lit pixel, and the
  page's ~15 lines cost the cabinet ~11 ms a frame. The tools now draw text
  through a texture cache (`ezTextTexture`, one quad a string) and refresh
  their figures four times a second: 4.6 -> 1.0 ms of CPU a frame on the dev
  machine.
* The late present (platform/common/ezlate.c) turned a long pass into a
  steady HALF frame rate under vsync + hard sync: its draw estimate was
  capped at a third of a refresh, so an 11 ms pass started too late; and a
  miss was counted only when a swap blocked more than 1.5 periods, which a
  frame finished just past its vblank never does - so the margin never grew
  and every frame re-anchored late. A miss is now judged against the vblank
  the present AIMED at, and the estimate may grow to a refresh less the
  margin. The game's own play passes (4-5 ms on the cabinet) sat right at
  the old cap: a heavy song or the 3D theme could hit the same 30 fps.

**At the arcade again (b2657)** - vsync + hard sync, play loop, load 8:
59.6 fps, p50 16.69, p99 17.45 ms, 1 hitch in 216 (at the window's start,
just after the switch) - the 30 fps is gone. Unsynced with load 8: 394 fps,
2.6 ms a frame: plenty of headroom. And the CRT's real refresh, measured off
blocking swaps, is **59.91 Hz** where Windows reports 60.00: with hard sync
the late present re-anchors on every vblank and follows it; without, its
timeline free-runs at the reported 60.00 and drifts a frame every ~11 s -
keep both on (the defaults). Fixed in b2659: the page measured "211.50 Hz"
with vsync off (hard sync's glFinish is a wait for the GPU, not the
screen) - the refresh is now measured only under vsync; and a window starts
again ten frames after a switch, so the driver's own changeover is not
counted.

## 3. MOTION TESTS

The answer to "the numbers are fine but it still judders" - by eye, or by
phone camera. Four patterns, FX1 cycles them, START/SERVICE change speed:

* **SCROLL BARS** - `EZ2_TEST_SCROLL`'s two bars promoted to a test: WHITE
  moves N px per **drawn frame** (no clock: a stutter is the display chain
  repeating or dropping frames), YELLOW moves at the same speed from the
  **play clock** (a stutter in yellow alone is our timing). The question
  the last arcade visit was supposed to answer, without a variable.
* **NOTE STRIP** - five lanes of real notes (the 5KeyMix panel's note
  texture, or a plain bar with an empty tree) scrolling at a chosen speed
  (1.0x..8.0x) at the chart's beat - the exact motion a player watches,
  with the play loop's own late present and clock.
* **FRAME-SKIP CHECKER** - a row of 10 boxes, one lit per refresh in turn.
  A phone photo at 1/10 s exposure shows each box lit once: a box missing
  is a dropped frame, a box twice as bright a repeated one. Settles a
  scaler/converter between the PC and the CRT, which no software can see.
* **UFO** - a block crossing the screen at exactly 1, 2, 4, 8 px per frame,
  the classic pursuit test: blur and stutter judged by eye at known speeds.

Each pattern shows its own frame counter and the measured refresh, so a
photo carries the context. The fractional-step caveat goes on screen too: at
some speeds a 480-line screen steps 6-7-7 px, which is the original's motion
as well, not a fault.

*As built:* the yellow bar, the note strip and the block's lower row move by
the play field's own picture clock, computed as play.c computes `disp` (the
wall clock following the sound card slowly, plus the late present's lead),
and every frame feeds ezTraceClock, so the page shows the clock's steps and
spread live - the `clock:` line, without a log. The note strip is plain
bars (motion, not art, is the question) at the play field's 48 x 1.6 x speed
px a beat, 150 BPM. The loop starts as the PLAY loop, the sync switches are
FRAME PACING's (one shared, restore-on-leave helper), and the speed caption
says when a speed lands as uneven whole-pixel steps by design.

*Proof:* screenshots of each pattern; a scripted run cycling them; the
NOTE STRIP's per-frame offsets logged and checked against the expected
constant step under `--fast`.

## 4. PERFORMANCE OVERLAY

A setting, `PerfOverlay = off | fps | full` on the DISPLAY page (and in the
bench page's list), drawn by the inspector's hook (`ezinspect`, after the
screen, before the shot) so it is on **every screen including real play**:

* `fps`: fps and worst frame of the last second, one line in a corner.
* `full`: plus the swap/rest split, missed count, and in play the clock's
  spread (P2) and the audio period/underruns (P5) - the `frames:`/`clock:`
  lines, live, while the judder happens.

Off by default; the overlay never draws in faithful mode or into the oracle
recordings. *Proof:* screenshots in play (`--auto --fast`) with each level;
an oracle run with the setting on shows no extra draws (it is suppressed).

*As built (2026-10-11):* platform/common/ezperf.c, drawn by ezEndFrame
before the inspector, through the canvas anchor, putting back the blend and
text scale (ezGetBlend, ezGetTextScale); each line one ezTextTexture rebuilt
only when its words change, the figures four times a second over the last
second of presents. The play-clock line shows only while a song feeds the
clock (ezClockHistorySeq). A row on the DISPLAY page and on the bench page.

**And one line per song in ez2play.log**, always on, because the cabinet's
log said nothing about real play ("sometimes the motion isn't smooth",
2026-10-11): `song: <chart> - N frames, fps, H hitches - worst X ms at m:ss,
...; clock steps, spread, worst; vsync, hard sync; window, exclusive or
borderless, the refresh reported and measured, the share of swaps that waited`
(the last part since 2026-12-23). play.c feeds an
`ez2_frame_acc` (framestats.h) with every present after the READY count and
the song time it showed. SAVE REPORT also logs where it wrote.

## 5. PLAY BENCHMARK

A repeatable score for "is this build/machine/setting faster or slower":

* Plays a **fixed chart** (Q3) with auto-play, BGA on, the theme in force,
  for 60 s, **twice**: vsync off (raw throughput: fps, p1-low, worst, the
  swap/rest split) and vsync on (pacing: missed, clock spread).
* Then, if a theme is enabled, once more with the theme off - the cost of
  the skin, as one number.
* Shows the results as a table and adds them to the report; keeps the last
  run's figures so a second run shows the difference ("+12 % fps, missed
  4 -> 0").
* The player's settings are untouched (rule 2): the run sets what it needs
  for itself and puts it back.

*Proof:* a run on the home machine, report section checked; the same run
twice gives figures within a few percent (it is a benchmark only if it
repeats).

## 6. INPUT CHECK

The answer to "is my pedal chattering?", "is the turntable dropping
counts?", "how fast does the bridge report?":

* **Live log** of every input event, newest at the top: channel name, press
  or release, time since the previous event on that channel to 0.1 ms (P4).
* **Chatter detector**: per channel, the count of a second edge within N ms
  of the previous one (N = 2..50 ms, stepped on the page), against the
  `Debounce` and `ReleaseDebounce` in force - and a **suggested value**:
  the smallest debounce that would have removed every chatter seen while
  keeping every real double press (a press-release-press slower than the
  suggestion). One button press applies it (and saves - it is a setting).
* **Press rate**: mash a button for 5 s; presses per second and the
  interval histogram - a dead spot or a doubled report shows as a gap or a
  spike.
* **Turntable**: counts per second, direction changes, and the largest step
  between two reads (a dropped count shows as a jump) - per side.
* **Report rate** of the HID bridge where the platform can see it (reports
  per second, interval spread).
* This page needs the menu keys for itself, so it is left with TEST only,
  said on screen; the cabinet's other buttons are being tested.

*Proof:* unit tests for the chatter detector and the debounce suggestion
(synthetic event streams in ez2core, bounces of 1-10 ms); on the page, a test
hook that injects a burst of timed edges through `ezInputInject` (a scripted
press lasts at least a frame, 16.7 ms, so the oracle script cannot make a
3 ms bounce) and a screenshot of the counts.

## 7. AUDIO & A/V SYNC

What software can measure, and the help to measure what it cannot:

* **The path in force** (P5): backend asked for and in force, device,
  exclusive acquired, period in frames and ms, mix-call interval and its
  spread, underruns since the page opened, device clock drift in ppm. A
  warning line when an obvious fix exists ("shared mode: exclusive would
  save ~2.9 ms - AUDIO OUTPUT on the SOUND page").
* **FLASH + CLICK**: a full-screen white flash and a click on the same
  frame, once a second (or on each button press). Filmed with a phone in
  slow motion (240 fps), the frames between the flash and the waveform's
  click are the **real end-to-end A/V offset** - the one number LATENCY.md
  says only a camera can settle. The screen shows the camera recipe.
* **TAP TEST (audio)**: a click every 500 ms; the player taps any key on
  the click. After 32 taps: the mean offset and spread. **TAP TEST
  (video)**: the same with a flash and no sound. The two means together
  separate the audio path from the video path (the human's own reaction
  cancels in the difference); the result is reported, not applied (Q2).
* **Key-to-sound** (on button press, a keysound plays, as in play): with
  the phone filming the button and the speaker, the press-to-sound time on
  the real cabinet - the latency a player feels.

*Proof:* unit tests of the tap statistics; on the home machine the audio
tap mean against LATENCY.md's 11 ms software figure (plus a human offset)
and the A/V difference near the known buffer; screenshots.

## 8. Docs, and the environment switches

* README "Benchmark & troubleshoot" section, LATENCY.md pointing at the
  tools as the way to measure a cabinet, WINDOWS.md's "things to try on
  the cabinet" rewritten around the page (each lever named with the tool
  that tells you whether it worked).
* `EZ2_TRACE_FRAMES`, `EZ2_TEST_SCROLL`, `EZ2_REFRESH_HZ`, `EZ2_GL_HARD_SYNC`
  **stay** (scripts and the oracle use them; a log is still the way to
  capture a whole session) but are documented as the developer's forms of
  the page's tools.

## Owner's decisions (2026-10-09)

| | decided |
|---|---|
| Q1 | **Temporary.** A tool's toggles are put back when it is left; a SAVE THESE row writes them. |
| Q2 | **Report only.** No timing-offset setting. |
| Q3 | **A heavy 14Key chart with a movie BGA**, fixed, so runs repeat and cabinets compare. |
| Q4 | **As recommended:** a setting, default off, every screen. |
| Q5 | **The config folder only** - no copy to a USB stick. |
| Q6 | **Apply on a deliberate press**, before and after shown. |
| Q7 | **P + 1 + 2 + 3 first**, then 4, 5, 6, 7. |
| Q8 | **Nothing else** - the suite is the eight steps above. |

The questions as they were asked:

* **Q1. Live toggles in a tool: kept or temporary?** Recommended:
  temporary, put back on leaving, with a SAVE THESE row that writes them.
  (The alternative - every toggle saved at once like the settings pages -
  makes an A/B leave the cabinet in whatever state the last test was.)
  And may the pacing page switch **fullscreen mode** live (it re-creates
  the display mode; on the CRT that is a visible re-sync)?
* **Q2. The tap tests' result: report only, or a new timing setting?**
  The port has no audio/judgement offset; adding one is a gameplay change
  (fidelity rule). Recommended: report only now; decide on a setting once
  real cabinet numbers exist.
* **Q3. Which chart does PLAY BENCHMARK play?** Recommended: a fixed list
  tried in order (a heavy 14Key chart with a movie BGA from the shipped
  tree, then any 5KeyMix), so two cabinets compare; the alternative is
  "the last song played", which is more relevant but does not repeat.
* **Q4. The performance overlay on a public cabinet** - allowed in every
  screen, or only in play / only in the test menu? Recommended: a setting,
  default off, every screen.
* **Q5. The report**: the config folder, a timestamped text file, the last
  500 log lines included - or also a copy to a USB stick if one is present
  (detecting removable drives on Windows)? Recommended: config folder now,
  shown on screen; the stick later if copying it off is a chore.
* **Q6. INPUT CHECK applying a debounce suggestion** - one button press
  writes Debounce/ReleaseDebounce. Fine, or report only? Recommended: apply
  on a deliberate press, shown before and after.
* **Q7. Order**: P + 1 + 2 + 3 first (they serve the judder hunt), then 4,
  5, 6, 7. Or input/audio earlier?
* **Q8. Anything missing** from the suite - e.g. a GPU stress (theme scenes
  only), a disk/loading-time test (song select and stage loads timed), a
  network-free "what changed since the last report" diff?

With Q5 decided, SAVE REPORT writes to the config folder only and shows the
path; step 1's text about a stick does not apply.

## Size, roughly

P: 1-2 sessions. 1: 1 session. 2: 1 session. 3: 1 session. 4: half.
5: 1 session. 6: 1 session. 7: 1-2 sessions. 8: half. Each step is its own
commit (or a few), tested as it lands, and none depends on a later one.
