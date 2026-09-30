# Fidelity review - the port against the original, 2026-09-28

A whole-port sweep, subsystem by subsystem, of what the port does against
what the original does: the decomp's `src/` read side by side with the port,
and the original's disassembly (`original/EZ2AC_Unpacked.exe`) where the two
disagreed or the decomp's C was suspect. Five areas: judgement and scoring;
chart, time and scroll; the session and ranking; the select screens; audio,
backgrounds and input. Nothing below repeats an item `NEEDS-OWNER.md`,
`REQUESTS.md`, `GAMEPLAY-AUDIT.md` or `SCREEN-AUDIT.md` already carries as
open.

## The shape of it

**The scoring core is authoritative, and now proves more of itself.** The
differential oracle (`oracle/run.sh`) compiles the original's own sink,
grader and rank with the VC7.1 toolchain and runs them against the port:
**7608 cases, 0 differences** (6912 before this pass, plus the new break-run
arm below). Grade ladders, note values, gauge arithmetic, the CV2 latch, the
two-player raise, the CRT `rand()` - all identical.

**The drift is in what sits around the core, in the app.** Every divergence
found lives in `tools/ez2play/*.c` or in which argument the app passes to a
correct `ez2/` function, and none of that is reachable by a unit test. The
three recurring shapes:

1. **A right function called with the wrong argument** - `ez2_score_grade`
   existed and the result screen called the keys ladder; the judge widening
   knew CV2's +1 and both callers passed 0; `ez2_score_game_over` existed and
   the session was fed player one's flag.
2. **A global misread once and built on** - `g_1b5f19c` read as the stage's
   age (it is the run of combo breaks); `g_mixStyle` confused with the panel
   style cycler.
3. **A unit dropped at a boundary** - the game rescales every record x4 at
   load; the shuffles took game-tick constants and applied them to .ez ticks.

## Fixed in this pass, each with a test that fails on the old code

| # | What was wrong | Evidence | Test |
|---|---|---|---|
| F1 | **A radio course played on after dying on stage 1.** The first-stage latch *raised* radio's game-over threshold from 0 to 1. | `runRadioMix` @0x416d60 has no round test; `m4204b0` @0x4204b0 latches `g_1b2ea28` on any death | `session_flow`: radio death on stage 1 = one game, game over |
| F2 | **Two players: player one's death alone ended the session.** | `m4204b0`: with two in list A only `n > 1` raises | `ez2_score_game_over` (already tested) now feeds the session |
| F3 | **The ranking write kept duplicate names**, evicting a stranger. | `m456b20` @0x456b20's `at`/`already` walk | `ranking`: blocked, replaced-in-place, space-padded compare, on disk |
| F4 | **Two-player ClubMix / Catch / SpaceMix showed a mode intro** between stages. | only five runners carry the `countListA() >= 2` arm (moderunner.cpp) | `mode_lanes`: `ez2_mode_duo_intro` |
| F5 | **CV2Mix judged with windows 2 ticks too wide** at every tier. | 0x43078d: `cmp g_1b2eb6c, edi(=0)`, +3 / +1 arms | existing widening test; callers now pass the mode |
| F6 | **A dead gauge ended the stage ~50 ticks later regardless of play.** `g_1b5f19c` is the run of consecutive combo breaks (+1 at 0x42e720, 0 at 0x42e78d), and the gauge-over needs a dead panel **and** a run of 50 (0x429322). RubyMix's run only counts from the death (0x42e710). Two players never run the ramp (0x424f9b). | disassembly | **new oracle arm `--breaks`**: 696 cases against the original's own sink; `score_judge`: `test_gauge_over_run` |
| F7 | **The CV2 result grade used the keys ladder** (a perfect CV2 play stamped S4, not S). | `m42e190` @0x42e190, stamps @0x4ae1f8 | `ez2_score_grade` (already oracle-checked) now used on the result |
| F8 | **Tempo warps (>1000 BPM) were dropped**: 34 shipped charts played seconds of silence (12yog-piu: 132.6 s against 123.0 s). | `applyEvent` @0x40fc50 -> `setSpeed` @0x40f5c0, unclamped | `chart_parse`: `test_tempo_warp` |
| F9 | **RANDOM gave the same layout every play** (seed fixed at 1). | `srand(time(0))` in `EZ2AC::EZ2AC` @0x414ea0 | - (`--order-seed` still pins one) |
| F10 | **The scroll-rate ease ran per loop pass** (hundreds a second), so a 370 ms ease finished in ~30 ms. | `chaseKeysScrollRate` once per `Panel::update2` @0x429dd0 | - (app loop) |
| F11 | In 2P the stage record's rate/grade divided by **both** fields' notes. | - | - |

Infrastructure, same pass: `oracle/run.sh` looked for the port under the
decomp (`$ROOT/port`) since the repo split and **failed on every run** - it is
the suite's only test against the original's own code. And the Windows half
of `check.sh` could not configure: the cross-built ffmpeg's pkg-config files
(gitignored, `thirdparty/ffmpeg-win/lib/pkgconfig`) carried the old absolute
path; rewritten locally. `thirdparty/ffmpeg-7.1/`'s configured build tree
still has it and would need a reconfigure before an ffmpeg rebuild.

## Open - confirmed, not changed here

Ranked by what a player notices. "Confirmed" means read in both codebases
(and the disassembly where noted); the reason each was left is given.

### Audio - the largest remaining gap

**A1-A3 FIXED 2026-09-28**, as one model rather than three patches:
`ez2/kezvoice.[ch]` is KEZPlayer's voice bookkeeping, and every sound the
play screen makes - press, backing, autoplay, catch - goes through it.
`tests/test_kezvoice.c` pins it against the bytes (21 cases); a scripted
6dancewith HD play with every other long note let go early cut exactly
those 13 and none of the 13 held out (`EZ2_TRACE_VOICES=1` shows it).

- **A1 - the track VOLUME records** now write the entry's +0x18 (applyEvent
  kind 4) and every later trigger on that track multiplies it in: on
  6dancewith HD the backing tracks 22..29 play at -630, the chart's 111.
- **A2 - a voice belongs to a SAMPLE, two buffers each, round robin**
  (m40f650 @0x40f650); a track entry points at the one it last bound, and a
  different sample leaves the old buffer ringing unless the note's byte 9 is
  0x14 (m40fbf0 @0x40fbf0). The backing tracks had played each sample on one
  shared voice; they now have their own entries too.
- **A3 - a release before a live hold's tail** (head hit, `start + width -
  1` not reached) is graded against the tail, and a FAIL or no window stops
  the lane's buffer (0x4268c0, slot 33 @0x4100d0). The original draws the bar
  12/24 game ticks short of that tail (Panel::m42a630), inside every shipped
  GOOD window, so letting go at the drawn end rings on.
- Not read, so not modelled: which samples the loader STREAMS (one buffer,
  not two). `tools/ez2render.c`, the offline renderer, still mixes the old
  way.

- **A4 FIXED 2026-09-28. 8-bit .ssf played silent** (4 files:
  `9rendevu/2-m52_h.ssf`, three in `8disease`): both mixers skipped
  `bits != 16`. `ez2_ssf_sample` now reads every width the parser takes -
  8-bit UNSIGNED (0x80 silence, as DirectSound takes the WAVEFORMATEX
  readSsfHeader @0x40cdf0 hands it), 16/24/32 signed - and the live mixer
  and `ez2render` both read through it. `test_audio`: each width, and the
  shipped 8-bit file has signal.
- **A5 FIXED 2026-09-28.** The keysound's nearest-note pick used the frame
  clock; reseedLane gets the same `max(clock - 5, 1)` stamp as the judge
  (0x40f450), whose port equivalent is the key's own edge - the pick uses
  it now. And a note an `.ezi` names twice keeps its LAST sample, as
  `loadEZI` @0x411090 stores line by line (one shipped file); the loader
  kept the first. `test_audio`. Left as it was: `loadEZI` abandons the
  whole file - every sample - when one fails to load; the port skips the
  one.

**Traps in the decomp's C found on the way** (the binary is right, the C is
not): `reseedLane`'s midpoint picks the wrong neighbour
(`src/kezplayerslots.cpp`); `handleEvent`'s kind 1/2 are press/release
swapped (`src/playerslot.cpp`); `judgePress`/`judgeRelease` names are swapped
between 0x426700 and 0x4268c0 (`src/judge.cpp`). Filed in REQUESTS.md and
fixed on the decomp side the same day (4c1c096).

### Chart and time

- **C1 FIXED 2026-09-28. The shuffles and their hold rules used a tick 4x
  too coarse.** The game rescales records x4 at load (`EzChart::setState`
  @0x411cd0 -> `rescale` @0x411c10, `tpb = hdrC[2] * 4`), and m4246d0
  @0x4246d0 dispatches the options only after that load, so every shuffle
  constant is a GAME tick. `ez2/noteorder.c` now reads each record as rescale
  leaves it (start x4, a hold's width x4, a tap's 0/6 unscaled): SRANDOM/
  HRANDOM slice a quarter beat (12 chart ticks, was 48), PS eight beats
  (384, was 1536), the hold veto's +8 slack is 2 chart ticks, and the
  ScratchMix/Catch trim (`>= 0x1e` by `0x12`) now catches holds of length 8+
  - it used to need 30 - and takes 4.5 chart ticks, stored as length - 5
  (instalment counts exact; tail 2 game ticks early; never falls to a tap).
  The GF and Catch copies read their own tpb (f318, f334), set the same way.
  `test_noteorder`'s veto and trim cells were rewritten in game ticks, and a
  new slice test shows lane changes on 12-tick edges only. PORT-DELTAS 13/14
  (decomp side) should record the unit.
- **C2 FIXED 2026-09-28. CV2 StreetMix1st (`g_mixStyle == 7`) was not
  modelled on the play screen**: the port read `g_mix_style`, the panel
  cycler, where the original reads the CV2 entry's sub-kind
  (`ez2_cv2_submode_kind`; the director copies `g_mixStyleNames[g_mixStyle]`
  into its style tag). Now, for 4Freedom and 4Lookout's four charts: no
  READY count - `songinfo_1p.str` with the song's `_info` art and the
  looping `Wait_Player.str` in its place, the stage ready at once
  (BattleMode ctor, panels.cpp:506; update @0x41c8e0); StreetMix1st's own
  GaugeOver clip AND sound (panels.cpp:815/990); its credit plate at 740;
  and `EZ2_HOLD_MIXSTYLE7` in both the hold machine and the note counter.
  That last one is why a perfect StreetMix1st play now reads ~150%: the
  original's counter @0x42f354 takes the heads-only arm under style 7 while
  its machine pays every instalment - 735 KOOLs against a total of 502 on
  4Freedom-5s1. Faithful by the bytes; the CV2 grade caps at S.
- **C3 FIXED 2026-09-28. The speed readout.** `Effector6thStyle::update2`
  @0x41e620 takes `pct * bpm / 100` in modes 0..5, 10 and 11 and
  `g_1b2eae0 * 0.625 * pct * bpm * 0.01` in the rest, where `g_1b2eae0` is
  the file's MeasureScale in modes 6..9 and 1.6 elsewhere (@0x420640); the
  port showed the plain form in every mode, so a RadioMix chart at scale 1.8
  read 375 for 150 BPM at 250% where the cabinet shows 421. And `g_songBpm`
  is `(int)bpm` - truncated (gamepanels.cpp:6070) - where the port rounded,
  for both the song BPM and the readout. `ez2_readout_bpm`, `test_speed`.
  Not taken: `g_songBpm` reads the clock's CURRENT tempo when the panel's
  source flag is up (`bcac`), where the port shows the chart header's.
- **C4 FIXED 2026-09-28. The walk's end silences the entries.** drainQueue
  @0x40fd70 calls `m40fd20` @0x40fd20 in the step that applies the chart's
  last record: slot 5 - STOP, settled by REQUESTS' `m40f520` entry - on
  every entry's current buffer, the backing track's too. The port let every
  voice ring through the end fade. `ez2_kez_walk_end`, `test_kezvoice`;
  `EZ2_TRACE_VOICES` prints it (11stargazer: 20 buffers at 138.2 s). Found
  on the way: the stage's end counted a final long note's HOLD, where the
  walk ends at the last record's start (a long note is one record), and
  left the scroll records (type 6) out of "the last record of any type".
  Both fixed; 11stargazer's end is unchanged (its last record is a volume
  record 6 s after the last note).

### Judgement

- **J1 FIXED 2026-09-28. The wrong-key FAIL ignored long-note heads.** The
  `begin(id, now, 1|2, 1)` calls in `m4265b0` are `EzChart::search`
  @0x412020 with mode 1/2 (first after now / last at-or-before) and filter
  1, and the filter is the record's byte 4, which NoteConvert @0x410ef0 sets
  to 1 for every on-disk note, tap or hold. play.c skipped holds, and
  counted a note exactly on the window's edge (the bounds are strict).
  `ez2_judge_stray` in score.[ch]; `test_score`'s wrong-key cases.
- **J2 FIXED 2026-09-28. ALL COMBO.** The result ctor raises the stamp's
  flag from the stage record (resultctor.cpp:1182-1226): `maxCombo ==
  notes` in the keys modes, `GOOD + COOL + KOOL == notes` in the radio four,
  with `notes` the game's own total (hold instalments included). The port
  tested "no MISS and no FAIL", which says yes to a kind-6 hold whose
  unpaid instalments are in the total and not in the combo. CV2 never draws
  the stamp (drawResult gates on `g_1b2eb6c == 0`), and the session's
  `g_1b2f070` is written for one player only. `ez2_score_all_combo`.
- **J3 FIXED 2026-09-28. Kinds 7..12 commit nothing.** The keys commit
  @0x42fd90 returns at 0x42fe26 for a kind byte of 7..12 before its first
  write - no head, no combo, no readout, no hold - except under StreetMix1st
  (0x42fe04 skips the test). `ez2_score_hold_press` paid the head and
  latched the kind (which also froze a hold still running on that lane),
  and `test_score` asserted it. `ez2_note_commits`; play.c gates the press,
  autoplay and expiry paths in the keys modes. Kinds 7 and 8 still count a
  head in the total, so such a chart cannot reach 100% - as on the
  original. No shipped chart uses them.

### Session

- **S1 FIXED 2026-09-28. A radio course wrote up to four per-song tables.**
  `m456870` (does it place?) and `m456b20` (the write) both read
  `g_textSlots[g_elemCount]` and that stage's block, and the radio runners
  call the ranking once, after the last stage - so one table, the last
  song's, and an earlier stage that placed while the last did not gets no
  entry. The port's pending list now holds the stage just played only.
  Found on the way: `m456b20` reads and writes `rank_` even under the
  hidden code (it only ever pushes 0x491c68); only the place test has the
  `e_rank_` arm. `ez2_ranking_submit` now writes the plain table;
  `test_ranking` pins it.
- **S2 FIXED 2026-09-28 - the finding was wrong, and so was the port.**
  The review said TEST mid-play should release the seats instead of
  continuing the credit. An oracle run settled it the other way
  (`ez2oracle/testmid5k`): TEST pressed 150 frames into a 5KeyMix chart was
  delivered and IGNORED - no test screen, the stage played on to the end.
  The main game director never reads TEST; its only input exits
  (0x424da6..0x424e3b) are `getState(0)` and a 5 s START hold under
  `g_1b2eb44`. So the port's own in-play TEST handler (play.c stopped the
  stage and opened the test menu) was the divergence, and it is gone. What
  the runners do with `runMainGame`'s code 6 - the test screen, then
  `engineTick418e60` releasing every seat, the radio runners ending the
  course - is kept in session.[ch] (`EZ2_GAME_TEST`, `test_releases`,
  `EZ2_END_TEST`, `test_session`), but nothing known produces code 6, so
  that path is unconfirmed as reachable.
- **S3 FIXED 2026-09-28 (port-only).** An unreadable course chart retried
  forever: a failed load asks for the round again, and a course's chart is
  fixed, so the same file failed the same way. A course now ends there, as
  a course chart that is missing outright already did; a song picked at the
  select still retries (the select comes back). Not exercised by a run - it
  needs a corrupt chart inside a shipped course.
- **S4 FIXED 2026-09-28.** `ez2_menu_label` disabled every row with no
  choices and `ez2_menu_choice` re-enabled a row on every call;
  `SystemMenu::setLabel` @0x474500 opens a row ENABLED (only when its index
  is past the count - a relabel changes the label alone) and `setChoice`
  @0x474570 never touches `enabled`. The pages disable rows explicitly
  (`ez2_menu_set_enabled`: bookkeeping's read-outs, sound's row 6), and the
  app's hand patches are gone. That also fixed a live bug: bookkeeping
  re-sets its read-outs every frame, which re-enabled them, so the cursor
  could stop on them. DELETE RANKING is now a stop, as on the cabinet
  (entering it still does nothing). The port's own pages keep their note
  rows skipped, said explicitly. `test_testmenu` asserted the old rule and
  now asserts the class's.

### Select screens

- **U1 FIXED 2026-09-28. The turntable turned the song wheel and the
  difficulty column the opposite way** to `inputRubyMix` @0x43b8d0 /
  `input5KeyMix` @0x43ff00 / `inputCV2Mix` @0x441fa0 and `m444ae0` @0x444ae0
  (slot 0x0f / a positive accumulator = +1; NM toward EX). Settled by the
  kept original run of `scripts/cv27k.osc` before the change: five +1 spins,
  the original's eyecatch `o2ghost` (key 6), the port's `11ambit` (key 95).
  After it the port landed on `7happy`, key 7 - one step too far - and
  **that overshoot is FIXED too (2026-09-28)**. The kept recordings show
  every step's frame: the original stepped once per spin, on the edge, and
  never on the accumulator; the port added one a frame after the fifth
  spin's edge. A probe on the original (`scripts/ttprobe.osc`: 40 units at
  1 a tick, then 30 at 2 after a pause) settled why. `m40c4b0` @0x40c4b0
  ZEROES the total when the turntable has been still for six ticks - `d[2]
  = 0`, two ints on from `delta[side]` being `accum[side]` - so five spins a
  second apart never sum to a crossing; the port kept the total across the
  pauses. And the turntable never hold-repeats: the handlers' repeat
  counters read slots 0x1e / 0x1d, not the direction slots, where the port
  repeated every four ticks through a long spin (12 steps to the
  original's 4). `ez2_tt_accum_tick` (`test_selectwheel` replays both
  recordings) and `ezAnalogHolding`; the port now matches both runs frame
  for frame. (2026-10-01: slots 0x1e / 0x1d turned out never to be driven
  at all, so the keys' repeat went too and `ezAnalogHolding` with it.)
- **U2 FIXED 2026-09-28. Preview timing.** The dwell f_20e894 is bumped by
  the mode's handler AND by m4458d0 @0x4458d0 on the same state-4 tick
  (update2 @0x446540 calls both; m4458d0 returns while the option panel is
  up), so with the panel shut the preview comes 16 ticks after a move, not
  31; m444ae0 @0x444ae0 keeps the dwell and the preview pump running on the
  difficulty page, where the port froze it; and the pager m4445c0 zeroes it
  on a page change, where the port re-seeded the ctor's 0x1e.
  `ez2_select_wheel_dwell` / `_page`; `test_selectwheel` pins all three, and
  a scripted select run shows the preview 15 frames after a step at dwell 32.
- **U3 FIXED 2026-09-28. The turntable moved the wheel under the option
  panel.** Every keys handler wraps its step blocks and repeat counters in
  `if (f_20c6bc == 0)` (CV2's @0x441fa0 has no gate); the held-for time and
  the handler's dwell increment sit outside it. `ez2_select_wheel_gated`
  runs that tick; the test holds the scratch 200 ticks under the panel and
  banks nothing. Player two's panel (`p2_opt_page`) is not a gate here - only
  player one's `f_20c6bc` is read.
- **U4 FIXED 2026-09-28. The difficulty column.** Moving onto a song
  without your tier dropped to its first chart, NM. `m4458d0` @0x4458d0's
  clamp (0x446003..0x4461f9, jump table 0x4462cc) runs every browse tick
  (and `m444ae0`'s on the difficulty page) and steps DOWN: EX -> SHD if the
  song has it, else HD - unchecked, so a song with neither shows HD for one
  tick, loading NM, and falls to NM on the next; SHD -> HD; HD -> NM. The
  column then stays where it landed on the next song. The step keys walk
  the same ladder, which STOPS BELOW A GAP: up from HD on a song with no SHD
  stays HD, so a NM+EX song never steps to EX (the port's chart-list walk
  reached it). `ez2_select_tier_step` / `_clamp`; select.c loads the
  clamp's chart (`tier_chart`, f_20c6d4). A song with no NM chart (radio
  stages, imports) keeps the port's old first-chart rule - the game's
  column takes NM as given. The row's +0x33c (the float before NM's level,
  read when stepping down from NM) is taken as zero.
- **U5 FIXED 2026-09-28. ScratchMix's option keys.** `inputScratchMix`
  @0x43ad10 is not 5KeyMix's: page one is FX2 fader, FX3 arrangement (OFF,
  RANDOM, SRANDOM, MIRROR), FX4 its SWITCH (`g_1b2e7d0`); page two FX2 4D
  (`g_1b2ea18`, 0/1 - the 5D texture is loaded and never reached), FX3
  reverse (0/1), FX4 BGA - and the panel's cells show those rows. FX3's
  hold-repeat exists in nine handlers only (5Key, Street, 7Street, Club,
  Space, the four radio modes) and stops at skin 7 (`g_37dcea4 != 7`); the
  port repeated it everywhere and past 7. `ez2/selectopts.[ch]` is the key
  and cell table, `test_selectopts`. Other modes keep the port's existing
  layout (not re-read arm by arm here; EZ2CATCH has its own tables and is
  likely wrong the same way). 2P's panel is the port's own and keeps the
  keys layout. Nothing reads the switch or 4D yet, as with the fader.
- **U6 FIXED 2026-09-28.** Three small ones. START backed out of the
  difficulty page the timeout forced: `m444ae0` backs out only `if
  (f_bfd48 != 0)`, and the port's back-out put it straight back on the page
  the next frame with DECIDE replayed and the 30-tick gate reset. CV2's
  tail rules (11ambit's speed floor of 2, sub-mode 8's note skin 0,
  StreetMix1st's 0/2/6/10 stops; 0x442672..0x4426c8) run every tick for the
  cursor song, not only on a press - `ez2_cv2_opts_tick`. And a mode-select
  hidden code fires every time it is entered: `m44c690` tests `cmdDone[i]`,
  but its only access in the binary is that read (0x44c723); the port
  latched it.

### Backgrounds

- **B1 FIXED 2026-09-28. The 12 headerless EZ2DJ-1st backgrounds drew
  nothing** (freedom, rave, letitgo, minus144, md9903, confete, future,
  changaold, rdmse). `ez2_scr_parse` now turns the format into a scene,
  per its player in the binary: the walker `m41b370` @0x41b370 fires a
  frame at `measure * 0xc0 + beat - 0xc < t` on the CHART clock (`tick >>
  2`); each frame's three sub-records are three sections, kind 1 a
  one-shot and kind 2 a looping clip, and any other kind dark while the
  frame is current (`m45c890` @0x45c890 ticks only kinds 1/2); names get
  ".str" appended as the engine strcat()s it. `ez2_scr_from_1st` /
  `ez2_scr_retime` (play.c hands over the tempo map), and the judgement
  swap `m45cb20` @0x45cb20 - COOL-or-better restarts slot 1, MISS slot 2,
  ten-frame debounce - is `ez2_bga_judge`, fed from every judgement the
  keys commit sees (heads, expiries, releases). `test_strscr` pins the
  rules and sweeps all 12 files into scenes; freedom now draws its skyline
  where it drew black. Not modelled: the walker fires one frame per
  update, so frames due together land a frame apart on the cabinet.

## Tests: where the suite is weak

- **The app is untested by construction.** Every finding above that was not a
  wrong argument lived in `tools/ez2play/`. The pattern that worked here -
  pull the rule into `ez2/` as a pure function, test it with values read from
  the original (F4's `ez2_mode_duo_intro`, F6's `ez2_score_gauge_over`) -
  should be applied to: the release stop (A3), the keysound pick (A5, fixed in the app), the
  tier clamp (U4, done), the pager, the preview dwell (U2, done), ALL COMBO (J2, done), the
  wrong-key rule (J1, done), the READY-count gate (C2).
- **Tautological tests** - asserting the port's own output rather than the
  original's: `test_selectwheel.c`'s dwell (one per tick) and its scratch
  direction; `test_noteorder.c`'s veto/trim cells (C1); `test_testmenu.c`'s
  caption rows (S4, fixed); `test_strplay.c`'s synthetic clips (only the
  `bg/Feel/s01.str` arm is data-derived).
- **The oracle is the model to extend.** It is the one place the port is
  checked against the original's *behaviour* rather than a reading of it. The
  break-run arm was cheap because the sink already compiled; the keys commit
  @0x42fd90 (J3, now read by hand) and `m456b20` (F3) are the next candidates.

## Housekeeping found on the way - DONE 2026-09-28

- README and the other top-level docs pointed at `../docs/...` and
  `../src/...`, which stopped resolving when the port became a repository
  of its own. They now say `EZ2DECOMP/docs/...` and `EZ2DECOMP/src/...`
  (53 references), and README says once where that checkout is. The code
  comments under `ez2/`, `tools/` and `scene/` still say `../../src/...` -
  right when the port lived inside the decomp's tree, and read the same way
  now; not rewritten.
- The nine `-Wstringop-overflow` at the P2 lane copy in `tools/ez2play/
  play.c`: the bound was already checked, the loop now says it too, and the
  native build is warning-free again.
- `tools/oracle/gen_play.py` ran `build/ez2judge`, which the split removed:
  it takes `--judge`, `$EZ2JUDGE`, or the `ez2judge` beside `$EZ2PLAY` (the
  same override `oracle.py` honours).
- `tools/ez2render` mixed every note as a free copy of its sample with its
  own velocity curve; it now walks the chart through `ez2/kezvoice` like the
  player - two buffers per sample, a retrigger restarts, the track volume
  records, the 0x14 cut, the walk's-end stop - and a repeated `.ezi` note
  keeps its last sample.
- The decomp's C traps (reseedLane's midpoint, the swapped judge names and
  handleEvent kinds) and the unit PORT-DELTAS 13/14 leave unstated are filed
  in `REQUESTS.md` ("Filed 2026-09-28").
- Not in the repository: this machine's `thirdparty/ffmpeg-win` `.pc` files
  were rewritten for the new prefix (gitignored), and the ffmpeg-7.1 build
  tree still names the old path - rebuild or re-run the rewrite after a
  fresh fetch.
