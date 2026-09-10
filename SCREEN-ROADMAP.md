# Screen roadmap — closing SCREEN-AUDIT.md, 2026-09-03

The work order for the findings in `SCREEN-AUDIT.md`, with everything a
session needs to land each one without re-deriving it: the original's
numbers and addresses, the port sites to change, what it depends on, and the
check that says it is done. Every item here is in the audit's REACHED or
CONDITIONAL table; nothing from its DEAD table appears except as a deletion.

Conventions. "Tick" is one call of the original's per-frame `update2`, 60 a
second (`Obj401780::run` @0x401930 paces 17/17/16 ms). Where the original
counts ticks, the port writes the SAME number and converts through the pacer
of item 1. Each item is one commit whose message cites the addresses. Run
`./check.sh` before claiming a pass (`EZ2_ROOT`/`EZ2_EXE` set, so the
game-dependent tests run).

---

## 1. Pace the play loop's counters   [DONE in this session, uncommitted]

**Defect.** `play_chart` is unpaced (~770 iterations/s) and six counters the
original steps once per tick step once per iteration (audit 5.1).

**Original.** `update2` @0x4249e0 is called once a frame; `g_1b2e898` (gauge
ramp) `+= 1` to 0x78; `g_1b5f19c` (stage age) gate 50; effector pop-up
`.str` one frame a tick (@0x41d920); press beam `Panel::m42a450` @0x42a450
grows/shrinks by the `.pvi` speeds once a tick; stage fade-in
`m450420(1, 10)` at `maingame.cpp:965` (+10 a tick to 255: 26 ticks); stage
fade-out `m450420(2, 10)` at `ez2djfinish.cpp:59` (26 ticks).

**Port sites.** `tools/ez2play.c` play loop: `dead_ticks++` (~8885),
`++dead_ramp` (~8889), `end_ramp++` (~8904), `fx.frame++` (~8998), the
fade-in on `frames` (~9062); `scene/skin.c` `ez2_skin_tick` beam step
(~652-661) and `s->frame++` (~607).

**Change.** Derive `tick = (int)(now * 60 / 1000)` from the stage clock
(`now` is 0 during READY, which freezes the counters exactly as update2's
early return does), advance every counter by the tick delta, and give the
skin the same delta from `now_ms`. Fade-in: `min(255, tick * 10)`.

**Check.** `ez2play --auto --fast --frames 20000` still autoplays to the same
score; a gauge death under `--fast` lasts 2.0 s of virtual time (250
iterations at 8 ms), not 120 iterations. `tests/test_skin`-style unit: a beam
at 70/70 fills 300 px in 5 ticks regardless of how many times `tick` is
called within one tick.

## 2. The frame pacer for the passive screens   [DONE in this session, uncommitted]

**Defect.** Every other screen sleeps 16 ms after rendering without
subtracting render time, so `secs = 40 - frames / 60` on the mode select
drifts long (audit 9.F14).

**Original.** `Obj401780::run` @0x401930: sleep to a 17/17/16 ms budget
measured from the frame's start.

**Port sites.** `ezSleepMs(16)`/`(8)` at `ez2play.c` 4048, 4498, 4570, 5230,
5410, 5691, 6787, 7286; each screen's `frames++`.

**Change.** One helper `frame_pace(unsigned *next_ms)` that sleeps until the
next 17/17/16 ms boundary; every screen calls it and counts one frame per
call. Keep `--fast` bypassing it.

**Check.** 600 frames of the mode select take 10.0 s wall time within 1%.

## 3. A credit model   [DONE in this session, uncommitted - the model, the coin channel, the title gate and second seat, the mode-select prompt and join, the credit plate on those two screens, test mode's reset]

**Why first among the screens.** The title's START gate, the second seat,
both press-start/insert-coin prompts, the credit overlay and test mode's
reset all read `have`/`need` (audit 1.4, 1.5, 2.1, 2.13, 8.8).

**Original.** `Obj40C180`: `need` = `CreditCoins` (`obj40c180.cpp:274`,
0 = free play); `have` bumped by a coin pulse (slot 3 / `pending()`), by
SERVICE (slot 2) while `testMode1`, and by the bookkeeping `Coins` at boot
(`ez2acapp.cpp:449`); `consume()` @0x418890 deducts `need` when
`need != 0`, refuses if short, never deducts at 0. Title update2 @0x44f4d0
polls START only in the `have != 0` arm and after `m_104 >= 0x14` (20
frames). Second START seats the other side through `m44e680` @0x44e680 and
`addToListA`. Test mode ctor @0x4766e0 sets `have = 0`.

**Port sites.** `ez2/session.[ch]` (add `have`, `need`), `ez2/opini.c`
(read `CreditCoins`), `platform.h` (a COIN channel; the keyboard's F3 is
the original's own coin key, slot 3 bit 0x72), `run_title` 6766-6785
(gate START on `have`, accept the second side), `run_mode_select`
6971-6990 and `run_test_menu` 6218.

**Change.** `ez2_credit_coin()`, `ez2_credit_consume()`, `ez2_credit_have()`;
the title accepts START only when `have != 0` and `frames >= 20`, seats P1
or P2 on whichever START and consumes; a second START on the other side
before the outro ends seats the second player (both sides then run
two-player from the title). Free play: `need = 0`, and `have` must be
made non-zero once by a coin/SERVICE pulse OR the port decides to seed
`have = 1` at boot and says so in a comment (the cabinet needs the pulse).

**Check.** With `CreditCoins=0` and no pulse, START on the title does
nothing until F3 or SERVICE is pressed once; after that always.

## 4. Song-select countdown   [DONE in this session, uncommitted - keys select and the radio channel page; proven by an idle --fast select leaving at 5,000 frames and picking at 5,400]

**Original.** ctor `f_bfd48 = 0x50` (80 s), `f_bfd58 = 10`
(`songselectctor.cpp:1708-1711`). update2 @0x446540 phase 4: `f_bfd5c`
counts 60 ticks then `f_bfd48--`; below 10 plays
`system\ModeSelect\timecount.wav` (`m_bfd34`, ctor:915) each second; at 0:
`f_bfda4 = 1`, `f_bfd58 = 10`, close the option layer, play decide, phase 5
(7 for modes 6..9 and CV2). Phase 5 counts `f_bfd58` the same way and
confirms at 0. `drawCounter` @0x434a30 (`songselect.cpp:298`): digits at
(568,20) and (590,20), 32x32, `VF\TimeFont\Time_%d.bmp` (ctor:1035), every
frame of phases 2/4/5/6/7. Radio family (audit 4.14): same 80 s, at zero
straight to phase 7 with decide.

**Port sites.** `run_select` 3235-4071 (no timer), `draw_select` 2410; the
mode select's digit draw at 7138-7144 is the model.

**Change.** `SelectState.secs = 80`, `subsec` ticks; draw the two digits;
under 10 play the tick; at 0 open the difficulty page as the confirm keys
do (radio/CV2: confirm outright) and start a 10 s counter that confirms.

**Check.** Idle on the select for 80 s wall time: the difficulty page
opens on its own; 10 s later the stage starts. `--auto` still works.

## 5. The ranking faces   [DONE in this session, uncommitted - name entry only for the standard modes on the VRanking set with the 40 s drawn clock and rank.wav expiry, the scroll only at radio course end (session rule rank_at_end_only), the file written once after the entry, the 420-tick Mode_Intro interlude; the auto-assist gate is BUILT (main.c: `if (npending > 0 && last_auto) npending = 0;`) - this note went stale, verified 2026-09-10]

**Original.** One `RankingDirector` on `g_1b2f024`: standard runners set
1 around the call (`moderunner.cpp:1511`) so state 1 goes to 3
(`rankingtick.cpp:137`), the 99-row scroll never runs, backdrops are
`Bg\Vranking_bg.spv`, `VRanking\VrankingBG_1.str`, `vranking_int.str`
once then `vranking_loop.str` looped, both with
`System\Ranking\VRanking\Modeicon\icon_<mode>.bmp` in cell 8,
`TT_RankCusor.str` at (x-10, 209) (ctor `rankingctor.cpp:843-866`, update
`rankingupdate.cpp:70-108`). Timer `f109ddc = 0x28` (40 s), `time_%d.bmp`
digits at (196,330) and (186,330) 32x32, expiry plays rank.wav and confirms
the name as typed (`rankingtick.cpp:175-188`). Skip entirely when
`g_1b2f050`/`g_1b2ef80`/`g_1b2efbc` (auto scratch L/R, auto pedal) are set
(ctor:269). The `g_1b2f024 == 0` face (scroll + ramp, then entry) only at
radio course end (`moderunner.cpp:1124`). After the entry or the skip,
states 5/6: `fadeblack.bmp` then `Mode_Intro.str` with the mode plate and
`ModeIntro.wav` for 420 ticks, on stages before the last with
`g_elemCount < 2 && g_1b2eb6c == 0` (`rankingtick.cpp:216-234`). Per-chart
file written ONCE at the fade's end (`m456b20` @0x456b20), not at the
result. Wheel column reaches slot 8 (`x = pos*40 + 159`, `rankingwheel.cpp:52`).
Charset is the 50-glyph `kEntryChars` @0x4ae454.

**Port sites.** `session.c:87-100` (which face), `run_ranking_screen`
4858 (keep for radio course end), `run_name_entry` 5423 (backdrops
5461-5466, deadline 5445, silent expiry 5698, column clamp 5590, charset
5432), `ez2_ranking_submit` at 9145 (move after confirm), the assist gate
at 10332.

**Change.** Session step RANKING becomes NAME_ENTRY for modes 0-5, 10, 11
(gated on 1P, no auto-assist, place qualifies); RANKING_SCROLL only for
6-9 at `stage + 1 == stages`; add the 40 s drawn timer, the VRanking
assets, the interlude, and write the file after confirm.

**Check.** A 1P 5KeyMix stage that places goes straight to the VRanking
name entry; a stage under auto-scratch skips it and writes no file; a
radio course shows the scroll once, after stage 4.

## 6. Test-menu reversals   [DONE in this session, uncommitted - 1P START up / 2P START and SERVICE down, TEST/FX1 value up, FX4 value down, sub-pages open on their last row, the "port's own addition" claim corrected in testmenu.[ch] and README]

**Original.** `SystemMenu::update2` @0x474660: SERVICE (2) or 2P START (5)
-> `nextRow` (down); 1P START (4) -> `m_index--` wrapping to the last
enabled row (up); TEST (1) or EFFECT 1 (6) on a value row -> `value++`
wrap 0 then `onMenu(1, row, value)`; EFFECT 4 (9) -> `prevChoice`
@0x474490. Hint text @0x49f990: "1P Start Button to Up, 2P Start Button to
Down, Effect 1 Button to Enter". Every sub-page opens on its EXIT row
(`m_index` = 2/3/6/9 in the page ctors @0x476020/@0x475220/@0x474d80/
@0x477000).

**Port sites.** `ez2play.c` 6458-6476 and 6043-6048 (bindings), 6390
(footer), `menu_step_value` 6163 (uses `prev_choice`), `testmenu.c:88`
and `testmenu.h:34-37`, `README.md:107-113` (the "port's own addition"
claim), `ez2_menu_init` (index 0).

**Change.** Swap the two STARTs; TEST/FX1 -> `next_choice` (add it), FX4
-> `prev_choice`; open each page on its last row; fix the comment and
README.

**Check.** On the cabinet-hint page 1P START moves the cursor up; a
three-choice row cycles forward on TEST and backward on FX4.

## 7. Mode-select prompt side and START   [DONE in this session, uncommitted - prompt side and join-on-credit landed with item 3; timeout DECIDE, no tick at 0, clock from state 1, 25/9-frame fades]

**Original.** update @0x4491b0 `confirmed:` block: with one seat,
`getListAF8() == 1` (P2 seated) -> `1PLAYERPressStart.str`; `== 0` (P1
seated) -> `2PLAYERPressStart.str`; the InsertCoin variants when
`have < need`. update2 @0x44c860 join block: P1 START honoured only when
P1's side is free and `consume()` succeeds; only then `f9628 = 0; f18 = 0`.
Timeout confirm plays `sndDecide` (`m44b750` @0x44b750). Tick sounds 9..1,
not 0, and the clock runs only from state 1 (after the 25-frame fade-in).

**Port sites.** 6971-6990 (prompt), 7262-7277 (START), 7052-7056
(timeout), 7033-7046 (tick at 0).

**Change.** Invert the prompt pick; START does nothing for a seated side
(with item 3, a free side joins on a consumed credit and only then resets
the wheel); decide sound on timeout; start the clock after the fade-in and
drop the tick at 0.

**Check.** Solo P1 sees "2PLAYER PRESS START"; pressing P1 START with the
cursor on ClubMix leaves it there.

## 8. Delete two dead paths, rename `continuing`   [DONE in this session, uncommitted - the 5 s leave and the roll-up removed; `continuing` replaced by session state `first_stage_death` set from a round-0 gauge death, which also latches game_over_round = 1 (g_1b2efb4); the intro before the first select dropped; the MODE_INTRO step holds 460 ticks with no skip (item 11 folded in)]

**Original.** START-held-5-s leave is inside `g_1b2eb44 != 0`
(`ez2djupdate2.cpp:174-183`), a flag no reachable code raises. Result
phases 2/3/5 have no writer (`resultupdate.cpp`). `g_1b2ea34` is raised at
`sink.cpp:253` when the gauge hits zero with `g_elemCount == 0` (a
first-stage death), forgiven by `m420570` @0x420570 in every keys mode but
Ruby/CV2; the runners then skip the ranking and run `runModeIntro`
(`moderunner.cpp:893`).

**Port sites.** 8258-8266 (5 s leave), 4117-4126 + 4341-4352 + 4486-4492
(roll-up), `session.h:106` `continuing`, `session.c:96-100`, `ez2play.c`
10152-10166 (intro before stage 1).

**Change.** Remove the 5 s leave and the roll-up (draw the final number
from tick 0; the clip's alpha reveals it). Rename `continuing` to
`first_stage_death`, set it from the stage result (gauge reached zero on
round 0 and the mode forgives it), and run the DrawModeIntro screen
(item 11's 460-tick version) after that stage's result instead of before
stage 1. Drop `run_mode_intro` before the first select.

**Check.** Dying on stage 1 of 5KeyMix shows the result, no name entry,
then the Mode_Intro plate, then stage 2.

## 9. Result timing and sounds   [DONE in this session, uncommitted - 1,599 ticks, keys 1/3/5 from tick 158, Rank/Rank_Fail at 155, NextStage/fNextStage on the way out with the hand-over waiting for it, BGM withheld on a fail, count/result_rank dropped, RSongDraw loops from 0x5f, AllCombo loops, cell 2 = TT_stage_0, 26-tick fades]

**Original.** ctor @0x451f10 marks `f3100=0x9b, f3104=0x12c, f3108=0x640,
f310c=0x19, f3110=0x708`. update2 @0x451550 case 1 (1P): Rank/Rank_Fail at
`f2c48 == 155`; input accepted from tick 158 and only keys 1/3/5 (`m419780`
@0x419780); leave at `f2c48 >= 1599`; phase 7 fades `-10` a tick from 255,
plays `NextStage.wav` (`fNextStage.wav` on a fail) once the Rank sounds
are idle, hands over when both are done. Phase 0 fades in +10 a tick.
`result_bgm` withheld on a fail. RSongDraw loops from frame 0x5f;
`AllCombo.str` loops. Stage plate cell 2 = `TT_stage_0`.

**Port sites.** 4107-4116 (`result_ticks = 0x1e0`), 4154-4157, 4232-4237,
4319-4333, 4383-4390 (sounds), 4479-4494 (skip), 4368-4379 (loops),
4265-4268 (cell 2).

**Change.** As above, in ticks through item 2's pacer.

**Check.** An untouched 1P result lasts 26.7 s and ends with NextStage; a
key at tick 100 does nothing, at tick 160 skips to the fade.

## 10. Result layers   [DONE in this session, uncommitted - header cell 6, result_grad, ver.str, PLACE plate, Result_Eff strip (cell 1 from the note order; cells 2/3 the "off" badges until the fader and auto-assist options are carried), original draw order, texts removed; screenshot verified]

**Original.** update @0x451b80 order: header cell 6 (`TT_Result_Top_c`,
`_f` on fail, `_course` in radio), video, `result_grad.bmp` at
(-5,-1) 645 wide blend (9,6), `BG.str`, panel, `RSongDraw`, `ver.str`
(digits from `GameVersion`), `drawPlayers`, `drawStageNumber` @0x450ef0
(x 372 / 367+377, y 373), readout, `1psongrank.str` (the PLACE plate:
`PLACE_1..4`, `PLACE_c`, `PLACE_f`, from `sound\rank_<mode>_<song>.bin`,
built by `m450690` @0x450690 when `g_eventMode == 0 && mode != 12`),
`Result_Eff.str` (option icons refreshed by `m4512b0` @0x4512b0),
AllCombo, stage plate, fade. Names and the other four scores are never
shown.

**Port sites.** 4357-4382 (draw order), 4436-4455 (invented TOP FIVE
table), 4456 (footer), 4433 ("STAGE FAILED"), 4396 ("STAGE n/n").

**Change.** Draw the missing layers in the original order; replace the
table with the one PLACE plate; delete the texts.

**Check.** A screenshot of a placed result shows the plate and no text.

## 11. The intro clip screen (DrawModeIntro)   [DONE with item 8]

**Original.** `DrawModeIntroDirector` @0x46a260/@0x46a200/@0x46a1a0:
`VF_ModeInout\Mode_Intro.str` with `modetext%02d(_m).bmp` in cells 4/5,
`ModeIntro.wav` loop; `f230` counts ticks while the sample plays; ends
when the chart is done AND `f230 >= 0x1cc` (460 ticks); the last frame
holds (`update` re-seeks to `f8 - 1`); no input read.

**Port sites.** `run_clip_screen` 4519-4575, `run_mode_clip` 4586-4635.

**Change.** Hold 460 ticks, no skip, then item 8 routes it.

## 12. The radio course   [DONE in this session, uncommitted - the course wheel deleted for the 26-frame crossFade eyecatch, the gauge carried through PlayOpts.gauge_in, radio game_over_round = 0, the channel page confirms on keys 1/3/5; the channel page measures 93.2% against the original in all four radio families (2026-09-10), so its layout is done; channel_secret banks remain]

**Original.** `runRadioMix` @0x416d60 (`moderunner.cpp:1078-1136`): song
select once; `stages = loadModeGds()` (`MaxBaseStage=4`); per stage:
`crossFade(eyecatch, Stage_Mask.bmp, Stage_N.bmp, 10)` @0x415200 (26
frames) from stage 1 on; main game; code 2 with the fail flag -> game over
at ANY stage; else result; at `g_elemCount >= 3` (1P only in
5/RadioMix) `g_1b2e7c4 = 1` and a second `runResult()` = TOTAL RESULT;
at `stage + 1 == stages` ranking (scroll face) + ending. Gauge refilled at
stage setup only when the previous stage failed (`stagesetup.cpp:262-267`
@0x42e000). Channel select: confirm on keys 1/3/5 (`songselectinput.cpp:
1738`), disc column at x=49 with `radiomask.bmp`, y = sin(angle*1.28)*
330+130 (`drawEntry` @0x432ac0), rank table 8 rows at (120,89) pitch 37
(`drawRankTable` @0x432bb0), `channel_secret1..3` banks (ctor:606-643),
`Mode_Outro.str` before it.

**Port sites.** `run_course_wheel` 5254-5422 (delete), 10184-10197
(per-stage re-pick), 8105 (`ez2_score_init(..., EZ2_GAUGE_MAX)` every
stage), `session.h:113-122`, `run_channel_select` 5039-5253 (confirm
5222, layout 5132-5148), `stageini.c` (`channel_hard` -> `channel_secret%d`).

**Change.** Carry the gauge into the next stage's `ez2_score_init`; radio
rule set in `session.c` (fail anywhere, total result after stage 4, one
ranking + ending at the end); replace the wheel with a 26-frame eyecatch
using `Channel_Eyecatch\<fam>\<ch>.bmp`, `Stage_Mask.bmp`, `Stage_N.bmp`;
fix the channel page's confirm keys and layout.

**Check.** A radio course whose stage 2 ends at 30% gauge starts stage 3
at 30%; failing stage 1 is game over; the ranking appears once.

## 13. The missing screens   [DONE in this session, uncommitted - WARNING once per process, GAME OVER with the 200-tick hold, 37-tick fade and any-play-key skip after 60, ENDING (Ending.str >= 120, gameover.str >= 50, 26-tick fade, ending.wav) replacing the outro, TOTAL RESULT after the fourth radio stage (the cleared-stage art table is placeholder .rdata and is left to the clip), the credit plate on the select, result and name entry]

Cheapest first; all REACHED.

- **WARNING** (`WarningDirector` @0x45c320 / update @0x45c240): black
  frame, `System\main_loading.str` (600 frames, 10 s) attached loop=1,
  ends on `isDone()`; ESC (slot 0) skips. Once per process before the
  first title (`ez2acapp.cpp:163`). Port: before `run_title` in `main()`
  at 9974; `run_clip_screen` nearly does it.
- **GAME OVER** (@0x44da30/@0x44db70/`m44d9d0` @0x44d9d0): `gameover.str`
  once, HOLD the last frame; at tick 200 `ScrFader(2, 7)` fades out (~37
  ticks) then leave; skip = any play key (`anyPlayHeld` @0x4188c0) after
  tick 60; `gameover.wav` looped. Port: `run_game_over` 7317-7335.
- **ENDING** (`runEnding` @0x415db0, `EndingDirector` @0x455df0 /
  @0x455ce0 / @0x455c30): blank the credited players' initials and score;
  `System\Ending\Ending.str` until `(anyPlayHeld || done) && f450 > 0x78`;
  then `System\Ending\gameover.str` until `(anyPlayHeld || done) && f450 >
  0x32`; then fade -10 a tick; `ending.wav` loop=1; every tick clears
  `g_1b2ea78`, `g_1b2ea28`, `g_1b2ebdc`. Runs at every runner's tail
  except CV2's fail path (which runs GAME OVER). Port: replace
  `run_mode_outro` at 10395-10406.
- **TOTAL RESULT** (`TotalResultDirector` @0x454990/@0x454800/@0x4546e0):
  per stage disc, song name, `LvFont\LV%02d`, mode icon, `Channel_Tag\
  <fam>\<channel>`, `AllCombo_not(_m)` where `g_1b2f070[i] == 0`; clips
  `bg_r.str` + `bg\TRCourse_bg.spv` (radio) / `bg.str` + `bg\TotalResult.
  spv`, `TotalResult_R.str`, `TotalR_csName_R.str`, `totalresult_scR.str`,
  `TotalR_SongName_R.str`, `TotalR_Allcombo_R.str` (radio set shifted
  (-18,0)); readouts per-stage rate x10 `%04d` and score `%07d`, course
  rate at cell 0x2a, total at 0x2e, rank art at 0x38, stage art 0x35-0x37;
  `TotalResult_bgm.wav` looped from the ctor; hold 1,080 ticks or any key
  (`m4191c0`); `modeselect\decide.wav` then fade -10 to 1. Port: new
  `run_total_result` after stage 4 of a radio course (item 12).
- **The ShowCredit overlay** (item 3's readout): `Credits_mask.bmp`
  additive then `Freeplay.bmp` (need 0) or `Credits.bmp` + count (two
  digits, capped 99) at `x = (640 - w)/2, y = 440`; `coin0.wav` /
  `coin1.wav` on a coin. On every non-game screen.

## 14. Song select: the rest   [DONE in this session, uncommitted - preview on the first frame, Mode_Outro on entry, 51-frame exit with the preview ramp and the eyecatch, B2/B4 skin under the panel, rank panel forced on the difficulty page, FX4 gated, pager/FX3 hold-repeat, EffectPanel_Ruby, texts removed; open: ani_Version / Version_View (no version field in the song record), the command codes (external table)]

In the order a player notices: the exit sequence (51-frame fade at -5 with
`TT_DiscCloseUp.str` and a preview volume ramp, then the eyecatch
`system\eyecatch\<song>.bmp` over `channel_eyecatch\common\Stage_Mask.bmp`
+ `Stage_1.bmp` at +10 a tick, held 60 frames: update2 cases 7-9); the
preview starting on the first frame (ctor seeds idle to 0x1e:
`selectwheel.c:22`); `Mode_Outro.str` on entry with `modetext` cells 4/5
(ctor:1157, phases 1-4); B2/B4 stepping the note skin with the panel up
(bounded `0..f_c09e0-1`, SkinChange sound, update2:218-330); the
difficulty page forcing the rank panel on (`m444ae0`); `EffectPanel_Ruby.
str` with FX3 = auto counter in RubyMix (@0x43b8d0); FX4 not toggling
rank inside the layer; the pager/FX3 hold-repeat (150 ticks, then every
4/5); `ani_Version.str` per step and `Version_View`/`Sortstyle_View`; the
command codes (`songselectrepeat.cpp`, table @0x4aaf18 is external data);
the invented texts at 2432-2441 and 3199-3225. P2 control belongs to the
two-player model.

## 15. Mode select: the rest   [DONE in this session, uncommitted - the confirm hold (Mode_Intro over black, CV2 title intro), page slide-out, category glow (page-to-name mapping inferred), white keys in the code stream, START guard on the chord; open: hold-to-repeat on 0x1d/0x1e (no channel)]

CV2 confirm hold (`cv2mix\title\intro.str` + `start.wav`, 0xc8 ticks);
the state-3 intro drawn over the backdrop instead of black; page
slide-out (ease x2.6, channels -0x32 a frame); `category_glow_%s.str`;
hold-to-repeat on 0x1d/0x1e (needs a channel); the white keys feeding the
hidden-code stream (`clearCommand` @0x44c7f0); the START-held guard on the
page chord.

## 16. Play: the rest   [DONE in this session, uncommitted - GaugeOver.wav sting and RubyMix overlay, song end on the walk's end with the 26-tick fade, no lead-in, per-mode effector keys (3/7 START-gated, 5/9 pedals) with the 500 ms hold-repeat, lamp pulse gated on the READY cue, beat lamp on output 4, JudgmentTex for every grade; left: per-grade press lamps (kPressLamps is placeholder data), the per-beat gauge run (its [Panel] data ships in one .gds only), CV2's 2P immediate leave]

`GaugeOver.wav` sting on the first ramp tick (`m_gaugeOver`, ctor
@0x41dcc0, played by @0x41e620) and the RubyMix `GaugeOver.str` overlay;
CV2 leaves at once with `g_elemCount > 1`; per-mode effector keys
(@0x41e620: 3/7 START-gated, 5/9 on the pedals, 4/8 shared, hold-repeat
after 500 ms); the song end on the walk's end with a 26-tick fade (drop
the 2 s tail and the held gate: audit 5.3); no 3 s lead-in (`LEAD_IN_MS`);
lamp pulse gated on the READY clip past frame 0xcd (`battleupdate.cpp:
57-67`), per-grade press lamps (`kPressLamps`, @0x42d370), beat lamp on
output 4 (`now % f34c < f34c*2/3`); the per-beat gauge texture run
(@0x429170); `JudgmentTex` swap for all five grades (@0x4280a0); the
"SPEED %d%%" flash.

## 17. Title: the rest   [DONE in this session, uncommitted - Coin.str intro, InsertCoin prompt and Coin.str flash, AdvSound gate, the 46 s attract cycle with WarningShort, a fresh title after test mode; left: tickLamps' walk (its strobe period is unverified), ESC]

`Title_Intro\Coin.str` on open (119 frames, `m_1648`); `tickLamps`
@0x44e050's four-group walk stepped by the song pump; the attract cycle and
coin furniture behind item 3's `need != 0`; rebuild the title after test
mode; ESC.

## 18. Test menu: the rest   [DONE in this session, uncommitted - the original layout, colours, hint and version plate, the eight-row top level with the port page marked as a ninth, GAME OPTION (applied to the running counters, not written to EZ2AC.ini), the four entry lamps; left: the Korean captions, TEST from the select and in-game. **The VIDEO / SOUND / BOOKKEEPING pages were built after this note and it went stale - verified 2026-09-10, testmenu.c wires cases 1, 4, 5 and 6.**]

The four pages (VIDEO @0x477390: `Grid.bmp`/`ColorBar.bmp`; SOUND
@0x477000: five tone rows, volume, reset, commit; BOOKKEEPING @0x474d80:
counters, `*.bin` purge, reset; GAME OPTION @0x475220: CreditCoins
0/1/4/5, AdvSound); the layout (label x=100, value x=380, white/grey/
0xffff, version at (525,22), hint at (20,440)); live language switch;
`EZ2AC.ini` writes + re-encrypt; entry side effects (`have = 0`, lamps
8/9/10/13, `g_testModeFlag`); TEST from song select and in-game; restart
the title on exit; the eight-row top level with PORT SETTINGS marked.

## 19. Unmarked text   [DONE in this session, uncommitted - the select, result, ranking, channel page and play texts removed; the select's STAGE plate drawn; the no-clip fallbacks and the marked debug HUD kept]

Delete or mark: "STAGE %d/%d" (2432; original `TT_Stage_%d.bmp` at
(138,35)), "NOTE ..." (2441), "2P JOINED" (2437), help lines (3199-3225),
"SPEED %d%%" (9066), "YOUR SESSION"/legend (5565-5615), "RANKING ENTER
SKIP" (4948), "TOP FIVE"/"PLACED"/footer/"STAGE FAILED"/verdicts
(4396-4456), "%s %d/%d LV %d" and legends on the channel/course pages
(5063-5380), the test menu's glyph, rule, footer and colours (5793-6391).

## 20. Second pass, 2026-09-03 (after items 1-19)

Landed, uncommitted: the auto-assist option (`ez2_player_opts.auto_assist`,
stepped on FX3 in RubyMix and FX4 in 7Street/Street/Club/Space, carried
through the stage into the name-entry gate, the PLACE plate and
Result_Eff's cell 3); CV2's runner as a session rule (`rules.cv2`: no
threshold, no ranking, no intro, a failed round has no result, a fail at
the end runs GAME OVER); the channel page's disc column over radiomask
with the thirds chase, CourseLayout / info_Panel and the eight-row table
at (120,89); TEST from the song select (back to the title) and in-game
(the test screen, then the next round); the VIDEO, SOUND and BOOKKEEPING
pages (the ranking purge row is deliberately not served; the counters are
per run, not persisted).

Still open, and why: per-grade press lamps (kPressLamps is placeholder
data); the title's tickLamps walk (its strobe period is unverified); the
per-beat gauge run (its [Panel] block ships in one .gds); ani_Version /
Version_View on the select (no version field in the song record); the
mode select's hold-to-repeat on slots 0x1d/0x1e (no channel); the Korean
caption set; the machine volume row (no mixer); EZ2AC.ini writes
(deliberately never).


## 21. Regressions from the owner's play, 2026-09-03   [DONE, same day]

The owner played the committed body and reported four things; each was a
real defect and each is fixed:

* **The countdown before a song was a black screen.** Item 1 moved the
  stage's 26-tick fade-in onto `tick`, the stage clock - which is ZERO
  through the READY hold, so the fade never got past black until the song
  started. The original's fader is ordered by the director's CTOR
  (`m450420(1, 10)`, maingame.cpp:965) and steps once a frame from the
  first frame. `play_chart` now keeps an `entry_tick` on the READY count's
  own time base (60 Hz off the real clock, one frame an iteration under
  --fast) and fades on that. Checked: a shot at frame 40 of the READY hold
  shows the field, the effector and the READY plate.
* **START needed F2 (SERVICE) first, even in free play.** The title's
  gate is `have != 0`, and `have` seeds from the bookkeeping file's Coins,
  which a PC tree does not have - so the port behaved like a cabinet that
  has never seen a coin. Every real cabinet has, so at `need == 0` with no
  bookkeeping the latch now starts closed (`have = 1`, seeded right after
  `ez2_credit_init`). Coin-mode operators keep the real rule.
* **5RadioMix had no BGA.** The background is keyed by the song FOLDER
  (bgload.cpp: `BG\<g_songInfoName>`), and a radio chart's stem keeps its
  variant tag - `5radiomix1p-5lom-dd.ez` -> stem `5lom-dd`, folder `5lom`,
  scene `bg\5lom\5lom.scr`. `play_chart` now derives the key from the
  chart's directory. Checked: all four stages of course 5d report
  `bga: scene`.
* **The 5RadioMix channel page was "quite broken".** `drawRankTable(120,
  89)` was drawn every frame at rest, full bright, over the disc column.
  The original offsets it by the rank slide minus 213 and tints it by the
  rank brightness, both driven by the FX4 toggle (`g_1b2eb74`) - so at rest
  it is off-screen and black. The channel page now carries the same
  toggle and ramp as the song wheel. The yellow level "16" and the "D"
  that remain are `CourseLayout.str`'s own cells: the original attaches
  and ticks that chart and never sets a cell on it, so they are what the
  cabinet shows too.

Answers the same day, folded into the code: the 5RadioMix result shows
nothing specific beside the disc (settled item I, comment at the result's
`Diff_` cell); the title's scanline is a drawn overlay (item J, comment at
the draw); the option panel is parked (item C, `ez2/speed.h`).

### 21b. The same evening, second round

* **"The countdown is still black" and "the ranking in transparency"** -
  the owner was running `build/ez2play` (what `ez2port.sh` launches),
  built at 15:22, before every fix above; `build-check/` is what the tests
  build. Both trees are now rebuilt. `ez2port.sh`'s own header warns about
  exactly this trap.
* **Scores did not appear on the song select.** They were written - the
  tree holds six `sound\rank_*.bin` files from the evening's plays - but
  the keys pages showed the wrong table: the port drew the cursor song's
  `system\ranking\ranking_<mode>_<song>.bin` (eight rows), which the
  original writes only at a RADIO course's end (m4570a0 @0x4570a0 under
  `g_1b2f024 == 0`, keyed by the channel). The original's keys pages draw
  `drawCourseRankTable(577, 152)` from the per-chart FIVE-row
  `sound\rank_<mode>_<song><tier>.bin` (ctor -> m430cf0 per row and tier),
  which is what the name entry writes (m456b20). The select now loads that
  file for the cursor song and tier, parsed the same way play_chart parses
  the write key, and reloads on the way back from a stage.
* **The title's scanline draw is removed.** The owner concluded the
  cabinet runs this binary; the bytes never tick the chart.

### 21c. Third round: the song's end, the name keys, the black bar

* **Songs ended early after the last note, sometimes.** drainQueue
  @0x40fd70 ends the run when the cursor passes the LAST RECORD of the
  merged list, whatever its type; the port ended at the last note or
  sample. `5keymix1p-5lom.ez` carries a type-2 (volume) record 10.5 s
  after its last note, and that is the cut the owner heard. `play_chart`
  now takes the last record of any type as the end and prints when it
  differs.
* **"Blue keys erase, white keys type" on the name entry.** The bytes
  say otherwise: `g_rankKeyRows` @0x4ae498 is `{0x0a..0x0e}` for P1 (keys
  1..5 in order), and rankingname.cpp erases on rows [0] and [2] (keys 1
  and 3) and types on [1], [3], [4] (keys 2, 4, 5). The port does exactly
  that. Not changed; `NEEDS-OWNER.md` item K asks for a second look at
  the cabinet, since keys 1 and 3 are white on every EZ2 panel.
* **The black bar under LIGHT / STANDARD / COURSE / CASUAL.** The layout
  clip draws `o_bottom_line.abm` (512x8, one grey line on row 3) with the
  ONE/ZERO replace blend; its black is cut out by the colour key on the
  cabinet. The port's key detector had a "solid fill" exception that
  sampled every second row, never saw row 3, judged the texture uniform
  and left it unkeyed. The exception is gone for the black key - the game
  keys every texture on zero, no exception - and the black key is now
  EXACT, as DirectDraw's is: the old tolerance keyed up to 6 with an
  alpha ramp to 16, which drew the (8,8,8) fill plate `0_black.abm` and
  the category masks' (8,8,8) text at a fifth of their opacity.

### 21d. The cabinet answers on the name keys, and the mode select's BGM

* **Name entry**: the cabinet types on the white keys (1, 3, 5) and
  erases on the blue (2, 4) - the owner pressed them, and the screen's
  Korean hint says the same. Swapped to match. The bytes as read say the
  opposite (`g_rankKeyRows` @0x4ae498's seed and rankingname.cpp's row
  split), so the seed is not what runs: its runtime writer is not
  reconstructed. Filed in the code comment; the cabinet is the authority.
* **Mode select BGM**: update2 @0x44c860's state 2 (the fade toward the
  confirmed state) stops `sndBgm` on its first tick; the port let it run
  through the fade and the plate hold. Stopped at both confirm sites
  (the white keys and the countdown).

### 21e. The doubled transition, and the stale rank panel

* **The mode plate appeared twice between a result and the next select.**
  The sequence itself was right (result, name entry, the ranking's 420-tick
  Mode_Intro plate, the select with Mode_Outro on entry - traced with the
  new `EZ2_TRACE_SCREENS=1`), but the select drew its entry plate UNDER the
  9-frame fade-in, so the plate the interlude had left on screen blinked
  to black and faded back before sliding out. update @0x443380 draws the
  fade quad and then ticks the outro (songselectupdate.cpp:455-459): the
  plate stays solid while the wheel fades in beneath it. Reordered.
* **A score did not show on the rank panel until the cursor moved away and
  back.** The original re-creates the select per stage, so its ctor
  re-reads every ranking file; the port keeps one SelectState across the
  session and its two ranking caches survived the stage. Both are dropped
  on every SONG_SELECT step now.

### 21f. The name entry's box, and the interlude's voice

* **"A strange box on the middle right" of the name entry** is
  `1p_name.str`: the highlight bar beside the 99-row ranking column that
  the ranking director draws at x=400 in the entry states too
  (`m459870(400, f109b58, 0)`, rankingupdate.cpp:134-136 / 205-208), the
  session's row white with its score, and the letters landing in that row
  as they are typed (rankingname.cpp writes each glyph into the table row).
  The port drew the bar and not the column. The column is drawn now, from
  the mode-wide table with the session inserted at its place. It does NOT
  scroll on this face: state 1 hands the VRanking face straight to state
  3 (`f10 = (g_1b2f024 != 0) + 2`), skipping the ramp, and the ctor never
  seeds the scroll, so the column sits at its pin with rows from the top;
  only the alpha ramps. `EZ2_NAME_DEMO=<score>` runs the screen alone for
  checks like this.
* **The interlude's voice looped under the held plate.** createSample's
  second argument is the STREAMED flag, not a loop flag: KSample::v4
  @0x40d640 passes DSBPLAY_LOOPING only when asked or when streamed, and a
  streamed sample's ring feeds silence past the file's end while the
  buffer still reports playing - which is how the 420-tick interlude
  counts out under a 4.64 s voice. The clip screen now plays its sound
  once.
