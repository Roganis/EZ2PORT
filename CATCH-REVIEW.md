# EZ2CATCH review - the port against the original (2026-10-03)

The owner reported that EZ2Catch "has a lot of different issues". This is a
source-vs-port pass over the whole mode: the catch director, the chart load,
the paddle and the judge, the CatchPanel draw and the CatchBackGround. The
reference is EZ2DECOMP (`../EZ2DECOMP/src`), with each finding that hinges on a
constant or a comparison checked in `EZ2AC_Unpacked.exe` itself. The catch
code sits in one block, 0x46b060..0x4742ff, plus runEz2Catch @0x4160e0 and the
mode-10 arm of the effector input; every function in it was read.

The play recording `../ez2oracle/playcatch_hits/{orig,port}` (11stargazer,
port build 1575) was used to measure positions and speeds.

**One fact explains half of the list.** `g_catchJudging` @0x1b2e58c is 0 in
every real game: the song-select ctor clears it, and its only toggle is a
select option no code reaches. So the catch hold tick m473660 and its
instalment ladder (`ez2_catch_hold_divisor`) are dead. The live path is:
m46d360 opens each lane's JudgeLane flag from the paddle, `Judge::tick`
@0x426ab0 grades the notes, and CatchSink2 hands them to m473c60's
judging-off arms - one judgement per note, holds included, no instalments.
The port runs the KEYS hold machine instead (C5).

Already done before this review (uncommitted, same day): the song select's
catch option panel (catcher / note skin / turn / 4D, pedal = BGA), the field
`STYLE_ez2catch<skin+1>_<catcher>.pvi` and the select-time TURN.

## Status - fixed the same day (uncommitted)

The owner asked for the fixes straight after the review, and for Catch to keep
the ORIGINAL's game-over rule (NEEDS-OWNER N stays settled for every other
mode). Checked with check.sh against the game data (112/112) and on headless
runs: babydance HD autoplay now gives 452 notes / max combo 452 / score 163053
- the original's numbers - where it gave 762; 11nightbird counts 516.

| Fixed | How |
|---|---|
| C1 C2 C3 C24 C27 C30 | play.c's paddle: one step per 60 Hz tick off its own tick counter; a bound analog wheel feeds the original's delta curve, the keyboard keeps D.2's constant; 0x0f (scratch UP, positive) is right; frozen and drained during READY; half 47 under hidden code 0, 430 under autoplay |
| C4 | catch skips the +3 widening; a fruit over a closed lane waits `Miss + 1` judge ticks before it drops |
| C5 | a caught long fruit sounds at the head and commits ONE KOOL at `start + width - 1` (catch_tail_close); the keys hold machine never runs in catch; the total counts 1 a record |
| C6 | catch starts at 200% (EZ2_SPEED_PCT_DEFAULT_CATCH, measured); the original's seed is still a REQUESTS.md question |
| C7 C8 | the catch judge line is the bar's bottom and fruit are drawn from their bottom edge; ez2_skin_draw_panel puts the key panel, side panels and gauge back over the fruit |
| C9 C10 | noteorder.c's catch view: count - 1 entries, no locks; MIRROR pairs i with count-i-2, RANDOM is m46e3e0's six swaps, the windowed randoms pick from it, the trim still walks every entry |
| C11 C12 | CV2 sub-mode 8 is catch_mode (paddle, raw windows, catch scoring with CV2's combo latch); [RaceMode] is parsed, scores crashes/dodges, and the two race songs take style 3 / Catcher3 |
| C13 | the .ini is found through ez2_vfs_sibling (all modes) |
| C14 C15 | a catch death stops the song, keysounds and judging on its first ramp tick, plays GaugeOver.str, and leaves through the 26-tick fade |
| C16 | START + pedal flips TURN mid-song |
| C17 | ez2_skin_set_catcher loads Catcher<n>/Bar<n>.str (and the per-folder fallback frames) |
| C18 C19 C20 C29 | fruit animate on the beat column; the combo rides the catcher at paddle - 100; the CoolBomb sits at bar y + HeightHotSpot and stops at MaxFrame |
| C21 | a caught long fruit stays on the line and shortens, vanishes when its tail closes, loops the LongNoteBomb meanwhile, and is drawn without the keys debit |
| C22 | g_catch_overlay: set when the select steps the catch BGA to 1, cleared only by the title; the skin draws p_opaque first |
| C23 | the paddle reads both turntables, both scratch pairs and both boost banks |
| C25 | catch's BGA is not drawn while READY counts |
| C26 | the gauge chases life by 0.2 a tick, kicks +3 a beat, rounds its height |
| C28 | the catch beat lamp is lit within 8 ticks of each boundary |
| N (catch) | main.c keeps game_over_round 2 for EZ2Catch; the session treats any survived death as g_1b2ea34 (no ranking, mode intro) |
| tooling | `--shot-draws` now writes on the play screen; `--round N` plays a bare chart as stage N+1 |

**Still open:** C31, C32, C33, C34, C35, C36 (lows); C14's keys twin (the
keys director also stops the song on its ramp - not changed); whether the
chart clock freezes on a catch death (the fruit keep falling); the CV2 catch
rate's denominator under the combo latch; RaceMode's CRASH counter is kept
but not drawn; the 200% seed.

Columns: **V** = how it was verified - `bin` checked in the binary, `rec`
measured on the recording, `run` reproduced on the port, `src` decomp only.

## High - the game plays differently

| # | Finding | Original | Port | V |
|---|---|---|---|---|
| C1 | **The paddle moves once per LOOP PASS, not once per 60 Hz tick.** The step sits before `if (!draw_pass) goto pass_end` and outside any `dticks` loop, so the 3 px D.2 step runs ~144x/s at 144 Hz and ~850x/s on the cabinet (LATENCY.md) - 2.4x to 14x too fast. D.2 was tuned on 2026-09-03, before the late present, so this is a regression. | m46d360, once per update2 @0x46e550 | play.c:4231-4267 (dticks only computed at :4413) | bin, src read |
| C2 | **The turntable is two digital bits.** The original's speed is the per-tick encoder delta through `5 > v ? v*v*6 : v*30` (1 count = 6 px, 2 = 24, 4 = 96, 5+ = 30v); delta 0 stops the paddle. The port feeds a constant 0.707 while the bit is down, and the synthesised bits coast 90 ms (`TT_HOLD_MS`) after the platter stops. On the cabinet a flick and a crawl move the catcher at the same speed, and it drifts. | m46d360, `delta[side]` +0x420230 | play.c:4236-4245 | bin |
| C3 | **The paddle direction is mirrored.** getState(0xf) is tested first and takes the `5 > v` curve (moves RIGHT); 0x10 takes `v > -5 ? v*v*-6` (LEFT). 0xf is the positive-delta direction. The port sends SCRATCH_DOWN (0x10) right. The decomp has the two arms swapped (slip S1), which is where this came from. | 0x46d42e..0x46d698 | play.c:4241-4244 | bin |
| C4 | **No late window.** A covered lane grades 5 at `start <= now`; an UNcovered lane only misses at `now >= start + Miss + 1`, Miss being the chart's raw `[JudgmentDelta] Miss` (55-70 ticks in most inis, ~120-140 ms). A paddle that arrives inside that window still catches. The port misses the instant `now >= time_ms`. Catch's beginStage passes the windows RAW (no +3/+1 widening, 0x474161). | Judge::tick 0x426b82..0x426bab; beginStage @0x473fd0 | play.c:4111-4125; widening play.c:2390 | bin |
| C5 | **Long fruit are scored by the keys hold machine.** Caught head: KOOL at the head, then `hold_set_held(lane_down)` - always 0 in catch - so the instalments pay FAIL (combo reset, FAIL count, Miss gauge delta) unless an unrelated button is held. The original: head sounds only; the tail closes itself at `start + width - 1` and commits ONE grade 5 there; a dropped head is one miss. The note total also counts instalments (keys ladder) and drops kinds 9..12: 615 of 702 catch charts have the wrong total (babydance HD 762 vs 452, 7dsa-hd 4293 vs 1184). All-combo is impossible, rate/rank cap far below 100% (~57% on babydance), ranking scores wrong. | m473c60 judging-off arms, Judge::tick tail close, m473400 counts 1 each | play.c:4153, :4180, :4212; total play.c:2849 | bin + run |
| C6 | **Fruit fall 25% too fast** - 250% where the original runs 200% (recording: 0.3195 vs 0.4006 px/ms on the same chart; the effector readout says `x 2.00` vs `x 2.50`). The 5K recording runs 250% on both sides, so only catch differs. What seeds 200 for catch was NOT found (the keys director writes 0xfa @0x4241bd) - a watchpoint on 0x1b2e890 in the oracle would settle it. | CatchPanel::update2 @0x471590 (`g_speedPercent * 0.01 * g_1b2e708`) | play.c:2282, speed.h:138 | rec, bin |
| C7 | **Fruit sit 32 px (half a sprite) too low.** On time the fruit's BOTTOM is on the TargetBar's bottom (y 378) and the quad is drawn from `y - h`; the port centres it on the bar's middle (377.5). Last frame before a catch: original 311.9..375.9, port 339.2..403.2 - the fruit sinks into the catcher before it is caught. | m46fe30 0x46ff67 | skin.c:611, :1419 | bin, rec |
| C8 | **Fruit draw OVER the frame and the bottom panel.** The original draws lanes, notes, THEN the key panel, panel_left/right, readouts, judgement, catcher, gauge, combo, bombs. The port draws the bed (panel, panel_left/right, black) before the notes. Lane 13 should be ~78% hidden behind panel_right, lane 1 lose 14 px, and dropped fruit vanish under the 59 px bottom panel. | CatchPanel::update @0x4724f0 | play.c:1403 vs :1452 | bin, rec |
| C9 | **MIRROR is one column off and makes fruit uncatchable.** The catch gds count is 13 (m46c820 stores NumberOfTrack, entries at `s[4+4i]`) and m46cf00 pairs entry `i` with `count-i-2`: 0..11 mirror, entry 12 (track 19) stays. The port mirrors all 13, so track 10 (the busiest column) lands on lane 12 - which the paddle can never open (`hi = 12*36-65 = 367`, the lane needs x > 367). | m46cf00 0x46cf4e..56 | noteorder.c `ez2_note_order_mirror_lanes` | bin (by me) + run |
| C10 | **RANDOM / S-RANDOM use the keys pool.** RANDOM is m46e3e0: exactly 6 effective swaps, `rand() % (count-1)` (entries 0..11 - tracks 10 and 11 move, 19 doesn't), no lane-busy check, no locks. S-RANDOM's picker m46dea0 ignores the veto too. The port does 16 steps with the 15/17/23 control locks, so tracks 10 and 11 NEVER move (0 of 200 seeds) and the rest are over-shuffled. | m46e3e0, m46e170/m46df00/m46dea0 | noteorder.c:790-850, :55 | bin + run |
| C11 | **CV2Mix's catch sub-mode (7 `cv2mix1p-*-ca1` songs) is played as a keys mode.** runCv2Mix runs `g_mixStyle == 8` through addCatchPlayer + runCatchGame. The port only swaps `gds_mode`, so there is no paddle and 1934 MISSes in 22 s. | runCv2Mix @0x417a30, m46dba0 CV2 arms | play.c:1996 (`catch_mode` = EZ2_MODE_CATCH only) | run |
| C12 | **RaceMode and the two special CV2 catch songs.** `8ashtray-ca1` and `therhythm-ca1` ship `[RaceMode] Enable=1` and `Cool=-0.7`: paddle half 65 (0 if hidden), and in CV2 a catch is a CRASH (combo reset) and a drop scores `+= combo/50 + 1` - dodge-the-fruit stages. They also get `STYLE_EZ2Catch3_0.pvi` + `Catcher3\Bar3.str`; every other CV2 catch song is fixed at style 1 / Catcher1. Needs C11 first. | loadGds 0x46db09..33, m472fc0, playersink.cpp:76, LoadPVI | songini.c has no RaceMode | bin (loadGds), src |

## Medium - visible, but the stage still plays

| # | Finding | Original | Port | V |
|---|---|---|---|---|
| C13 | **The chart's .ini is looked up case-sensitively** - 48 catch charts (817 across all modes) fall back to the code defaults on Linux, e.g. `catch1p-10Blitz.ez` beside `catch1p-10blitz.ini`: windows 9/27/39/75 instead of 8/21/43/59, a wrong gauge and level 99. ez2judge already uses `ez2_vfs_sibling`. NOT catch-only. | - | play.c:2381-2385 | run |
| C14 | **A stage 2/3 gauge-over keeps playing.** The original's first ramp tick stops both players and every entry (KEZPlayer slot 10 = teardown, slot 11 = master volume), so the music and judging stop; after 120 ticks a 26-tick fade. The port plays the sting and lets the song, keysounds and judging run 120 ticks, then cuts with no fade. The keys director does the same thing (ez2djupdate2.cpp:238-241), so keys likely share this. | update2 catchupdate2.cpp:108, m46c240 | play.c:4447-4468 | bin |
| C15 | **No GaugeOver.str on a catch death.** The catch director builds the same Effector6thStyle (m46c760) and raises `g_1b2eba4` on a stage 2+ death, so chart7 plays. The port skips it for catch ("dies its own way", uncited). | Effector6thStyle::update 0x41dc21..7e | play.c:2333 | bin |
| C16 | **The mid-song TURN chord is missing.** START held + a pedal press flips `g_1b2e894` (the paddle reverse) in mode 10. | Effector6thStyle::update2 0x41e67f..e6e7 | play.c:4249 (select value only) | bin |
| C17 | **The catcher art ignores the catcher option.** LoadPVI loads `Catcher%d\Bar%d.str` from `g_1b2efa0 + 1`; the port hard-codes Catcher1. (The field pvi is already right.) | catchpanelgds.cpp:195 | skin.c:341 | src |
| C18 | **Fruit do not animate on the beat.** m470070 passes the beat column `(now % span * 6 / span) - 1` and every note skin but the strawberry has 4-6 distinct frames; the recording draws note_0..note_4 per beat. The port pins note_0 for catch (its comment claims the recording showed that - the strawberry's frames are byte-identical, which hid it). | m470070, m46ff40 0x46ffad | skin.c:1302, :1763 | bin, rec |
| C19 | **The combo should ride the catcher** at `paddle - 100` (x is overwritten every frame); the port leaves it at HotSpot x 176. | m471830 0x471a57 | skin.c:1569 | bin, rec |
| C20 | **CoolBomb 103 px too low** - y is TargetBar y + HeightHotSpot = 282; the port uses the bar's bottom + sway (385). The burst plays half off-screen. | m470370 0x470449 | skin.c:1542 | bin, rec |
| C21 | **Caught long fruit.** In the original the bar's bottom stays on the line and shortens while it is caught, then vanishes once head and tail are graded; a LongNoteBomb (`long_effect_N`, 150x150, at y 302) loops on the lane meanwhile; and the drawer has no width debit. The port lets a caught hold slide through the catcher, never draws the bomb, and draws the body 12 game ticks short (the keys debit). | m46fbb0 0x46fbd0/0x46fc5a, m4707c0 | play.c:1503, :1163; pvi.c parses `long_bomb`, nothing draws it | bin, src |
| C22 | **The BLACK BGA option draws nothing.** Step 1 sets `g_catchOverlay`, and CatchPanel::update then draws `p_opaque` (8x8, RGB 8,8,8) at (98,-5) 444x432, 0x99ffffff, blend 9/6, FIRST - the field window at ~43% brightness, BGA still running. It is STICKY: only the title clears it, so stepping on to 2 or back to 0 keeps it for the credit. | update 0x4724f0; select 0x446f32/0x446fd3; title 0x44ebe4 | main.c:1768 maps 1 to plain BGA | bin |
| C23 | **A lone player on the 2P seat cannot steer.** The original seats the catch player by side and m46d360 side 1 reads the 2P turntable and boost keys. The port lifts the seat swap for "wide" modes, catch included, and reads the 1P channels. | m46ca30 tail, m46d360 side 1 | play.c:2034 | src |
| C24 | **The paddle moves during READY**; the original's update2 returns before m46d360 until the BattleMode is ready. | update2 @0x46e586 | play.c:4231 runs while `counting` | bin |
| C25 | **A frozen BGA frame behind READY**; the original clears to black until the start hook. Shared with keys. | CatchBackGround::update @0x46b570, m46b760 | bga.c:1175, play.c:4648 | bin |
| C26 | **The gauge does not ease or pulse** - it chases life by 0.2 a frame, jumps +3 on every beat and rounds the height. | m472020 catchpanelgds.cpp:473-514 | skin.c:1447 | rec |
| C27 | **The extreme code does not narrow the paddle** (half 47 under `g_1b2eb70`); the port implements the code (title.c:2009) but keeps 65. | m46d360, 0x49dabc | play.c:1998 | bin |

## Low

- **C28** beat lamp: catch lights output 4 within 8 ticks of each beat boundary; the port uses the keys 2/3-of-beat rule (play.c:4657).
- **C29** CoolBomb plays effect_5, one frame past MaxFrame (5) (skin.c:855 `< max_frame + 1`). Keys unaffected.
- **C30** autoplay pins the paddle (half 430); the port leaves it where it was (judging is right regardless).
- **C31** the START+turntable dial carries the remainder past 10; the original discards it. Shared.
- **C32** judgement plate draws before the catcher in the original; the combo's first frame is held 2 frames in the port.
- **C33** 5D rates reach catch from the CLI (`--panel 3`); beginStage resets every rate to 1.0.
- **C34** with the .ini truly absent the original's catch MeasureScale is 1.5 and the KOOL gauge rate 0 (the port: 1.6, 0.2). No shipped chart lacks one.
- **C35** gauge revival in the same tick (no `gauge > 0` gate in m472fc0). Record only.
- **C36** background: kind 4/5 scene records (flag, worm) not drawn (6lierm, lielie, showdown, cosmicbird) - shared and documented; 1st-format judgement swap doesn't blank the other slot (no shipped effect); the scene clock is wall time with a one-record-per-frame pump.

## Owner decisions met (not bugs)

- **N (game over)** - the original catch runner makes a stage 2 death WITHOUT an earlier stage 1 death a mode-intro + stage 3, not a game over (0x41615a `cmp ecx,2`). The port ends the credit (main.c:1594) as settled on 2026-10-02. Worth a second look now that the rule is known to be catch-specific.
- **D.2** keyboard paddle speed (3 px per 60 Hz frame) - stays, but C1 must be fixed for it to mean anything, and C2 should restrict it to the keyboard.
- **D.3** Catcher1 by default, **H** strawberry by default - both match.

## Checked and matching

Lanes 13 from gds Slot1 in file order (10,3..7,11..16,19); chart/ini names;
MeasureScale 1.6 forced; the half-width 65, the lane-open test
`x > lo - half && lo + width > x`, the clamp; TURN negation; B1/B3/B5 0.8 /
1.2 / 1.5; caught fruit sound, dropped are silent, keys neither sound nor
judge; caught fruit vanish, dropped keep falling; the catch score
`trunc(250 + 50 log10(combo))` and its max; gauge +KOOL copy / Fail, GOOD
zeroed, clamp 0..100, refill to 100 each stage, death at <= 0 with no
50-break run; 3 stages; game code 2 at the end; the result rate and rank
ladder; the catch-swap veto `w > 6 && start < s + w` and the trim; 4D
`rand() % 1000 * 0.002 + 0.5`; the lane bed, panel layers and their blends;
MaxCoolCombo/score readouts; the catcher's position, size, blends and 3-tick
alternation; fruit x and size; the hold three-slice; the fade colours; the
background loader's gates (UseBackground, BG OFF with no BlackBG fallback),
paths and video fallback; the judgement-to-background grades.

## Fix order

1. **Feel** - C1, C3, C2, C4 (+ raw windows), C24, C16, C27. These are what a
   player notices in the first ten seconds.
2. **Scoring** - C5 (one judgement per note, tail-commit for holds, total = 1
   each), then C14, C15.
3. **Charts** - C9, C10, C13 (all modes), then C11 + C12.
4. **Drawing** - C6 (needs the 200% seed found or a catch default), C7, C8,
   C17-C22, C26, then the lows.

## Decomp slips found (for EZ2DECOMP)

- **S1** src/catchpaddle.cpp:87-140 - the 0xf / 0x10 arms are swapped against the binary.
- **S2** src/catchpaddle.cpp:165-166 - the grace arm zeroes a per-lane copy; the binary zeroes the function-wide half (dead path).
- **S3** src/songselectupdate2.cpp:441 - `STYLE_ez2catch%d_%d` drops the `+ 1` on the skin (0x44705f).
- **S4** src/catchhold.cpp:52 - `q3gate = capY` should be `halfvh` (0x46fd0f).
- **S5** src/catchdirector.cpp:189-194 - "count is ONE MORE than the number of lanes" is wrong; the gds declares 13 and the mirror deliberately leaves the last entry.
- **S6** src/bgscript.cpp:236 - the `commonbg.scr` early return restores `g_d36cb0`; the binary does not (0x46bca8 -> 0x46bdf0).
- Comments only: `g_catchOverlay` is the select's BLACK option, not a debug flag (gamepanels.cpp:4643); `g_d36cb0` is the REVERSE flip, not "do not draw yet" (bgscript.cpp header); `g_1b2eb6c` is the CV2 flag (catchpanelgds.cpp:35); `ResStage.songId` is the rank (resultctor.cpp); CatchNotify close/setLevel are KEZPlayer teardown / setMasterVolume (catchupdate2.cpp); m46cfc0/m46d0f0 filter by gds KEY id, not "kind".

## Tooling

`--shot-draws` writes nothing on the play screen (play.c:4946 calls
`ezScreenShot` without `ezDrawListWrite`).
