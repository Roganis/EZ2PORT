# Screen audit — every screen of the port against the decomp, 2026-09-03

A fidelity review of each screen `ez2play` runs, in the spirit of
`GAMEPLAY-AUDIT.md`: not "what is missing" in general, but **what the port
asserts that the binary contradicts**, then what it invents, then what the
original does that a player would notice is absent. Ground truth is the
byte-matched `EZ2DECOMP/src` (100% unless a score is quoted), then `../wip`, then the
Ghidra dumps for anything still a STUB. Every finding cites the original
address and the port line.

Nine reviewers each took one screen (or the flow between screens) read-only,
one after another to stay under the session limit; the coordinator then
re-verified the headline claim of every report directly against `EZ2DECOMP/src`
before it went in here. Those re-verifications are marked **[verified]**.
Findings that rest on a decoded-but-not-matched function say so.

## The shape of the result

The scoring half of the game is untouched by this audit and stays where
`GAMEPLAY-AUDIT.md` left it. Everything here is presentation, timing, input
routing and screen sequencing, and it falls into six recurring shapes:

1. **The play loop is unpaced, and six of the original's 60 Hz counters count
   iterations.** `GAMEPLAY-AUDIT.md` converted two counters (the READY clip
   and the lamp blink) to the real clock and wrote the rule down; the
   gauge-over ramp, the stage-age gate, the end-of-round ramp, the effector
   pop-up, the fade-in and the press beam were left on the iteration counter,
   at ~770 iterations a second per `LATENCY.md`. **[verified]** A gauge death
   that the cabinet plays out over two seconds is over in a tenth of one.

2. **There is no credit model, and it is not a free-play detail.** The title
   polls START only in the `have != 0` arm of `update2` @0x44f4d0
   **[verified]**; a second START seats P2; the mode select's press-start
   prompt, the insert-coin variant, test mode's `have = 0`, the attract
   time-out and the 20-credit sweep all hang off the same counter.

3. **The countdowns are missing.** Song select has an 80 s clock with a
   drawn counter, a tick under 10 s and an auto-confirm; the result holds
   1,599 ticks, not 480; name entry has 40 s with digits, not 30 without;
   game over holds its last frame to tick 200 and fades. The port idles
   forever on the first, and cuts the others short.

4. **Five screens are in the wrong place or absent.** The scrolling 99-row
   ranking is shown after every stage, but the standard runners only ever
   open the name-entry face **[verified]**; the between-stage course wheel
   has no counterpart; `Mode_Outro.str` is the song select's entry clip, not
   an ending; the boot WARNING, the ENDING and the radio TOTAL RESULT do not
   exist in the port.

5. **Two input mappings are reversed.** In test mode 1P START goes UP and 2P
   START DOWN (the original's own hint text says so), and TEST/EFFECT 1 step a
   value up with EFFECT 4 stepping down; the port has the starts swapped and
   calls the upward cursor its own addition. On the mode select a solo P1
   sees `2PLAYERPressStart.str`, not the 1P one.

6. **Unmarked text.** "STAGE n/n", "NOTE ...", "2P JOINED", "SPEED %d%%",
   "YOUR SESSION", "TOP FIVE", "PLACED", every bottom-line key legend and the
   test menu's cursor glyph and rule are the port's, and none of them says so
   in the code. The original draws no free text on any player screen.

Per screen, in the order a credit meets them.

## 1. TITLE / ATTRACT (and the WARNING screens in front of it)

Original: `TitleDirector` ctor @0x44e9b0, update @0x44df60, update2 @0x44f4d0,
seat @0x44e680, `ShowCredit` @0x44fc30/@0x450040, `EZ2AC::runGame` @0x417e90,
`WarningDirector` @0x45c320, `WarningShortDirector` @0x469b00. Port:
`run_title` (`tools/ez2play.c:6508`), `title_start` (:5736).

Faithful: the asset set and attach flags (Title.str loop, Logo.str, Pressstart,
Intro.str once, `ver.str` digits from `GameVersion`), draw order, both STARTs
stop Title.wav and play start.wav, the outro runs to `isDone()` (240 frames)
before the hand-over, START lamps 8/9, TEST enters the operator menu, 60 fps
pacing.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | Boot WARNING (`main_loading.str`, 600 frames = 10 s, ESC skips, once per process) absent | missing | 0x45c320 / 0x417e90 | main 9974 |
| 2 | Credit / FREE PLAY plate (`ShowCredit` at centred, 435) and coin0/coin1 sounds absent | missing | 0x44dc80 / 0x44fc30 | none |
| 3 | `Title_Intro\Coin.str` (119 frames) never played; `m_1648` is 1 in free play, so the cabinet always opens with it | missing | 0x44e9b0 / 0x44df60 | 6540-6632 |
| 4 | START polled only while `have != 0` and after 20 frames; port from frame 0 with no coin model **[verified]** | contradicts | 0x44f4d0 | 6766-6785 |
| 5 | Second START seats P2 (consumes a credit, `addToListA`); port ignores it after `go` | contradicts | 0x44f4d0 / 0x44e680 | 6775 |
| 6 | Title lamps are `tickLamps`' four-group walk stepped by the song pump plus the coin-lamp strobe, and an 11-frame all-blink after START; port uses the mode select's `blinkAlternateLamps` | contradicts | 0x44e050 vs 0x44b330 | lights.c 216 |
| 7 | Ten-frame fade over the outro tail, justified by a fade `m44e680` never orders | invented-marked | 0x44e680 | 6660-6672 |
| 8 | 12-frame fade-in at open; the ctor orders none | invented-unmarked | 0x44e9b0 | 1890, 6704 |
| 9 | Coin-mode attract cycle: 46 s idle, 128-frame fade, `Warning_Short.str` 240 frames, fresh title. No demo, no ranking, no movie | missing (coin mode) | 0x44f4d0 / 0x450450 / 0x469b00 | none |
| 10 | Coin-mode furniture: InsertCoin.str vs Pressstart swap, `Common\Coin.str` per coin, Title_coin.wav, the 8 s song gap, the 20-credit sweep, hidden-command coin reset | missing (coin mode) | 0x44e9b0 / 0x44f300 / 0x44e920 | none |
| 11 | Attract song gated on `AdvSound == 1` or coins present; port unconditional | contradicts (config) | 0x44e9b0 / 0x415a40 | 6634 |
| 12 | After TEST the original rebuilds the title round; port resumes the old one | contradicts (minor) | 0x44f4d0 / 0x417e90 | 6758 |
| 13 | ESC: quit, or jump into the game after START | missing (dev key) | 0x44f4d0 | none |
| 14 | Scanline overlay drawn though the matched update never ticks `m_10a4` - and the original's bytes never tick it either (decomp, `REQUESTS.md` 2026-09-03); kept as a marked deviation on the owner's cabinet observation, pending `NEEDS-OWNER.md` item J | invented-marked | 0x44df60 | 6561-6580 |
| 15 | "EZ2PORT - PRESS START" fallback text | invented | - | 6698 |

The nuance on 4: the counter is bumped only by a coin pulse, SERVICE, or the
bookkeeping value read at boot, and nothing deducts it under free play
(`consume` @0x418890). A free-play cabinet starts on its first START only
after one coin or SERVICE pulse in its life, and from then on always. The
port's "START always invites" is the START-LAMP rule (@0x44e780), not the
START-INPUT rule.

## 2. MODE SELECT, and the mode INTRO / OUTRO clips

Original: `ModeSelectDirector` ctor @0x44b8f0, update @0x4491b0, update2
@0x44c860, timer @0x44b750, buttons @0x44b4b0, `DrawModeIntroDirector`
@0x46a260/@0x46a200/@0x46a1a0, dispatch @0x415f00. Port: `run_mode_select`
(:6849), `run_clip_screen` (:4519), `run_mode_intro/outro` (:4586-4714).

Faithful: the page graph and its 2P variant (clamp, not wrap), the FX1 page
chord, the confirm keys 1/3/5, the 40 s countdown with digits at (568,20),
the backdrop order, the plate positions, colours and eases, the 2P plate rule,
the sound set and paths, the intro assets and cells, the 13-entry mode table.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | Prompt is `1PLAYERPressStart`; with P1 seated the cabinet invites P2 with `2PLAYERPressStart` | contradicts | 0x4491b0 tail | 6971-6990 |
| 2 | `Mode_Outro.str` + modeoutro.wav play at song-select ENTRY (phases 1-4), not after the session | contradicts | 0x435390, 0x443380 | 10400-10404, 4697 |
| 3 | Between-stage intro: chart done AND 460 frames (~7.7 s), no input read; port ends at frame 65 and START skips | contradicts | 0x46a1a0, 0x46a200 | 4519-4575 |
| 4 | The on-the-way-in intro is ModeSelect state 3 (no skip, drawn over the backdrop, not on black); no DrawModeIntro runs before the first song select | contradicts | 0x44c860 case 2/3, 0x415f00 | 10152-10166 |
| 5 | CV2 confirm holds `cv2mix\title\intro.str` with start.wav; port shows nothing | missing | 0x44c860 case 3 | 4636-4640 |
| 6 | START resets the wheel on every press; the cabinet only on a credit-consuming join | contradicts | 0x44c860, 0x44b290 | 7262-7277 |
| 7 | Timeout confirm plays no decide sound | missing | 0x44b750 | 7052-7056 |
| 8 | Tick sounds at 0 s; the clock runs during the 25-frame fade-in | contradicts (minor) | 0x44b750 | 7033-7046 |
| 9 | P2 wheel and P2 confirm keys not read | missing | 0x44c860, 0x44b4b0(2) | 7213-7280 |
| 10 | Hold-to-repeat on slots 0x1d/0x1e (150 ticks, then every 5) | missing | 0x44c860 | - |
| 11 | Leaving page slide-out (ease x2.6, channels -0x32/frame) | missing | 0x4491b0 | 7070-7085 |
| 12 | Five `category_glow_%s.str` charts | missing | ctor, 0x4491b0 | - |
| 13 | Insert-coin prompt variant | missing (no credit model) | 0x4491b0 | 6971 |
| 14 | White keys feed and break the hidden-code stream | contradicts (minor) | 0x44c7f0 | 7159-7196 |
| 15 | Page chord ignores the START-held guard | contradicts (minor) | 0x44c860 | 7217 |
| 16 | Category header drawn page-4-only without the mask pass; original condition `f9454 >= 10` (writer unknown) | invented-unmarked (weak) | 0x4491b0 | 7134-7136 |
| 17 | `auto_go` test hook | invented-marked | - | 7052 |
| 18 | Hidden-code pads {6,7,8,9}/{6,7,6,7} | unverified | 0x4adde8 | 6950 |

Finding 4 closes the question `GAMEPLAY-AUDIT.md` left open: the cabinet
does not play Mode_Intro twice on the way in. The port's single run is the
right count; its screen (black, skippable) is the wrong one.

## 3. SONG SELECT

Original: ctor @0x435390, update @0x443380, update2 @0x446540 (82%,
call-exact), input @0x43b8d0 (100%), difficulty @0x444ae0/@0x4458d0, pager
@0x4445c0. Port: `run_select` (:3235), `draw_select` (:2410),
`ez2/selectwheel.c`.

The three items the previous pass named as fixed are confirmed fixed: the
song-name rail, B2/B4 as column -1/+1, and the invented "SELECT DIFFICULTY"
caption. Faithful beyond them: the wheel thresholds (the hold-repeat since removed as dead - 2026-10-01), the
downward chase ladder, the category strip and pager, the difficulty plates
and `drawLevels`, the option layer's pages and slide, the asset and sound
sets, the CV2 page, the disc carousel arithmetic, the state carried into play.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | No 80 s countdown, no drawn counter, no tick under 10 s, no auto-confirm into the 10 s difficulty page and then the game | missing | 0x446540 ph.4/5, 0x434a30, ctor:1708 | 3235 (none) |
| 2 | Upward chase is a flat 5/tick in the decoded update2 (`d > nf * -50` in arm 3); port is symmetric (`d > -50`) | decode vs port, see below | 0x446540 | selectwheel.c 98 |
| 3 | Preview starts on the first frame (ctor seeds the idle to 0x1e); port waits half a second on entry and after every page | contradicts | ctor:314, 0x446540 ph.1 | selectwheel.c 22 |
| 4 | B2/B4 with the option panel up step the NOTE SKIN (bounded, hold-repeat, SkinChange sound) | contradicts | 0x446540:218-330 | 3773 |
| 5 | The difficulty page forces the ranking panel on (`g_1b2eb74 = 1` every tick) | contradicts | 0x444ae0 | 3843 |
| 6 | RubyMix has its own `EffectPanel_Ruby.str` and FX3 steps the auto counter; port uses the 5KeyMix panel everywhere | contradicts | 0x43b8d0, ctor:1326 | 2626, 3903 |
| 7 | FX4 toggles the ranking panel from inside the option layer; original only with the layer down | contradicts | 0x446540:790 | 3843 |
| 8 | Confirm waits for the slide to reach 0 (`g_37dcf08`) and START to be up | contradicts (minor) | 0x43b8d0:230 | 3722 |
| 9 | Exit: 51-frame fade at -5 with `TT_DiscCloseUp.str` and a preview ramp, then the EYECATCH (`system\eyecatch\<song>.bmp` over Stage_Mask/Stage_1) held 60 frames; port: 10-frame fade | contradicts / missing | 0x446540 case 7-9 | 1843 |
| 10 | Pager and 5KeyMix FX3 hold-repeat | missing | 0x4445c0, 0x43ff00 | 3888 |
| 11 | P2 moves the wheel, confirms and steps the column; `1PLAYER/2PLAYER(.Wait).str` drawn; port gives P2 an invented option panel instead | contradicts | 0x43b8d0, 0x444ae0 | 3572, 2437 |
| 12 | "STAGE n/n" text (original: `TT_Stage_%d.bmp` plate at (138,35)), "NOTE ..." readout, "2P JOINED", bottom help lines | invented-unmarked | 0x432200 | 2432-2441, 3199 |
| 13 | `Mode_Outro.str` on entry with the modetext cells | missing | ctor:1159, 0x443380 | - |
| 14 | `ani_Version.str` badge per wheel step; `Version_View` / `Sortstyle_View` banner per category | missing | 0x439f00, 0x4445c0 | - |
| 15 | Command-code entry (pedal held + keys) -> `toggleOption` @0x434f70: auto-play, FIX TARGETBAR plate, catch judging | missing | 0x4462e0 | - |
| 16 | Preview dims under the option layer | missing (minor) | 0x443380:229 | - |

On 2: update2 is decoded call-exact at 82%, and the port's comment says
"exactly as compiled". The two readings of arm 3 differ by one operand and
one disassembly read settles it; filed for the decomp side below.

## 4. RADIO CHANNEL SELECT and the COURSE WHEEL

The original has **no separate screens**. Channel select is
`SongSelectDirector` with `f78` in 6..9, parsing `system\<mode>\Stage.ini`
(`channel_normal`, three `channel_secret%d` banks, each channel's own key as
its stage list) into the same wheel rows; the port's header says so and is
right. The course wheel is not between stages at all: the four radio runners
run song select ONCE and loop the main game four times with a cross-fade
eyecatch between (`runRadioMix` @0x416d60, `moderunner.cpp:1085-1136`). The
geometry the port borrowed belongs to `InGameSongSelect`, an overlay INSIDE
the main-game director ticked during play. Port: `run_channel_select`
(:5039), `run_course_wheel` (:5254).

Faithful: Stage.ini path, keys and case handling; four stages published in
list order; the pool draw; the un-eased wheel and its wrap; hold-to-spin (since removed - its slot 0x1e is never driven, 2026-10-01);
move/confirm sounds; the preview after 0x1e idle ticks; the disc and info
paths; the channel ranking file layout; four rounds; the chart name under
`SOUND\<folder>`; the ring constants.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | Between-stage course wheel; the runner never re-selects | contradicts | 0x416d60, 0x425250 | 5254, 10184-10197 |
| 2 | Gauge CARRIES across radio stages (refilled only after a fail) **[verified]** | contradicts, very visible | 0x42e000 | 8105 |
| 3 | A fail is game over at ANY radio stage; port applies the keys modes' round threshold | contradicts | moderunner.cpp:1102 | session.h 113-118 |
| 4 | Ranking + ending once at course end, after a second total `runResult()`; port ranks per round | contradicts | moderunner.cpp:1118-1128 | session.h 120 |
| 5 | Confirm is keys 1/3/5, gated on slide 0 and nothing held; port uses START | contradicts | 0x43cf30:1738 | 5222-5226 |
| 6 | Wheel is a column of 202x200 discs at x=49 over `radiomask.bmp`, y = sin(angle*1.28)*330+130, with CourseLayout/info_Panel/info_u/d; port: one 256x256 disc at (326,102) | contradicts | 0x433180, 0x432ac0 | 5132-5138 |
| 7 | Rank table 8 rows at (120,89), 37 px pitch; port 5 rows at (40,250) | contradicts | 0x432bb0 | 5141-5148 |
| 8 | Course ease 1/5 of the gap with a 3 px snap; port 1/3 and 1 px | contradicts | 0x425ea0 | 5320-5335 |
| 9 | Course x base 90 (1P) / 550; port 40 | contradicts (marked) | directors.cpp:1213 | 5364 |
| 10 | Course-wheel scratch polarity inverted (copied from the channel wheel, whose inversion is real) | contradicts | 0x425ea0 | 5394-5398 |
| 11 | Pool by count (`count > rounds`) vs the original's routing by NAME (random/random2/.../11lab) | contradicts (latent) | ctor:660-757 | stageini.h |
| 12 | `Mode_Outro.str` precedes the channel wheel; port runs channel select before the mode intro and plays no outro | contradicts | ctor:1157 | 10001 vs 10149 |
| 13 | Routing by mode index, not "no song.bin" | contradicts (latent) | ctor:565-583 | 9598, 9990 |
| 14 | 80 s countdown with blip and auto-confirm | missing | ctor:1708, update2:819 | none |
| 15 | Eyecatch into stage 1 and crossFade between stages | missing | update2:955, moderunner.cpp:1093 | none |
| 16 | `channel_secret1..3` banks (the port's comment names `channel_hard`, the wrong key) | missing | ctor:606-643 | stageini.c |
| 17 | Captions (`%s %d/%d LV %d`, key legends), single disc, 5-row table, SongSelect_BG.spv, select2 on the course wheel, "pool minus played" list | invented-unmarked | - | 5063-5380 |

**THE OPTION LAYER IS HERE TOO (2026-12-23).** The four radio handlers carry
the song select's layer whole, and the port's channel select had none of it.
It now runs the song select's own code (`select_opts_*`, select.c): FX1
opens, turns and shuts it; page one is arrangement, note skin and auto
assist, page two fader, reverse/4D/5D and BGA; keys 2/4 and the pedal step
the panel skin, from both sides in 10/14RadioMix or with two seated; a white
key or the clock shuts it. After FX1 shuts it the confirm waits for the
slide (`g_37dcf08`); after a white key it does not. The choices ride a
`SelectOpts` into the credit. Two cells were wrong on the song select too:
page one's last cell is the auto assist in every mode but 5KeyMix, and
RubyMix's page is arrangement, auto assist, BGA under `EFFECTOR_CATE_x`.
The auto assist plays (2026-12-23): the lanes it names sound on time, pay
nothing, cost nothing, ignore the player's own control and wear the AUTO
badge (`ez2_auto_assist_key`, `ez2_skin_draw_auto`; `--assist N`). And a
held long note loops the LongNoteBomb in every keys mode and ScratchMix,
not EZ2Catch alone: a KOOL or COOL head, the key still down, until the
tail or the first release (`flare` in play.c). And the BGA row plays:
BLACK loads the panel's `_Black_` file, off does that and shows
`BG\BlackBG` in place of the song's scene and movie (`bga_off`;
`--background N`). EZ2Catch keeps its own two, the cover and nothing.
2P's own page two (the port's panel) plays too: fader, 4D and 5D on their
lanes, REVERSE on their field alone - the pieces both share turn only when
both chose it (`g_reverse[]`; `--p2-fader N`, `--p2-panel N`). And their
page one's arrangement: 2P's lanes are filled from their own copy of the
chart (`chart2`), a RANDOM they picked drawn apart from 1P's.

Doc fix from this review: `stageini.h`'s guess that the adjacent literals
are the `_goal`/`_grow` defaults (`8;8;9;10`, `10;17;26;35`) is proven by
`songselect.cpp:466-468`.

## 5. PLAY

`GAMEPLAY-AUDIT.md` covers scoring, the hold machine, the scroll and the
gauge deltas; none of that was re-audited and nothing here disturbs it. Its
"done" items were re-checked: the READY count is on the real clock with the
right cues; the dead-gauge logic and the 50/120 numbers are the original's;
the tick scroll and speed easing are wired. Original: update2 @0x4249e0,
`m424830`, effector @0x41e620/@0x41d920, dial @0x422f20, gauge @0x429170,
press @0x42d370, battle @0x41c660, start @0x41fa10. Port: `play_chart`
(:7374), `draw_playfield` (:669), `scene/skin.c`, `scene/lights.c`.

Faithful: the dial commands and clamps, judgement hot spot and per-grade
attach, bomb placement, the field backdrop quad, the hold bar's three-slice,
the press beam's edge semantics, the groove light pulse, the keysound order,
the effector charts and cells, the READY clip pick.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | Six 60 Hz counters count loop iterations at ~770/s: gauge-over ramp (120 = 2 s), stage-age gate 50, end ramp, effector pop-up frame, fade-in, press beam grow/shrink **[verified]** | contradicts | 0x4249e0, 0x41d920, 0x42a450 | 8885-8907, 8998, 9062; skin.c 652 |
| 2 | Gauge death: no `GaugeOver.wav` sting, no per-tick player drive (slots 10/11), no RubyMix `GaugeOver.str` overlay, CV2 with `g_elemCount > 1` leaves at once | missing | 0x41e620, 0x41dcc0, 0x4249e0 | 8880-8891 |
| 3 | Song end: the port's 2 s + miss-window tail, its "nothing held" gate (attributed to `m424830`, which has no key test) and its 120-tick fade are all invented; the original ends on the player's walk end (`v27`) and fades 26 ticks at step 10 | invented-unmarked | 0x4249e0, 0x424830, 0x450420 | 8060-8068, 8895-8907 |
| 4 | START held 5 s leaves every stage; the original gates it on `g_1b2eb44`, which nothing in src or the Ghidra dumps ever sets: a dead path in the cabinet, so the port's copy should be deleted, not gated | invented (dead in the original) | 0x4249e0 | 8258-8266 |
| 5 | 3,000 ms lead-in after the READY count; `start()` stamps the clock and the chart runs from its own zero | invented-unmarked | 0x41fa10 | 112, 7914 |
| 6 | Effector keys are per mode: 3/7 START-gated, 5/9 on the pedals (effector 3/4 dead), 4/8 one shared ladder; all keys modes hold-repeat after 500 ms | contradicts | 0x41e620 | 8280-8340 |
| 7 | Lamp pulse runs the whole song (audit said it was gated on `chart0.f8 >= 0xcd`; it is not); no per-grade press lamps (`kPressLamps`); no beat lamp on output 4 | contradicts / missing | 0x41c660, 0x42d370, 0x4249e0 | lights.c 220, lamps.c 375 |
| 8 | Gauge fill is a per-beat run of `f1c4c` textures laid as segments; port clips one bitmap | missing | 0x429170 | skin.c 929-948 |
| 9 | `JudgmentTex` cell-1 swap covers all five grades; port swaps COOL only | contradicts (minor) | 0x4280a0 | skin.c 1044 |
| 10 | Combo readout trigger (every change, hide at 0) | unverified | not in src | skin.c 1064 |
| 11 | "SPEED %d%%" flash | invented-unmarked | - | 9066 |
| 12 | Draw layering order under the field | unverified (child-list order not in src) | 0x402880 | 8916-9010 |
| 13 | Slot 0 (READY skip / leave), volume keys 0x24/0x25, channel skip 0x26 | missing (no channel) | 0x4249e0, 0x41c660 | - |

The `.pvi` unparsed-section list in `GAMEPLAY-AUDIT.md` is unchanged.

## 6. RESULT, TOTAL RESULT, GAME OVER, ENDING

Original: `ResultDirector` ctor @0x451f10, update2 @0x451550, update
@0x451b80, options @0x4512b0, place @0x450690, `TotalResultDirector`
@0x454990/@0x454800, `GameOverDirector` @0x44da30/@0x44db70,
`EndingDirector` @0x455df0/@0x455ce0, `runEnding` @0x415db0. Port:
`run_result` (:4095), `run_game_over` (:7317), `run_clip_screen` (:4519).

Faithful: the panel, readout and backdrop ladders; the readout cell bases
and order; the rate and grade ladder; the song plate; the all-combo rule;
the game-over trigger rule in `session.c`.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | 1P result auto-advance is 1,599 ticks (`f3108 - 1`), then a 26-tick fade with `NextStage.wav`; the port's 480 is the 2P case-4 bound | contradicts | 0x451550, 0x451f10 | 4107-4116 |
| 2 | Input ignored until tick 158 and only keys 1/3/5 (`m419780`); a skip goes to phase 7 | contradicts | 0x451550, 0x419780 | 4479-4494 |
| 3 | No score roll-up on a 1P keys result: update2 sets only phases 1, 4 and 7, nothing sets 2, 3 or 5, and `drawPlayers` redraws the static `m_2c64` **[verified]** (contradicts GAMEPLAY-AUDIT #13) | invented-unmarked | 0x451550, 0x451b00 | 4117-4126, 4341 |
| 4 | Sounds: Rank/Rank_Fail at tick 155 not 0; `result_count`/`result_rank` are not the ctor's names and `count.wav` is never played; NextStage/fNextStage on exit missing; BGM withheld on a fail | contradicts | 0x451f10, 0x451550 | 4232, 4319, 4383 |
| 5 | Not drawn: header cell 6 (`TT_Result_Top_c/_f/_course`), `result_grad`, `ver.str`, the option-icon strip (`Result_Eff.str`), the PLACE plate (`PLACE_1..4/c/f`), the stage number; readout drawn before RSongDraw | missing | 0x451b80, 0x4512b0, 0x450690 | 4357-4382 |
| 6 | "TOP FIVE"/"PLACED" table (original shows ONE plate), footer, "STAGE FAILED", "STAGE n/n", 1P WIN/2P WIN/DRAW text (original: `battle_result_*.str`) | invented (table marked; rest unmarked) | 0x450690, 0x451200 | 4396-4456 |
| 7 | RSongDraw loops from 0x5f, AllCombo.str loops; port holds both | contradicts (minor) | 0x451550 | 4368-4379 |
| 8 | Stage plate cell 2 is `TT_stage_0`, not the mode icon | contradicts (minor) | 0x451f10 | 4265-4268 |
| 9 | TOTAL RESULT: a second result after stage 4 in modes 6..9, 1P only (`g_1b2e7c4`), 1,080-tick hold, decide.wav and fade; absent | missing | 0x450620, 0x454990, 0x454800 | main 10300-10410 |
| 10 | GAME OVER holds its last frame to tick 200 then fades at step 7 (~237 ticks); skip is any play key after tick 60; port ends at clip end (120), START only, no fade | contradicts | 0x44da30, 0x44db70, 0x44d9d0 | 7317-7335 |
| 11 | ENDING (`Ending.str` >= 120 ticks, `gameover.str` >= 50, 26-tick fade, ending.wav loop, initials cleared) absent; the port's `Mode_Outro` in its place is the song select's entry clip | missing / invented-unmarked | 0x415db0, 0x455df0, 0x455ce0 | 10405 |
| 12 | 2P battle result (panels, per-side clips, verdict clip, BattleMessage, 600+480 timing) | missing (stand-in marked) | 0x451f10, 0x451200 | 4428-4453 |

Correction to `GAMEPLAY-AUDIT.md:1137`: of the five samples it says no
reconstructed code plays, four have play sites (bonus via `m451180` on a
CV2 all-combo; NextStage/fNextStage in case 7; BattleMessage in case 4).
Only `SetBonus` has none found.

## 7. RANKING display and NAME ENTRY

`RankingDirector` is one class with two faces on `g_1b2f024`. The twelve
standard runners set it to 1 around the call (`moderunner.cpp:1511`)
**[verified]**: under it state 1 goes straight to 3 (name entry), the 99-row
scroll is never entered, and the backdrops are the VRanking set. The
`g_1b2f024 == 0` face (scroll, ramp, then name entry in place) is reached only
by the four radio runners at course end and by the tutorial arm. Original:
ctor @0x457a90, update2 @0x45bc30, update @0x45a290, stepper @0x45aaf0,
go/no-go @0x456870, writers @0x456b20/@0x4570a0. Port: `run_name_entry`
(ranking.c), both faces since 2026-12-23: with a channel it is the course's.

Faithful: the wheel (50 glyphs, ring, ease, snaps), END/DEL and the key
rows, confirm on START or END with rank.wav, the sound set, the `EZ2AC_FN`
rewrite, the overlay geometry, the row art and column walk, the ramp, strict
placement, the per-chart file format and path, the flow gate.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | 99-row scroll shown after every stage; standard modes only open the name-entry face | contradicts | 0x417670, 0x45bc30:137 | 10322, session.c 87 |
| 2 | Auto-scratch/auto-pedal skips name entry AND the file write | missing | 0x457a90:269, 0x45bc30:192 | 10332 |
| 3 | Timer 40 s with `time_%d` digits at (186..196,330); expiry plays rank.wav and confirms; port 30 s, no digits, silent | contradicts | 0x457a90:606, 0x45a290:97 | 5445, 5698 |
| 4 | Name entry uses `Vranking_bg.spv`, `VrankingBG_1.str`, `vranking_int/loop.str` with the mode icon in cell 8, `TT_RankCusor.str`; port loads the plain ranking set | contradicts | 0x457a90:843-866 | 5461-5466 |
| 5 | Two-column layout drawn for a duo; original forces state 5/6 (no ranking, no entry for 2P) | contradicts | 0x45bc30:64-91 | 4941 |
| 6 | After the screen the original shows the `Mode_Intro` plate with ModeIntro.wav for up to 420 ticks on stages before the last | missing | 0x45bc30:216, 0x45a290:290 | session.c 96 |
| 7 | START exits the ranking display; the original has no player exit from it | invented-unmarked | 0x45bc30 | 4996 |
| 8 | "RANKING", mode name, "YOUR SESSION", key legend | invented-unmarked | 0x45a290:87-108 | 5565-5615 |
| 9 | Radio modes load, insert into, DRAW and write the channel table `ranking_<mode>_<channel>.bin` | fixed 2026-12-23 (`ez2_mode_ranking_submit`) | 0x457a90:317, 0x4570a0 | ranking.c |
| 10 | Mode-wide score = sum of (+0x254 + +0x258 + bonus) per stage, not sum of `sc.score` | contradicts | 0x457a90:397 | 10256 |
| 11 | Dup test compares against an unloaded row; the qualifying score is tested without the bonus | contradicts / unverified | 0x456870 | 10336-10356 |
| 12 | Per-chart file written at the result under the default name and patched later; original writes once, after confirm | contradicts (ordering) | 0x456b20 | 9145, 10366 |
| 13 | Wheel column clamped to slot 7; original moves to slot 8 (x = 479) | contradicts (minor) | 0x459bc0 | 5590 |
| 14 | Name-entry charset 48 vs the 50-glyph map (`e`/`b` cannot render) | contradicts (minor) | 0x4ae454 | 5432 |

## 8. TEST MENU

Original: `SystemMenu` update @0x474340, update2 @0x474660, `nextRow`
@0x4744c0, `prevChoice` @0x474490, `setLabel` @0x474500, `TestModeDirector`
ctor @0x4766e0, buildMenu @0x476260, `TestModeSink::onMenu` @0x4763e0, the
page classes in `src/testinput.cpp` and `src/testgameoption.cpp`. Port:
`run_test_menu` (:6218), `testmenu_draw` (:5781), `ez2/testmenu.c`.

Captions are `.rdata` the decomp carries only as placeholders, so every
caption is unverified and the port says so. Faithful: the top-level row order
0..6 and which door each opens, `nextRow`/`prevChoice`/`addEntry`, the
lighting page's semantics, the input test's exit chord, SERVICE = down, TEST
from the attract screen, return-to-the-opening-row.

| # | finding | status | original | port |
|---|---|---|---|---|
| 1 | 1P START moves UP, 2P START and SERVICE DOWN (`update2`'s second block; the hint text "1P Start Button to Up, 2P Start Button to Down" @0x49f990); port has them reversed and calls the upward cursor its own addition | contradicts | 0x474660 | 6458-6464, testmenu.c 88, README 107 |
| 2 | TEST / EFFECT 1 step a value UP (`value++`), EFFECT 4 steps DOWN; port steps down on both and EFFECT 4 is dead | contradicts | 0x474660, 0x474490 | 6163, 6466-6476 |
| 3 | `enabled` is set for every row by `setLabel`; captions are selectable doors. Port ties it to `choice_count` and dims VIDEO/SOUND/BOOKKEEPING/GAME OPTION | contradicts (model) | 0x474500 | testmenu.c 29, 6245-6256 |
| 4 | Top level has 8 rows with EXIT at 7; port has 9 with an unmarked PORT SETTINGS at 7 | contradicts | 0x476260 | 6237-6238 |
| 5 | Every sub-page opens on its EXIT row (2/3/6/9); port opens on row 0 | contradicts | 0x476020, 0x475220, 0x474d80, 0x477000 | testmenu.c 14 |
| 6 | Layout: label x=100, value x=380 (0x118 is an offset from 100), white/grey/0xffff colours, no glyph, version at (525,22), hint at (20,440) | contradicts | 0x474340, 0x476640 | 5781-5838 |
| 7 | Row 0 switches the caption language live and EXIT persists "Language"; port's row does nothing | contradicts / missing | 0x4763e0 | 6224, 6165 |
| 8 | Entering clears credits (`have = 0`), stops coin counting, lights lamps 8/9/10/13; leaving latches the testMode flags and `g_testModeFlag` (which makes the ENDING skip itself) | missing | 0x4766e0, 0x4761e0 | 6218 |
| 9 | Exiting restarts the title round; ESC also leaves | contradicts | 0x44df10, 0x4765e0 | 6760-6766 |
| 10 | TEST also works on song select (code 2), the mode-select gate (4) and in-game (6) | missing | songselectupdate2:459, 0x415f00 | 6763 only |
| 11 | VIDEO / SOUND / BOOKKEEPING / GAME OPTION pages absent (contents in the reviewer's report: grid/colour bars; five tone tests and the volume commit; the counters and the `*.bin` purge; CreditCoins 0/1/4/5 and AdvSound) | missing | 0x477390, 0x477000, 0x474d80, 0x475220 | 6245 |
| 12 | `EZ2AC.ini` writes and re-encrypt (Language, CreditCoins, AdvSound, GameVolume, TotalCoin, ServiceCoin) | missing (deliberate) | 0x4142b0 | portcfg.h |
| 13 | Input test's 20-marker picture and analog read-outs | missing (marked) | 0x4754b0 | 5840-5870 |
| 14 | ">" glyph, rule, footer text, colours, extra lighting caption row, NEON as two-way | invented-unmarked | - | 5793-6391 |
| 15 | PORT SETTINGS / INPUT MAP pages, config files, `--test`, `EZ2_TEST_PAGE` | invented-marked | - | 6280, 5967 |

## 9. THE FLOW BETWEEN SCREENS

Original: `EZ2AC::runGame` @0x417e90, `Obj401780::run` @0x401930, the screen
slots in `src/ezscreens.cpp`, the thirteen runners in `src/moderunner.cpp`,
`src/runcv2mix.cpp`, `src/runspacemix.cpp`, the main-game exit codes in
`src/ez2djsink.cpp` / `src/ez2djfinish.cpp` / `src/ez2djgameover.cpp`,
`ScrFader` @0x450420/@0x450450. Port: `main()` (:9231-10439),
`ez2/session.c`.

The process level is: WARNING once, then a loop of TITLE whose exit code
picks quit (0), TEST MODE then a new title (2), WARNING SHORT then a new
title (3), or MODE SELECT and one of thirteen runners (1), followed by
`saveSettings()` and a new title. Inside a runner the main game returns 2
(normal end), 3 (immediate game over: survival gauge), 0 (slot 0 pressed),
1 (chart failed to load), 5 (a mid-session 2P join: the runner re-seats and
REPLAYS the round), 6 (TEST). The fail flag `g_1b2ea28` is raised only under
the operator's `UseGameOver`; a first-stage death latches `g_1b2efb4`, which
moves the game-over threshold from round 2 to round 1; and `m420570`
@0x420570 forgives a finished-but-dead first stage in every keys mode except
RubyMix and CV2.

Faithful: the three-round keys shape (select, game, result if not failed,
ranking if 1P and not continuing, intro if continuing), the round count
(3 hard-coded, or the .gds third int for radio), backing out of song select
returns to the title with no ending, the mode-select countdown, either START
seats on the title.

| # | finding | status | original | port |
|---|---|---|---|---|
| F1 | Every completed session ends with `Mode_Outro.str`; the original runs the ENDING (`runEnding` also blanks initials and scores) | contradicts / invented-unmarked | 0x415db0, 0x455df0 | 10395, 4663 |
| F2 | A separate mode intro before the first song select; `runModeIntro` is called only after a result, on continue or a 2P condition | contradicts | 0x416020, 0x44c860 | 10152 |
| F3 | Game-over threshold hard-coded at round 2; the `g_1b2efb4` latch, the stage-1 forgiveness and the 1P guard (5Key/7Street/Street) are missing | contradicts | 0x416b90, 0x420570 | session.c 27, 198 |
| F4 | Code 3 (immediate game over without a result), and codes 0/1/6, are not in the port's machine; a survival-gauge death shows a result | missing | 0x424830, 0x4248c0 | session.c 203 |
| F5 | Ranking gating: a 2P session gets ranking every round (`listed_entries` never set from the join), radio gets one per stage instead of once at the end, CV2 gets one instead of none, SpaceMix has no player-count test | contradicts | moderunner.cpp:1511, 1124; runspacemix.cpp:100 | session.c 105, 10120 |
| F6 | TOTAL RESULT absent (radio, after stage 4; 1P only in 5/RadioMix) | missing | 0x450620 | 10083 |
| F7 | Radio: song select ONCE, then a 26-frame `crossFade` eyecatch with `Stage_N.bmp` between stages; port steps through select each round (silently) and shows no eyecatch | contradicts / missing | moderunner.cpp:1078, 0x415200 | session.c, 10196 |
| F8 | CV2Mix has its own runner: no threshold, no ranking, no intro, a failed round shows NO result and zeroes its level, a still-up fail after three rounds runs GAME OVER instead of the ending | contradicts | 0x417a30 | session.c (generic) |
| F9 | The code-5 2P join-in-progress replay is never triggered (`EZ2_GAME_RETRY` only for an unreadable chart) | missing | 0x4248c0:223 | 10254, 7272 |
| F10 | Operator `UseGameOver` not read; the port fails unconditionally | contradicts | 0x417e90:113, 0x4204b0 | 10259 |
| F11 | Screens absent: WARNING, WARNING SHORT (the attract cycle's other half, coin mode only), the `ShowCredit` overlay on every non-game screen. The tutorial round is NOT absent: its gate `g_1b2eb44` is never raised, so the cabinet never runs it either | missing | 0x45c320, 0x469b00, ezscreens s5 slots | 6650 |
| F12 | TEST during play or select not routed (the original runs test mode and then ends the round) | partial | 0x416320 | 6738 |
| F13 | Fades: one 12-in / 10-out pair for everything; originals are 26 frames in/out on the main game, 37 out on game over, 26 in and 9 out on mode select, -10/frame on result and ending, +10 on the radio eyecatch; the clip screens cut with no fade | contradicts | 0x450420, 0x450450 | 1852, 4519 |
| F14 | Passive screens sleep 16 ms without subtracting frame time, so `secs = 40 - frames / 60` drifts long; the play loop is unpaced (finding 5.1) | drifts | 0x401930 | 6797, 7280 |

On the title's START exit: the flow reviewer read a 128-frame fade from
`m44dec0` @0x44dec0; the title reviewer found that the first-player seat
path sets `m_attract = 1` directly and the fade call sits only on the
second-player path, which is dead (`m_1654` is only ever written to 0). The
source agrees with the title reviewer **[verified]**: on START the outro
plays its 240 frames and cuts on `isDone()`.

## Reachability: what is actually in the shipped loop

The original ships classes, clips and samples that no reachable code ever
runs, and an audit that says "missing" for one of those would send the port
building a screen the cabinet never shows. So every item above that asks
the port to ADD something was traced from `EZ2AC::runGame` @0x417e90 down
to the flag or setting that gates it, and that flag's writers were searched
in `EZ2DECOMP/src`, both Ghidra dumps, and the twelve shipped `.gds` files under the
configured game root (`[General]`, `[Background]`, `[Slot1/2]`,
`[JudgmentLink]`, `[ShowCredit]` in all twelve; `[Gauge] Type = 0` in
7streetmix only; `[InGameSongSelect] Use=0` in 10radiomix and clubmix only;
`MaxBaseStage=4` in the four radio modes, 3 elsewhere).

**REACHED in the shipped build - integrate.**

| item | the gate, and who opens it |
|---|---|
| WARNING at boot (1.1) | `m_f18 = 1` in the app ctor (`ez2acapp.cpp:150`), tested once at :163. Every boot. |
| `ShowCredit` overlay (1.2, 9.F11) | built by the `s5` slot of every non-game screen, unconditionally. |
| `Title_Intro\Coin.str` (1.3) | `m_1648 = 1` whenever `need == 0`; free play always. |
| Mode-select state-3 intro hold, category glow, page slide-out (2.4, 2.11, 2.12) | in update @0x4491b0 with no flag. |
| Song-select countdown, `Mode_Outro` on entry, eyecatch phases 7-8-9, version badge, category banner (3.1, 3.9, 3.13, 3.14) | phase machine on `f_bfdb4`; `= 8` at update2:~957, `= 9` at ~1030, no flag. |
| Song-select command codes (3.15) | entered from `songselectrepeat.cpp:42-75` with the pedal held; the code TABLE is external data, the input path is live. |
| GaugeOver.wav, per-mode effector keys, press lamps, beat lamp, per-beat gauge run (5.2, 5.6, 5.7, 5.8) | effector/panel updates, gated only on mode. |
| Result header, grad, `ver.str`, `Result_Eff`, stage number (6.5) | update @0x451b80 unconditional; the PLACE plate needs `g_eventMode == 0 && g_modeIndex != 12` (`resultctor.cpp:1360`), an `.ini` key that defaults off. |
| Result timing and NextStage (6.1, 6.4) | case 1 / case 7 of update2, no flag. |
| DrawModeIntro after a stage (2.3, 9.F2) | `g_1b2ea34 == 1`, or 2P with `g_elemCount <= 1`. **`g_1b2ea34` is not a "continue" flag**: `sink.cpp:253` raises it when the gauge hits zero with `g_elemCount == 0`, i.e. a FIRST-STAGE death, which `m420570` @0x420570 forgives in every keys mode but Ruby/CV2. So the 460-frame plate is what a 1P player sees after dying on stage 1 and being let through; `session.h:106`'s `continuing` needs renaming. |
| Name-entry face every 1P stage; scroll face at radio course end; `Mode_Intro` interlude (7.1, 7.6) | `g_1b2f024` per runner; states 5/6 entered from state 4 or the ctor's phase-5 seed. |
| TOTAL RESULT (6.9, 9.F6) | `g_1b2e7c4 = 1` in all four radio runners when `g_elemCount >= 3`; `MaxBaseStage=4` in their `.gds`, so stage index 3 is reached. |
| GAME OVER hold and fade (6.10) | `m44d9d0` at tick 200, no flag. |
| ENDING (6.11, 9.F1) | `runEnding` at every runner's tail. Its ctor ends itself on `g_testModeFlag` (set only by leaving test mode, cleared by the next title) or `g_1b2e7cc > 0`, and **`g_1b2e7cc` has no non-zero writer** in src or the dumps (only `= 0` at `titlector.cpp:102`). Live. |
| Test-mode pages, `EZ2AC.ini` writes, entry side effects (8.8, 8.11, 8.12) | `onMenu` items 1/4/5/6, no flag. |
| Radio: gauge carry, fail-anywhere, crossFade eyecatch, ranking once (4.2, 4.3, 4.15, 9.F7) | in `runRadioMix` @0x416d60's loop, no flag. |

**CONDITIONAL on operator configuration - integrate behind the setting.**

| item | setting |
|---|---|
| WARNING SHORT and the 46 s attract cycle (1.9) | `CreditCoins != 0` (`need`), read at `obj40c180.cpp:274`. A free-play cabinet never shows it. |
| InsertCoin prompts, `Common\Coin.str`, Title_coin.wav, the 20-credit sweep, the coin-reset code (1.10, 2.13) | the same counter. |
| Attract song (1.11) | `AdvSound == 1` or coins present. |
| `UseGameOver` (9.F10) | `.ini`, default 1. |
| Audience panel | `g_useAudiencePanel` from `maingame.cpp:1005`, a `.gds`-driven argument; no shipped file enables it. |

**DEAD in the shipped build - do not integrate, and remove where the port
already built it.**

| item | why it never runs |
|---|---|
| The TUTORIAL round (9.F11) and the **START-held-5-s stage leave** (5.4) | both gated on `g_1b2eb44 != 0`; its only writers are `= 0` in src (`gamestate.cpp:261`, `modeselectctor.cpp:265`, `moderunner.cpp:859/984`) and in both Ghidra dumps. The port's 5 s leave (`ez2play.c:8258`) reproduces a path the cabinet cannot take: delete it rather than gate it. |
| Exit code 3, the survival gauge (9.F4) | `f794` is the `.gds` `[Gauge]` int (`maingame.cpp:1477`); the one shipped section is `Type = 0`. |
| `InGameSongSelect`, the overlay the course wheel borrowed (4.1) | both shipped sections are `Use=0`; the wheel is doubly unfounded. |
| Result phases 2, 3, 5: the roll-up and the battle transfer (6.3) | no writer of `f2c40` to those values anywhere. `GAMEPLAY-AUDIT.md` #13 should be reversed. |
| Demo play (`fd10 = 4`) | `g_demoPlay` has no writer. |
| The ranking suppressor `g_1b2ef70` (7, 9.F5) | never raised; always 0. The port's `suppress_ranking` must not be fed from it. |
| The 2P ranking columns (7.5) | 2P forces state 5/6 before the switch. |
| The title's second-player fade path, `hiddencmd.wav` on the title | `m_1654` is only ever 0; the sample is created and never played. |
| Title scanline (1.14) | attached, never ticked - confirmed in the bytes 2026-09-03 (`REQUESTS.md`: ctor sites only). The port keeps its draw as a MARKED deviation because the owner saw one on the cabinet; `NEEDS-OWNER.md` item J asks whether that was a drawn overlay or the monitor. |
| Mode select: the diff-style pick (`f95e4 = 5`), the label strips, the PatchNote bar, the category header (`f9454`) (2.16) | no setter / parked off-screen. |
| `NoticeTap.wav`, `count.wav`, `SetBonus.wav` (6.4) | created, no play site. |

**UNVERIFIED trigger - do not build on it.**

| item | what is known |
|---|---|
| Exit code 5, the mid-session 2P replay (9.F9) | raised by `EZ2DJSink1` when its fader reports state 4 (`ez2djsink.cpp:221`, `directors.cpp:1580`); which fade orders that, and whether it is a join, is not in matched code. |
| `g_1b2efb4` dropping again (9.F3) | latched at `catchpanelgds.cpp:547`; no clear site found. |

## What to fix first

Ordered by how much of the cabinet a player loses and how contained the fix
is; every item is in the REACHED or CONDITIONAL table above.

1. **Pace the play loop's counters** (5.1). One clock-derived tick count in
   `play_chart`, and the six counters read it. The rule is already written in
   `GAMEPLAY-AUDIT.md`; this finishes applying it.
2. **The song-select countdown** (3.1, 4.14): 80 s, drawn digits at
   (568,20)/(590,20) from `VF\TimeFont\Time_%d`, tick under 10, auto-confirm
   into the 10 s difficulty page. The mode select already has the machinery.
3. **The ranking faces** (7.1, 9.F5): name entry only for the standard
   modes, with the VRanking backdrops (7.4) and the 40 s timer (7.3); the
   scroll face only at radio course end.
4. **The test menu's two reversals** (8.1, 8.2): swap the STARTs, make
   TEST/FX1 step up and FX4 step down, and delete the "port's own addition"
   comment on the upward cursor.
5. **The mode-select prompt side** (2.1) and START-resets-wheel (2.6).
6. **Delete two dead paths the port built**: the START-held-5-s stage leave
   (5.4) and the result roll-up (6.3). Rename `continuing` to what
   `g_1b2ea34` is (a forgiven first-stage death) and route DrawModeIntro
   from it (9.F2).
7. **The result's timing and sounds** (6.1, 6.2, 6.4): 1,599 ticks, input
   from 158, Rank at 155, NextStage on the way out.
8. **The radio course** (4.2, 4.3, 4.1): carry the gauge, fail anywhere is
   game over, drop the between-stage wheel for the 26-frame eyecatch.
9. **The missing screens**, cheapest first: WARNING (one clip, 10 s),
   ENDING (two clips), the GAME OVER hold and fade, TOTAL RESULT.
10. **A credit model** (1.4, 1.5, 2.13, 8.8): even a free-play port needs
    `have`/`need` for the title's START gate, the second seat, the prompt
    variants and test mode's reset; it also unlocks the CONDITIONAL rows.
11. **Mark or remove the unmarked text** (the shape-6 list above).

## For the decomp side (`REQUESTS.md` material)

- **`SongSelectDirector::update2` @0x446540, the non-radio chase's third
  arm.** The decode has `50.0f > d && d > nf * -50.0f`; the port has
  `d > -50.0f` and says "exactly as compiled". One read of the compare's
  operand settles whether upward scrolling is a flat 5/tick.
- **`KEZPlayer` slot 27 (`v27`)**, read by update2 @0x4249e0 to end the
  stage: `ezscreen.h:457` calls it "nonzero while held", which cannot be
  right (the caller has no key test). The play reviewer's reading is the
  walk-end flag `drainQueue` @0x40fd70 drops. Naming it decides the
  song-end rule.
- **`ResultDirector::f2c40` writers.** Nothing in `src/` or the Ghidra
  dumps sets phases 2, 3 or 5. If an unreconstructed writer exists the
  roll-up finding (6.3) is wrong; if not, `resulttween.cpp`'s helpers are
  dead on the 1P keys screen.
- **`g_1b2ef70`** (the ranking suppressor) is only ever cleared in
  reconstructed code; who raises it decides whether the standard modes ever
  skip name entry beyond the auto-assist rule.
- **`g_1b2efb4`** is latched on a first-stage death; where it drops again
  is not in `src/`. *(Answered 2026-10-01, decomp fb8e82e: only the
  TitleDirector ctor clears it - the port's per-credit rules match.)*
- **Slots 0x1d/0x1e** (mode select and channel select hold-to-repeat) are
  outside `bindButtons`' 26 entries; their physical control is unknown.
  *(Answered 2026-10-01, decomp 87b08bd: there is none - nothing writes
  them, so every hold-repeat reading them is dead in the original. Row 10's
  "missing" is correct as it stands.)*

## What the coordinator re-verified directly

Each reviewer's headline was re-read in `EZ2DECOMP/src` before it went in:

- title 4 (`titleupdate.cpp:130-155` and every writer of `have`);
- song select 2 (`songselectupdate2.cpp:1135-1210` against
  `selectwheel.c:90-131`, and update2's 82% call-exact status);
- play 1 (`ez2play.c:8885-8907, 9086` and the unpaced-loop comment at :8221);
- result 3 (every `f2c40 =` in `resultupdate.cpp`);
- ranking 1 (`moderunner.cpp:1511-1520`, `rankingtick.cpp:137`, `:1124`);
- radio 2 (`stagesetup.cpp:253-270`);
- the title-fade disagreement (`titlector.cpp:342-358`, `titleseat.cpp:38, 56`);
- every gate in the Reachability section (`g_1b2ea34` at `sink.cpp:253`,
  `g_1b2eb44`, `g_1b2e7cc`, `g_1b2ef70`, `g_demoPlay`, `f2c40`, `f794`
  writers in src and the Ghidra dumps; the twelve shipped `.gds` files).

The nine full reports, with the evidence lines behind every row above, were
written to the session scratchpad and are not committed; the tables here
carry the addresses needed to re-derive any of them.

## Addendum 2026-09-08: what the screen oracle measured

`tools/oracle/` now runs the ORIGINAL and the port through one input script
and diffs the recordings frame by frame (README there). Under the port's
faithful mode (`EZ2_FAITHFUL=1`, implied by a recording: build number, text
plates, HD pack and the play readouts all off), the first two scripts said:

* **WARNING: pixel-identical**, 600 frames, mean difference 0.00. The
  original draws the picture with a DirectDraw `Blt`; the port's quad lands
  on the same pixels, which is also what fixed the half-pixel rule between
  the two APIs.
* **TITLE: the original's first frame is fully lit; the port fades in from
  black over ten frames** (`core.c`'s fader, `FADE_IN_FRAMES`, applied at
  every screen entry). 93.9% of draws match; the rest is the logo glow's
  alpha (the port's fade colour rounds to 02020202 where the original has
  00000000) and the port's own full-screen black fill each frame, which
  the original never issues. START leaves the title 241 frames after the
  press on both sides.
* **MODE SELECT: the countdown digits sit one pixel left (port x 567.5
  against 568.5) and step one frame late** (`time_3` first drawn on frame 84
  there, 85 here). The original keeps every tab's plates parked off screen
  (`casual_*` at x -448, `stco_*` at -421.., `speicalmode_cv2mix` at 575,
  the turntable notice at 645) for the whole screen; the port draws only
  the visible tab, so a tab switch's slide-in has nothing to slide.
  `press_s` fades with alpha 05050505 where the original has 00000000.
* **Video cannot be verified this way**: the original's video player
  creates its surface (`VIDEOTEX`) but never draws it under Proton, so a
  video background is black there and the comparer leaves those frames'
  pixels out.

### Later the same day: through a whole 5K stage

The scripts now reach every mode (`tools/oracle/scripts/head*.osc`) and play
a chart from its note list (`gen_play.py`). What a silent and a played
5KeyMix stage on `11stargazer` said, faithful mode on:

* **MODE SELECT, navigation.** The FX1+START page chord and the turntable
  agree on both sides plate for plate (five single-unit frames = one plate;
  21 or 24 units = two). Mode select's plates sit one pixel left on the
  port (x 63/90/213 against 64/91/214). The port leaves mode select 74
  frames after the confirm, the original 430: the original's leaving
  slide-out and intro state (audit findings 4 and 11) are what is missing.
  **FIXED 2026-09-08** (title.c): the confirmed state holds 421 frames on
  every original recording (201 in CV2), the plate on black once the
  65-frame clip is done - f9434 counts one a tick under the streamed
  voice, not the decomp's 0x14. The mode screen is now 550 frames on
  both sides. The countdown was also a frame late (39 at frame 85, the
  original's 84) and its digits a column left: the clock starts at frame
  24 and the digits sit at 569/591. The title's frame 0 was a black
  fade-in the original does not have; removed. Then the hold moved INTO
  the mode loop: the original keeps drawing the backdrop, the prompts
  and the credit plate under Mode_Intro.str (frame 189's list), its fade
  starts lit at 20 and steps 10, floors at 1 through state 3, is drawn
  twice a frame in states 0..2 and once after, and the credit plate goes
  over it unfaded. Mode draw match 45% -> 67%; frame 549 pixel-identical,
  frame 0 differs only by the video the original cannot draw.
* **SONG SELECT.** The ranking panel's text sits 41 px left and 27 px low
  on the port (glyph rows at x 503.5 y 168.5 against 544.5 / 141.5).
  **FIXED 2026-09-08** (select.c): the panel, name rows and score rows
  moved 41 right and 27 up; the panel rests at 504,103 on both sides and
  its slide-in from 717 matches frame for frame (ease and alpha, frames
  901-918 of ranking5k). Two more differences found and fixed with it:
  the original draws the panel at every brightness (an invisible quad at
  x 717 while it is out) and slides it out at 25 px a frame from the
  confirm (state 7's unconditional shrink); the port gated the draw on
  brightness and left the panel up through the fade. Then, from the same
  frame's draw list (select frame 300 of play5k_hits): the name rail's
  plates sat half a pixel left and up (26.0/189.3 against 26.5/189.8)
  and were TINTED by the band where the original draws a GRADIENT - left
  corners white, right corners the band (15tyr ffffffff/64646464), a
  signed band ORed into the word as-is (ffffffd3 off the bottom); the
  stage plate was drawn 5/6 where the original draws 2/2; the first tab
  read CUSTOM because the user-song bank was on (off in faithful mode
  now). And EVERY LOOPING CHART WAS A FRAME SHORT: the engine resets a
  chart on the tick AFTER the one that reached its last key, so the
  state at the last key is drawn once and then frame 0 - Title.str holds
  image 0 for three frames at its wrap, songselect_layout.str's loop
  wraps at 301, Coin.str shows frame 0 once more after 0..118. The port
  looped at `frames % last`; it is `% (last + 1)` everywhere now
  (ez2_bga_clip_period). Title 92.8% -> 95.2%, mode 67% -> 74.7%, select
  35% -> 48.9% draw match, select pixel diff 10.95 -> 4.73. The
  disc art and its masks sit 1.2 px high (y 142.7 against 143.9). The
  first tab reads CUSTOM where the original reads OTH. Key 1 opens the
  difficulty page and a second key 1 starts the stage on both sides; both
  leave the wheel 137 frames after the second press.
* **PLAY.** With no input the original plays the whole song on an empty
  gauge (7833 frames, then a mode intro and the next song select); the
  port leaves the play screen at gauge death after ~4000 frames. The
  original draws the credit plate (FREE PLAY, 260..380 x 448..462) over
  the play screen; the port draws none. The judgement graphic differs in
  size and place (the original's FAIL is larger and higher).
* **BETWEEN STAGES.** The original runs DrawModeIntro (0x48d444, 460
  frames); the port's clip took 65 and was named `clip` - it is named
  `modeintro` now so the two align.
* **Recording conditions that matter.** The original's play is keyed on
  time, so it must hold 60 fps: the DLL's present hook paces it (the
  desktop is 240 Hz and DXVK's limiter did not take), and nothing else may
  load the GPU during a recording - a concurrent headless port run pulled
  it down to 48 fps. The port under the SDL dummy audio device must use
  the wall clock, and its unpaced play loop is paced by the recorder.
* **PLAY, the READY count - CORRECTED.** An early estimate from the note
  quads crossing the target bar put the original's chart zero at play
  frame 316; the song-start hook (KSongPlayerBase::start @0x414630, the
  oracle's `chart` pseudo-screen) then measured it at frame 382, against
  the port's 380. The stage does NOT start late on the port. What differs
  is the first ~27 frames: the original shows its READY from the screen's
  first frame and stalls twice while loading (frames 5 and 26), the port
  shows the song select's last picture for 23 frames, then loads, then
  starts READY - a picture difference, not a timing one.

### A played 5K stage, both sides from the chart's own zero

With presses stamped from `screen chart`, the original scored KOOL 106 /
MISS 4 (max combo 58, 31800) and the port KOOL 100 / COOL 6 / MISS 4 (max
combo 48, 30900); the port's own log said its presses landed +17 ms from
their notes - which turned out to be the recorder's stamp, not the port's
latency (corrected since: 0 ms, KOOL 110 / MISS 0). Then:

* **PLAY.** (An earlier line here put the score digits 17.5 px left and
  26.5 px high; that paired the port's score row with the original's
  max-combo row. Both sides draw the score row at y 412 and the max-combo
  row at y 439 - retracted 2026-09-08.) The field frame -
  `1p_panel`, `1p_right`, `target_bar`, `1p_gauge` - is drawn opaque (blend
  ONE/ZERO) by the original and alpha-blended (SRCALPHA/INVSRCALPHA) by the
  port. The field's dark overlay is at integer coordinates (39,-1..180,374,
  the drawRect family) on the original and on the half on the port. The
  note quads themselves match. `1pGrvLight` fades with a different
  rounding (fd vs f8 alpha). **THE NOTE BEAMS WERE MISSING - FIXED
  2026-09-08** (scene/skin.c, platform ezDrawLine): four two-vertex
  D3DPT_LINELIST draws ride every note on the original - the tap and hold
  drawers run Panel::m427bd0 (a rectangle's two vertical edges, at the
  lane's x and x + w - 1) a fourteenth of the field times the scroll rate
  above and below the note, the lower one clamped at the target bar's
  bottom (f18d4 = 368), in the lane's BkColor1 alpha with each colour
  channel scaled 255/200 (c80000ff -> 000000ff on a blue lane, 96ffffff
  -> 00ffffff on a white one). The recorder had read those records as
  colour fills (type 2 is both a LINELIST and a COLORFILL in the format).
  With them the target bar was found ONE PIXEL LOW and alpha-blended
  where the original's is at Coord y - 1 (361.5) and additive 2/2. All
  ten lane edges now match colour for colour and pixel for pixel. Then
  (same day): 1p_panel, 1p_right and the gauge fill are drawn ONE/ZERO
  like the original's; the gauge fill sits at its Coord unbiased (the
  original draws it through m404660, whose half-texel bias lands on the
  wrong quad), and the credit plate is drawn over the play screen. The
  comparer now knows the drawRect family (untextured quads) carries the
  original's own one-pixel bias, so the dark overlay pairs. Play draw
  match 50.5% -> 64.6%, chart 37.7% -> 51.1% on play5k_hits. The target
  bar SWAYS (m428c60: (int)(2 sin) on the stage clock, a 960 ms period,
  rows 362..364 around its Coord 363) - the port's is on the same clock
  now, and the earlier "one pixel low" was one phase of the sway. BOTH
  SIDES STALL during the chart (the original for up to 2.5 s a frame under
  Proton, the port for up to 0.7 s at the song's start), so the comparer
  pairs chart frames by ms since the song's start rather than by index.
  The target bar's marker CYCLES (m42bce0: cycleFrame(f28, f2c) - the
  chart position modulo the beat in six steps, stepped back one and
  floored, so frame 0 for a third of the beat then 1..4) and the groove
  light's pulse is the same counter with 255 steps (fadeStep), both on
  the CHART'S ticks, not the clock; the port held frame 0 and pulsed on
  the ms. Both now follow the beat, the port about a frame ahead of the
  original relative to the recordings' chart mark (its zero is the READY
  count's last frame, the original's the frame after start()). Chart draw
  match 49.4% -> 52.2%. The judgement flash MATCHES FRAME FOR FRAME
  (twenty-six frames of decision_kool: the same sizes, places and rainbow
  colours) once the port stopped skipping the clip's frame 0 - the event
  is now re-based to the tick the first draw sees; the combo clip the
  same. The original's four misses with the same scripted presses are its
  own stalls (a 1.4 s frame at chart frame 109), not a judgement
  difference. Chart draw match 53.4%.
* **RANKING (name entry) - FIXED 2026-09-08** (ranking.c): the VRanking
  face draws ALL EIGHT slots every frame (m459bc0: the row's name is
  eight spaces before anything is typed, and the space is glyph 47, the
  placeholder art); the cursor chart ticks in state 3 only, i.e. after
  state 1's 26-frame fade (the wheel from entry frame 31, the cursor from
  57 on both sides now); the countdown's 60-tick counter runs from state
  3 too (the original still showed 40 at frame 100); the digits' word is
  f109b30 << 16 | << 8 | f109b30 with no alpha byte (the +9 ramp, then
  0xffffff); the intro runs its period (one frame past its count); and
  1p_name.str - the keys face's panel, whose cranking_cser the original
  never draws here - is not drawn on this face. Ranking draw match 59.9%
  -> 95.3%; the entry's first sixty frames match frame for frame. (The
  134 vs 191 frame lengths are the two sides' shutdown tails after the
  script's quit, not a difference in the screen.) With a typed name
(ranking5k: A, A, START at 540): the entry reads NO input before state 3
(the original ignored a START on its first frame and ran the whole
course; the port confirmed an empty name at once), and a scripted press
delivered down-and-up on one frame had its up taken for switch chatter
by the port's 8 ms debounce, leaving START down and the confirm at 540
without an edge - forced (scripted) edges now bypass the debounce.
Ranking 987 vs 986 frames, draw match 92.5%. The game-over screen draws
the credit plate the original has on every frame (32% -> 65%).
* **RESULT.** The original writes the mode name (5K ONLY) at the top
  right; the port writes "1st Stage" there a second time. The level reads 2
  on the original and 1 on the port. The grade plate is silver on the
  original and orange on the port. The original shows `1ST PLACE` under
  RANK; the port shows nothing. The original's result lasts 1782 frames
  and fades to black into the ranking; the port's is still up at 1917 and
  plays a mode plate over it. **FIXED 2026-09-08**, three of the four:
  the stage plate's cell 2 is `Result\ModeIcon\Icon_<mode>` (the running
  original draws it, whatever the reconstructed ctor seeds), the LV plate
  takes the song table's level, and the place is decided for every stage
  (only the WRITE stays behind --save). Replayed, both sides draw
  icon_5keymix, lv02 and place_1 at frame 300 of the result; the grade
  variant then differed only with the performance (rank_s4 for the port's
  110/110 against rank_s3 for the original's 108/110).

### RubyMix, the same stage

* **PLAY.** The original lays Ruby's field out differently from 5K's -
  `1p_panel` from x -1.5, `1p_left` at -8.5, `target_default` from 23.5 -
  and draws Ruby's own gauge: the `gaugebck`/`gaugebcm` plates at
  191.5..447.5 x 7.5..71.5 and the `gauge_#` percentage digits at 239.5,
  22.5. The port draws the 5K field and gauge in the 5K place (audit
  finding 6 extends from the effector panel to the whole field). (The score-digit offset reported here was the same pairing artefact as
  5K's - retracted.) **FIXED 2026-09-08** (ez2/pvi.c, scene/skin.c,
  play.c): the Ruby style's .pvi has TWO [GrooveLight] sections (1p_left
  at -8 with the pulsing 1pGrvLight, and 1p_right at 232 with no front)
  and the parser kept only the last - the original's m429400 appends
  each to a list; and a [RubyGauge] section the port did not read:
  RubyGauge.str (gaugebck under its gaugebcm mask) at its HotSpot and
  MaxItem 32x32 items from Coord 240,23, every item the same frame,
  cycleFrame with MaxFrame steps on the chart's beat (gauge_0 for half
  the beat, 1 and 2 a quarter each - measured), opaque 2/1. The play
  screen also carries the OTHER side's wait plate for a lone player in
  Ruby, Street and 7Street (ShowCredit's b10, showcreditsetup.cpp:60).
  Ruby chart draw match 47% -> 71%; the field now pairs plate for plate.
* **RESULT.** The original's mode icon (`icon_rubymix`, 499.5..627.5 x
  23.5..55.5) is the port's `tt_stage_0` plate; the `place_#` plate
  (1ST PLACE) is missing; the grade is `rank_s3` on the original (silver)
  where the port draws its own; the small digits sit 4.5 px left and 19 px
  high and the big ones 2 px right of the original's.

### 7K, 10K, 14K: the effector buttons are lanes

The chart's tracks 8 and 9 (EF1, EF2 - the panel's FX1/FX2) are 7K's sixth
and seventh lanes, and the 2P pair 12/13 the same for 14K; a script that
presses them scores KOOL 388 / MISS 13 on the original's SpaceMix and
clears the stage. The port ignores an effector event during play in
7StreetMix unless START is held (play.c, `is37 && !start_any`) and drops
EFFECT3/4 in SpaceMix (`is59`), keeping separate KEY6/KEY7 channels for
those lanes instead - so the same presses score KOOL 35 / MISS 27 there
and the stage fails. On a cabinet the FX buttons are the only way to play
those lanes. **FIXED 2026-09-08**: the effector channels map to the
descriptor's keys 6..9 and, in the 7-key and 14-key families with START
up, reach the lane switch instead of the gestures; and the session now
hands the play loop its mode (it read the absent --mode flag before, so
the family tests were never true in a session). Replayed: 7K KOOL 752 /
MISS 1 and 14K KOOL 401 / MISS 0 on the port, against the original's
731/20 and 389/12; both reach the result and the ranking.

10K's play draws a speed readout (`speedfont*` at 20.5,331.5 and 127.5,
59.5) and an `effect_off` plate (112.5,20.5) that the original's ClubMix
does not draw; the port's blue notes sit 2.5 px lower than the original's.
(Its score-digit line was the same pairing artefact as 5K's - retracted.)

### CV2MIX

The original runs CV2 on the ordinary main-game screen (0x48d2f4) and
leaves it at gauge death - 952 frames after the chart started here - for
the song select again (222 frames, no mode intro) and, after the third
failed stage, GAME OVER and the title. The port's CV2 stage never ended:
16000 frames at the cap, still on the chart - and judging KOOL 997 / COOL
41 / MISS 4 on the generated presses, which the original missed
entirely (its `chart` anchor fired 198 frames into the stage, not at the
note clock's zero: CV2 starts its song player somewhere else). The wheel
picked the same song on both sides (`cv2mix1p-11ambit-5o1`). CV2's
timing on the original is not yet scriptable; its screens are recorded.
**CORRECTED 2026-09-08**: the port's stage did not hang. The song's last
record is at 234.8 s (the port's own log), 14,000 frames of chart, and
the recording's 16,000-frame cap fell 219 s in; with its gauge alive the
port would have ended the stage at the song's end as it does elsewhere.
The original ended in 952 frames only because its presses missed
(the `chart` anchor fires 198 frames late in CV2) and its gauge died.
What remains open on CV2 is the oracle's anchor, not the port.
The CV2 SONG SELECT is its own screen with its own art (measured
2026-09-08): a vertical list of 256x32 song-name plates at x -6 (y 52,
130, 170, 209...), the 0-backpanel plates, a 64x64 time00 timer plate
at 565,-1, ef_mask and cv2disc_mask; the port drew it with the keys
select's layout (lv_ digits at y 211, time_ digits at 589,19).

**FIXED 2026-09-08, and the screen carried seven separate faults.**
Draw match 37% -> **97.1%** on the first visit (1038 frames against
1037), 32% -> 87% on the two after it, and the whole session now runs
the original's own screen sequence - three stages, GAME OVER and the
title - where the port used to reach one stage and a result.

1. **The wheel was in the wrong order.** The ctor @0x435390 seeds the
   page from a category only for the modes that have the genre strip
   (`if (f78 != 6 && != 7 && != 8 && != 9 && != 0xc)`,
   EZ2DECOMP/src/songselectctor.cpp:894), and the pager @0x4445c0 carries
   the same test - so CV2 never calls m435070 and its wheel IS the
   entry table, built from `stage.ini`'s ALLSONG (1..99). The port
   opened it on the ALL bank, whose own order is not 1..99: its first
   row was key "92" (11ambit) where the original's is key "1" (7top).
   CV2's "level" column is the song NUMBER, so the original's wheel
   reads 1, 2, 3... straight down the screen and the mistake is
   visible without a diff. Fixing the order also fixed the disc art,
   which is indexed by loop position, and the chart the stage plays.
2. **The disc and the effector readout were missing.** m439dc0
   @0x439dc0 ticks two charts of its own: `CV2Mix\Disc\tglevelicon.str`
   (three masks, the cursor song's `cv2disc_%02d` in cell 4, and the
   `o_disc_glow` halo) and
   `CV2Mix\modeselect\effector\effector.str` (four 47x47 dials at
   y 380, cells 5..8 from efbp / efnote / efSpeed / efR). The disc
   chart restarts on a cursor step and, once done, loops from frame 61
   over its PERIOD - measured against the original's own glow alpha,
   which holds pose 180 before jumping back.
3. **The countdown was the keys screen's.** CV2 paints 64x64 glyphs
   from `CV2Mix\ModeSelect\Time` at (566,0) and (526,0), mask under
   blend (9,6) then plate under (2,2), never the 32x32 pair at (590,20).
4. **The fade-in is 51 frames, not 9.** Its fade quad goes from alpha 1
   at +5 a frame; the keys screens do +30. Everything keyed on the
   fade moved with it: the countdown first ticks at frame 111 here and
   69 on a keys select, both exactly 60 after the fade ends.
5. **Input was read during the fade.** The original ignored white keys
   at frames 13, 29, 48 and 50 of its later selects and took the one at
   82/84; the port took the first and left the screen 80 frames early.
6. **The seat plates come from CV2's own tree** - 256-wide, at (0,448)
   and (384,448), not the shared 128-wide pair at (-12,445)/(506,445).
7. **The exit eyecatch was skipped.** The port ran it for every mode but
   CV2, which is 87 frames of the screen's length: one picture,
   `CV2Mix\eyecatch\<stripped name>.bmp` at 1024x512 under blend (2,1)
   with neither the stage mask nor the stage plate, 26 frames of fade
   at ten a tick and 60 of hold.

Also corrected while measuring it: the CV2 page's brightness is NOT
clamped at zero. `1155 - (int)d` bottoms out at -45 for the last panel
and m4324b0 @0x4324b0 ORs the value into itself rather than packing
four bytes, so the original's bottom row is 0xffffffd3 where the port's
clamp drew it invisible. The rail page's own comment had said the same
since it was written and its unit test still asserted a byte - it had
been failing on that.

Left on this screen: two draws of `effector_judgechange` that the
original makes at alpha 0 all through (invisible, and its meaning is
unread), and the fade itself, which the original draws as a textured
quad and the port as an untextured fill.

**AND THE CV2 PLAY FIELD HAD THE SAME SHAPE OF FAULT** (fixed the same
day; draw match 28.2% -> 82.4% on the play screen, 29.3% -> 47.4% on
the chart):

* **The in-game effector panel was the keys one.** A CV2 stage runs its
  lanes off a SUB-mode descriptor - "5keymix" and the rest - and the
  port passed that name to the panel loader, so it drew
  `normal_panel` and three speedfont readouts over a field the original
  gives `CV2Mix\InGameEffector\icon.str`: a 256x64 plate and three
  42x42 dials at y 28, cells 3/5/7 from bass, treble and
  `Effector_Speed_%02d`, with no number readout at all. Its origin is
  the panel style's, not the mode's, and the chart LOOPS where the keys
  ones play once (the ctor's own attach flag) - played once, its ten
  frames left the panel on screen for a sixth of a second.
* **[MaxCoolCombo] has its own FontTexture** and the port drew that
  readout in the score's. Every keys skin points both at one prefix, so
  it took CV2 - `cv\mc_` at 11x13 against a `cv\s_` score at 14x14 -
  to show it. It is a skin-wide fix, not a CV2 one.
* **The gauge-over overlay is per mix.** The effector ctor picks
  `CV2Mix\GaugeOver\GaugeOver.str` (or streetmix1st's for panel style
  7) where the port only ever loaded RubyMix's, so CV2's dying stage
  showed none of the ga_panel / out_txt / failed run the original paints
  over its last 260 frames.

Still open on the CV2 field: the note and measure-line positions (the
same sub-frame scroll limit the keys charts have), `1pgrooveg`'s three
pixels and its blend, and the groove light's pulse phase (0xfe against
0xfb).

### Three silent stages: when a stage ends

With no input at all the original played the FIRST stage to the end of
the song (8178 frames of chart, MISS 110, gauge 0) and then ran the mode
intro and the next song select; the SECOND stage it ended 1772 frames in,
at gauge death (MISS 21), straight into GAME OVER (237 frames) and the
title. The port ends the first stage at gauge death too (1706 frames),
and otherwise follows the same path - mode intro, select, a second stage
ended at 1740, GAME OVER 236 frames, title. So the rule the port lacked was
the first stage's protection: a stage-1 gauge death plays on; from stage
2 it ends the stage. The game-over screen itself compares to a mean pixel
difference of 1.0. **FIXED 2026-09-08** (play.c, the gauge-over ramp now
follows m420570's arms; PlayOpts carries the round): replayed, the port's
first stage runs all 8320 frames of its chart, then the mode intro and the
next select, and its second stage leaves at gauge death into GAME OVER and
the title - the original's sequence exactly.

### The course wheel (5K COURSE)

The original runs the course wheel on the song select's screen class and
draws a `tt_course_info_panel` (192.5..704.5 x 122.5..378.5, with its
mask), `tt_hud_line_g`, a `radiomask`ed course art plate (`15fex` at
48.5,-104), the course's song list in `srf_#` glyphs (78,000 glyph draws
over 738 frames) and an `eff_temp` plate; the course plate (`5d`) sits at
92.5,127 with alpha aa. The port's channel wheel draws the plate at
23.5,95.5 (69 px left, 31 px high) fully opaque and none of the rest:
10.7% of draws match, mean pixel difference 36. The port also runs an
`eyecatch` screen between the wheel and the stage that the original does
not have as a screen of its own. **FIXED 2026-09-08** (title.c, select.c):
the info panel chart lives in System\Channel_Info\common (the port looked
under SongSelect and drew none), the course plate rides info_u.str /
info_d.str with the channel's plate in cell 1 (info_d after an upward
move), the radio rank table is the song select's own drawRankTable(120,
89) - lent through select_rank_table_draw, with the RADIO origin (x - 41,
rows +27, the 128x512 radio_rank panel) the keys table does not have -
drawn at every brightness, the seat plates and credit plate draw, and
the disc array's cap of 64 hid the 5radio list's last courses (86). Draw
match 13% -> 93%; what is left is the parked effector layer at x 827.
The port's `eyecatch` screen is now the select's own tail (phase 7 loads
the channel's eyecatch and stage plates, phase 8 lifts the fade 10 a
tick from 1, phase 9 holds 60 ticks) and is named `clip` so the oracle
folds it into the select; the channel's fade-out is phase 7's 51 frames.
The wheel is 738 frames on both sides now, and it opens under the
Mode_Outro plate like the song select (the same clip, cells 4/5, drawn
above the fade); its pixel difference fell from 26.5 to 4.3.

### THE TWO-PLAYER KEY MAP, and the one-player note lane it uncovered

Reported by the owner 2026-09-09: "the two player mode loads the panels
but the keymap is completely messed up". Four separate faults, and the
worst of them was not in two-player code at all.

**1. Player two's lanes carried the wrong TRACKS.** The port mapped slot
1's track numbers back to first-bank ones by arithmetic (14-18 -> 3-7, 19
-> 10, 20 -> 11). Those numbers do not survive it. 5KeyMix's slot 1 reads
20,14-18,19 - the scratch lane's track is 20 and the pedal's 19 - so the
map put the pedal's track on the turntable and the turntable's on the
pedal; on 5-key both are empty, which is why the first two-player run
looked right, but on StreetMix and RubyMix both carry notes and they
swapped. 7StreetMix and RadioMix read 12,13,20,14-19 and came out a nine
lane permutation: player two's second key played player one's seventh.

The rule is LANE INDEX, not track number. Both slots list the same row -
scratch, five keys, pedal, then the extras - so lane k of slot 1 is lane
k of slot 0, and the binary does exactly that copy itself: the tail of
`EZ2DJMainGameDirector::m421190` @0x421190 walks slot 1's entries writing
slot 0's handle into each (`f380[0x77 + i*4] = f380[0x77 + i*4 - 0x71]`)
and keeps slot 1's own keys. Two measurements agree: the original's
two-player recording draws the same five note counts on both fields
(698/466/724/460/466, the right field 416 px over), and not one of the
1114 shipped 5-key charts puts a note on the second bank's tracks
(`tools/ez2lanes` over the whole library).

**2. AND EVERY NOTE IN A ONE-PLAYER STAGE WAS DRAWN IN LANE 0.** Chasing
the map turned this up, and it is the more serious of the two.
`g_lane_track` - which panel row a flat lane sits in - is filled ONLY by
the two-player setup, and nothing initialised it otherwise, so with one
player it was all zeros and every note took lane 0's texture, width,
height and enable flag. Measured in the last sweep's own recordings,
which had already recorded it: RubyMix's notes all drew at x 24 where the
original spreads them 24..192; StreetMix and 7K drew `note_bar_scratch_*`
on every lane where the original draws white and blue; and 5KeyMix, whose
lane 0 (the turntable) is disabled, drew NO NOTES AT ALL - silent3's
report says `only-original note_bar_white_# 3992` and `note_bar_blue_#
2251` with no port row facing them. The regression dates from the
two-player commit (`710e8ba`) and the report that caught it was sitting
in the run directory unread. One player is the identity map: lane i is
row i.

**3. A second player joining did not clear the SEAT SWAP.** A lone player
is moved onto 1P's channels whichever side they sit at (`ezInputSeat`).
With both seats taken there is nothing to move them onto - each panel
drives its own field - and leaving the swap on had the player at the left
panel playing the right-hand field. Cleared at both join sites.

**Measured after the fixes.** A new script presses BOTH banks through a
whole stage (`scripts/two5k_hits.osc`, from `gen_play.py --two`, which now
emits the second slot's button at the same lane index): the port's two
fields draw the original's five note counts twice over
(1896/1784/3688/2678/2228 against 1780/1684/3612/2628/2144, the right
field the same again), 110 KOOL and no misses at -0.4 ms, and the chart
compares at 57.8%. RubyMix one-player, re-recorded on the same build,
spreads its notes over the original's seven positions again
(554/2710/3112/2638/3032/1278/664 against 568/2940/3138/2930/3168/1358/682)
where every one of them had been at x 24, and its chart went 69.8% ->
72.0%.

Two things that run at under ~52 fps eat presses, and one of these runs
did: the first re-record came in at 49.7 fps and reported 17 misses that
the clean one does not have. Record the port half with `--pixels 0` when
only the draw list matters - it is the 4.6 GB pixel dump that slows both
the run and the compare.

**4. Three things drawn for one field only.** Player two's skin was fed
the FLAT `lane_down` array, so its press beams and pressed-key art
followed player one's hands and player two's own keys lit nothing; every
judgement plate and bomb was raised on player one's panel (`g_skin`
rather than the lane's own skin); and the combo readout and the hold
instalment plate read player one's score. ScratchMix had a fifth: one
strum latch and one lane sweep for the whole field, so each player's
scratch fired the other's held frets - m45d200 reads 0x0f/0x10 and
0x17/0x18 as two players and sweeps only its own side. And in a 7-key
duo, buttons 8/9 are player two's sixth and seventh keys, where with one
player they belong to nobody and are dropped.

**Still open on the two-player stage:** *(the result screen was: built the
same day, see "THE TWO-PLAYER RESULT IS THE BATTLE RESULT")*. Two other
findings from the same recordings, both
outside the key map: an unhit note draws `decision_fail` on the original
and `decision_miss` on the port (silent3's report: 3156 against 3086 at
the same frames), so the plate the game picks for grade 1 is FailTex while
the port's verified SCORING model calls grade 1 a MISS - the two need
reconciling before either is moved; and the original panned every sound of
a second player (`setPan(h, 0x7f)` in `PlayerSlot::beginStage` @0x4305a0),
which the port does not.

### A JOINED PLAYER DRIVES THE MENUS, AND TWO PLAYERS SPLIT THE KEYSOUNDS

Two more from the owner, 2026-09-09, both settled out of the decomp rather
than out of a recording.

**Every menu block in the original is written twice, once per bank**, and
each copy acts when the lone seated player is on that side OR when two are
seated:

    (a quoted block of the reconstruction is left out of this copy)

`ModeSelectDirector::update2` @0x44c860 has four such step blocks writing
the ONE cursor `f18`, so either turntable moves the mode wheel, and its
diff-style pick is gated on `findListA(0)` / `findListA(1)` with 2P's white
keys 0x12/0x14/0x16 confirming and their black 0x13/0x15 backing out.
`SongSelectDirector::input5KeyMix` @0x43ff00 steps the song wheel the same
way (2P's turntable is 0x17/0x18), and update2 @0x446540's `confirm:` falls
straight into `confirm_p2:` when `findListA(1)`. The option page is the one
thing that is genuinely per side - the OPTION button is 0x11 for 1P and
0x19 for 2P, which is the PEDAL, and each opens that player's own page.

The port answered to 1P's bank alone, so a joined player could watch. It
now aliases 2P's five keys and turntable onto 1P's while both seats are
taken (`menu_channel`, core.c) - one alias rather than a second copy of
every block - and leaves the pedal and START alone, 2P's own option page
being on their START + KEY3. `scripts/two5k_p2drive.osc` drives a whole
session from 2P's bank and reaches title > mode > select > play > chart;
before, nothing in either wheel read those channels at all. One bug fell
out of it: 2P's KEY3 was being consumed by the panel toggle even when the
panel was closed, which swallowed the middle of their three white keys.

**And two players pan the keysounds to their own side.**
`PlayerSlot::beginStage` @0x4305a0 (and its catch and GF twins) opens with

    (a quoted block of the reconstruction is left out of this copy)

Only with two seated, and per slot. The clock's slot 17 is
`KEZPlayer::setEntryPan` @0x40fb70, which does not set the pan: it sets the
entry's pan POSITION at +0x20, the bias that `setPan` @0x40f550 folds into
every later pan the notes carry. A bias of 0 collapses any note's pan to
hard left and 0x7f to hard right, so player one's lane sounds come out of
the left speaker and player two's out of the right, whatever the chart
wrote per note - and with one player the loop never runs, so the notes keep
their own pan. The port models `setPan` already (`ez2_ds_pan`, ez2/mixparam.c)
and was passing the neutral 64 everywhere; it now passes the player's bias
on lane voices, and still nothing on the backing track, which is in neither
player's TrackList.

**And one DELIBERATE DEVIATION, settled by the owner the same day.**
`entries[]` in the sound player is indexed by the chart TRACK, not by field,
and both players' lanes carry the same tracks - so on the real engine two
players share one voice per track and each hit retriggers the other's. The
owner listened: the original does cut voices that way in a two-player game,
and it is "not pleasant and pretty much a bug". The port therefore keeps a
voice per LANE, so the two sides sound independently, and reproduces only
the intent of the same code - each player's sounds on their own side.
Recorded in NEEDS-OWNER.md item L; do not "fix" it back.

### THE TWO-PLAYER RESULT IS THE BATTLE RESULT - built 2026-09-09

The last two-player gap: the result screen drew one player's panel and
compared at 20.2%. It is not the one-player screen with a second row - it
is a different screen, and the ctor @0x451f10 lists it in full:

    Battle\Battle_Panel.str          the panel (Battle_PanelR in the radio family)
    Battle\Battle_%dp.str            a readout per seated side
    Battle\SmlFnt_ / BigFnt_ / ntf_  its own digit families
    RSname\RSongDraw_b.str           the song plate, 12 px left and 8 up
    Result_Eff_B.str                 the option strip
    Battle\1p_Allcombo / 2p_Allcombo one stamp per side
    battle_result_1p / _2p / _draw    the WINNER banner
    BattleMessage.ssf                 its voice

The cell bases are the same table (`@0x495770`: seven four-digit rows from
1, the rate at 31, the score at 35, the rank at 42/43), so one filler
serves both screens - only the art and the positions differ. The PLACE
plate is one player's alone: drawResult @0x451b80 reaches m450b50 inside
`countListA() == 1`, and the original's two-player result draws none.

**AND IT IS TWO PHASES, NOT ONE.** update2 @0x451550 runs a one-player
result as 0 -> 1 -> 7; two players go 0 -> 1 -> 4 -> 7. Case 1 hands over
to case 4 at 0x258 (600 ticks, or a press past 158) and case 4 is the
WINNER BANNER: it fires BattleMessage when the clip reaches frame 0x19 and
leaves at 0x1e0 (480), or on a press past 0x3c. The winner comes from
m451200 @0x451200, comparing the two players' stage column - or -1 for a
draw. Measured on the original: the banner comes up at result frame 600 on
both sides now, its art runs 610..1095, and it ENDS rather than holding -
battle_rback1 over 600..1099 and then nothing, where the port's clamped
last frame had kept it on screen to the end.

**Two more things a two-player session does differently**, both from the
runners' own guard `if (countListA() < 2 && g_1b2ea34 == 0)`
(moderunner.cpp:892, :1023, :1517): there is NO ranking screen and NO name
entry after a battle stage - and therefore no score written - and the plate
between stages is the standalone DrawModeIntro (`else if (countListA() >= 2
&& g_elemCount <= 1) runModeIntro()`, 460 ticks, its own screen) rather
than the ranking director's own states 5/6 (420 ticks, drawn inside that
director, which is why it has no screen name). The original's session goes
result > modeintro > select and the port now does too.

Result 20.2% -> **99.0%**, on a script that stays for the whole screen
(`scripts/two5k_battle.osc`). What is left is three rows: the port's
screen-clear fill, which is charged against every screen; the original's
`fadeblack` quad, which the port draws untextured so it cannot pair; and
ONE frame of battle_rback1, where the original's last banner pose is 300 px
tall and the port's 290 - the clip player is one pose short at the very
end. The mode intro that follows sits at the 85.7% the one-player one does.

### THE ENDING, AND WHAT A THREE-STAGE SESSION FOUND ON THE WAY

The last screen the oracle had never seen. Reaching it needs a credit that
CLEARS all three stages - every runner's tail calls runEnding @0x415db0 on
`EZ2_END_STAGES_DONE` and a dead gauge goes to GAME OVER instead - so no
short script can get there. What makes it buildable is that the wheel opens
on the same first HOT song every stage (measured), so one press body serves
all three, re-synced on `screen chart`. `scripts/ending5k.osc`, 52,000
frames, both sides, at 59.8 fps. Two things it needs that no other run
does: `--max-frames 60000` (the 36,000 default cuts the third stage in
half) and a tail past the last stage's result.

**The ending itself: 75.5%**, 399 frames against 396, and its one real
defect is that the port drew NO CREDIT PLATE - the original draws
credits_mask + freeplay at (191,439) on all 396 frames. Fixed, and
re-recorded: **75.5% -> 87.5%**, the two rows gone. What is left there is
the clear animation running 85 frames on the port against 60 on the
original, and the last three seconds diverging with it.

**And the run found something no single-stage script could.** The name
entry is right on the FIRST stage (95.6%) and collapses on the second and
third (56.6%, 55.4%). The cursor says why: the original parks
`tt_rankcusor` at **x 148 on stage one and x 468 on stages two and three**,
where the port draws it at 148 every time - exactly 320 px, half the
screen. The name glyphs (`r_fon_#`) move 120 px with it. Not built here,
because the rule behind it is not established: what IS known is that the
ctor @0x457a90 loads TWO VRanking backdrops - `VrankingBG_1.str` (m_10f4)
and `VrankingBG_2.str` (m_1310, looped) - and the port loads only the
first, which is where anyone picking this up should start. The stage-1 and
stage-2+ layouts differing is consistent with two backdrops.

*(The results in this run land at 98.2 / 96.9 / 96.9%, against 77.4% for
the same screen in the sweep, and the charts at 70.0 / 71.8 / 71.7%
against 53.9% - the same screens, the same build. The difference is that
here the original and the port agreed on the tally and in the sweep they
did not. It is the sharpest demonstration yet that these percentages
measure judgement agreement first and drawing second.)*

### THE THREE RADIO MODES NOBODY HAD EVER RECORDED

RadioMix, 10RadioMix and 14RadioMix - the three of the four course families
the oracle had never seen (only the 5K course had been). Recorded both
sides 2026-09-10, `scripts/radio{7,10,14}k.osc`, silent runs that reach the
channel page and the first chart.

**All three are structurally correct.** The screen sequences match, the
channel page lands at 93.2% - the same as the 5K course's, so that page is
right across the family - and every chart's residual is the ordinary
sub-frame scroll: `+0,+4` on the beams and notes, counts matching within
1.2% (10K: 42241 note draws against 42241 and 26691 against 26374, with
`note_bar_pedal_#` pairing too). 10K's chart scores 25.1%, the lowest
number in the whole file, and it is the metric rather than the mode: a
13-lane field draws an enormous number of beams and each is four pixels
out. Nothing new was found in any of them.

**One general defect DID come out of it, in every keys mode at once.** The
port drew a MEASURE LINE through the whole READY count - 379 draws, one a
frame, the boundary at tick 0 sitting on the judgement line because the
chart clock has not started - where the original draws none. Confirmed on
5K, Ruby, 7K, the 5K course and RadioMix alike; EZ2Catch, which draws no
grid at all, is the one mode that did not show it. Fixed by gating the grid
on the count, and the row is gone from the re-recorded report.

**And one measured but NOT fixed.** During the count the original keeps its
speed readout parked at the origin with zero alpha - `speedfontm_#` and
`speedfontg_#` at [-1,-1-15,15] colour 00000000, 373 draws each - while the
port draws the digits at their final place, opaque, from the first frame.
Same shape as the measure line: the port shows during the count what the
original reveals after it. The panel's own chart is already on the
director's clock (that was the fix that took the READY screens from 39-65%
to 76-95%); this is its readout sub-chart, which is evidently a frame or
two behind it. Left for the next pass with the numbers above.

*(A third row, `1p_gauge` / `guage_1p` / `all_guage_1p` at 785 draws, is a
zero-alpha parked pose like the speed readout's and is invisible either
way - the same category as the select screen's hundred off-screen draws.)*

### TWO PLAYERS ON THE MODES WHERE THE KEY MAP ACTUALLY BROKE

The key-map fix was verified on 5KeyMix - the one mode where the old bug
was INVISIBLE, because its scratch and pedal tracks are empty. StreetMix,
RubyMix and 7StreetMix are where the tracks genuinely swapped or permuted,
and none had ever been recorded two-up. Three new scripts (`gen_play.py
--two` over `head<mode>2p.osc`), both sides, 2026-09-10.

**Ruby and Street pass, lane for lane.** Ruby's two fields draw the
original's seven note counts and the second field is the MIRROR of the
first - the original's left reads 566/2940/3282/2938/3274/1362/678 and its
right the same reversed, which the port reproduces to within 2%. Street's
seven lanes match the same way. Their battle results land at **98.1%** and
**99.1%**, and the chart at 61.4% and 48.1%.

*(A trap worth writing down: binning those x positions into 24-px buckets
manufactured a two-lane discrepancy on Street that does not exist. The
original draws each lane at TWO x values half a pixel apart - the white and
blue note textures differ in width - and a coarse bucket splits the pair
across a boundary. Read the exact x values.)*

**7StreetMix does not pass, and the cause is not isolated.** The port's
second player hits all 753 notes; the ORIGINAL's second player does not -
its right field draws 8128 frames of decision_fail against 5710 of
decision_kool, and its result gives that side rank F where the port gives
an all-combo. The first player is clean on both sides. Two candidates,
both in the HARNESS rather than in demonstrated port behaviour: the second
turntable (this file already records that generated turntable presses
"register on neither side") and cabinet buttons 8 and 9, which the
descriptor gives to player two's sixth and seventh lanes and which the
generator drives as fx3/fx4. Counting notes drawn past the judgement line
per lane does not separate them - both sides drop similar numbers on every
lane. Left open rather than called a pass: 7K two-up is UNVERIFIED, and
what would settle it is a script that presses only the five keys and the
pedal on the second bank.

### THE SWEEP AFTER THE NOTE-LANE FIX - seventeen runs, 2026-09-10

Every chart figure in the entry below was measured against a build that
drew one-player notes in lane 0 - or, in 5KeyMix, drew none at all - so
the whole column was stale. Re-recorded port-half-only against the kept
originals (no game launched), on one binary, after the note-lane, plate
and two-player work.

| run | chart | result | select | play | other |
|---|---|---|---|---|---|
| play5k_hits     | 53.9% | 77.4% | 53.0% | 89.6% | ranking 95.3% |
| playruby_hits   | **72.7%** | 80.0% | 54.6% | 94.6% | ranking 95.7% |
| playstreet_hits | 37.6% | 72.0% | 54.5% | 90.0% | |
| play7k_hits     | 37.8% | 74.8% | 55.0% | 90.4% | ranking 95.9% |
| play10k_hits    | 34.2% | 70.8% | 55.0% | 90.0% | ranking 95.9% |
| play14k_hits    | 36.7% | 76.1% | 55.0% | 75.7% | ranking 96.0% |
| playscratch_hits| 55.4% | - | 55.0% | 90.1% | modeintro 85.7% |
| playcatch_hits  | 89.5% | - | 54.5% | 85.6% | modeintro 85.7% |
| playcv2_hits    | 47.4 / 45.5 / 45.6% | - | **97.1 / 88.2 / 87.3%** | 82.4% | gameover 67.5% |
| cv27k           | 32.3% | - | 65.5% | 84.2% | |
| note5k          | - | - | 81.0% | 89.6% | |
| silent3         | 76.8 / 74.8% | - | 56.3% | 89.6% | gameover 64.7% |
| ranking5k       | 58.7% | 77.4% | 53.0% | 89.6% | ranking 92.9% |
| course5k        | 36.4% | - | **93.2%** | 83.6% | |
| two5k           | 73.5% | - | 56.3% | 89.1% | |
| two5k_hits      | 58.3% | 76.6% | 56.3% | 89.1% | |
| testmenu        | - | - | - | - | test 0.4% draw, **1.4% of pixels off** |

**Ruby is the one that moved: 69.8 -> 72.7%.** Nothing else did, and that
is worth understanding rather than filing as a disappointment. Before the
fix the port drew Street's and 7K's notes with lane 0's ART but at their
own x; Ruby drew them all at ONE x; 5-key drew none. Restoring them puts
every note on screen in the right lane - and they then miss their partner
by the same few pixels of sub-frame scroll that the rest of the chart
does, which the metric charges exactly as harshly as an absent draw. The
draw lists are right now; the number cannot show it. Read the static
screens, as this file has said since the 32-89% entry.

**Two rows in the residual tables looked like defects and are not.**
`score_#` and `combo_#` lead every chart's list (30,523 draws on
play5k_hits) at the SAME coordinates on both sides - only the digits
differ, because the original's stalls cost it notes the port does not
lose. `1p_gauge` is the same story a third time: the original's bar
breathes between y 66 and 90 where the port's sits at 53, which is not a
missing drain but four misses draining the original's gauge and the port's
perfect play never touching its own.

**AND CV2'S SCROLL IS OFF BY A MEASURABLE FACTOR** (the charts' 12-point
drop from the previous sweep is the same metric artefact as above - the
notes are all drawn now, all in the wrong place). Measured on the measure
lines, which move one clean step a frame: the original runs **3.0 px a
frame** for 950 frames of the first chart and **3.6** for 272 (a tempo
change), where the port runs a dead-constant **2.091** and never follows
the change. The port's own log says why it is constant - `scroll: 100% x
MeasureScale 1.60` on CV2 against `250% x 1.60` on 5KeyMix. The ratio
wanted is 1.435, which is neither the ladder's 1.5 nor anything the
current model can produce.

This is the speed model PARKED by the owner in NEEDS-OWNER.md item C:
CV2's rung lives in the in-game option panel, which is deliberately not
built, and ez2/speed.h says swapping the ladder alone "would drive the
right curve from the wrong variable". The measurement is recorded here so
that whoever unparks it has a number to hit: 2.091 -> 3.0 px a frame at
the default rung, and the tempo change followed.

### The sweep after the timing fix - sixteen runs, 2026-09-09

The screens that follow the TALLY moved, and nothing else did. The result
screen is the clearest, since its whole content is the numbers:

| run | result before | after | chart before | after |
|---|---|---|---|---|
| playruby_hits    | 76.1% | **88.6%** | 63.5% | 69.8% |
| play7k_hits      | 71.2% | **80.5%** | 35.4% | 36.9% |
| play14k_hits     | 68.5% | **79.4%** | 32.1% | 37.6% |
| play5k_hits      | 70.9% | **77.4%** | 54.6% | 54.4% |
| ranking5k        | 70.9% | **76.7%** | 55.3% | 55.3% |
| playstreet_hits  | 71.3% | 72.0%     | 36.2% | 38.1% |

CV2's three charts gained most of all - 47.5/45.4/47.9% -> **59.8/57.2/
53.8%** - because they are short, so the judgement art is a larger share
of every frame. Ruby's chart recovering 63.5 -> 69.8% is the confirmation
of the diagnosis two entries above: that drop WAS the divergence and not
a regression.

Everything else is unchanged inside the noise: the selects 53-55%, the
READY screens 86-90%, the mode intro 85.7%, the CV2 select 97.1%, catch's
chart 89.0%, the rankings 93-96%, the two-player chart 73.2%.

**Four of the sixteen recorded below 52 fps** (10K, catch, note5k,
ranking5k) and their tallies survived it this time, but that is luck
rather than safety - see the 200 ms note above.

### THE JUDGEMENT GAP WAS THE HARNESS - fixed 2026-09-09

On play5k_hits the original judged KOOL 106 / COOL 0 / MISS 4 while the
port judged KOOL 87 / COOL 23 / MISS 0 from the SAME scripted presses,
and every chart's score, combo and judgement art follows that. The port's
own instrumentation said why: **presses landed 17.2 ms from their notes
on average, early** (16.8 on Ruby), against a KOOL window of 22 ms. One
frame.

**The cause was one knob doing two jobs.** `ezOracleScreen("chart")` both
wrote the recording's mark - what the two recordings are PAIRED by - and
started the script's clock, which is the zero every generated press is
stamped from. The mark is deliberately raised one frame BEFORE the port's
song clock starts, because the original's recorder hooks the song's start
call while its audio clock only begins some 12 ms later, and without that
shift every note sat 3-5 px ahead of the original's in the comparison. So
the drawing was tuned by moving the mark, and that moved every press a
frame early with it.

Split in two: `ezOracleMark` writes the recording's S line only, raised
where it was, and `ezOracleScriptScreen` starts the script's clock at the
song's own zero a frame later. Measured after:

    presses landed -0.9 ms from their notes (was -17.2)
    KOOL 110  COOL 0  GOOD 0  MISS 0   (was 87 / 23 / 0 / 0)
    the RESULT screen 70.9% -> 77.4%

The port now hits every note where the original hits 106 of 110 - its own
four misses are its emulated I/O board's, not the port's. The chart's own
percentage does not move (54.1%), which is the point already made above:
its gap is the sub-frame scroll and the beams, not the judging.

**And a warning for anyone reading these numbers.** A slow recording
loses presses: the port drops an input event whose age exceeds 200 ms, and
a run at 51 fps lost twenty of them and turned them into misses. The same
script at 59 fps loses none. Check the fps line before believing a
judgement tally.

### TWO PLAYERS - built 2026-09-09, and the chart model was the surprise

Reported as "2P doesn't work, it only takes the first side that pressed
play" (the owner). The JOIN was never broken: the title seats both sides
correctly and always has. The play loop then refused the second player on
purpose and said so in its own log - two-player play needs a second FIELD
and the model had never been built.

**The original's own two-player field, recorded for the first time**
(`scripts/two5k.osc`, nothing had ever pressed the second START): two
whole fields drawn one after the other, 1P's `1p_*` art at x 18..190 and
2P's `2p_*` at 428..500, each with its own gauge, score row, combo,
target bar and measure grid, and `battle_obj` / `battle_counter` between
them at 260..290. Two panels, `STYLE_<mode>N_0.pvi` and `_1`, not one
drawn twice.

**AND BOTH PLAYERS PLAY THE SAME MUSIC.** This is the part that would
have been got wrong by reading the descriptors alone. Each mode's `.gds`
carries two slots and slot 1 looks like a second chart - 5KeyMix's slot 0
is tracks 10/3-7/11 and its slot 1 is 20/14-18/19 - so the obvious model
is "player two plays the second bank's tracks". It is wrong: the shipped
charts carry NOTHING on those tracks, and the original draws the same
number of notes on both fields (1407 each, measured). Slot 1 is a KEY MAP
- which of player two's buttons drives which of their lanes - and the
lane carries the FIRST player's track for the same ROLE. Built the other
way, player two's field is empty.

*(Corrected 2026-09-09: the two slots are NOT mirrored - both open on the
scratch, then the five keys, then the pedal, and the roles line up LANE
FOR LANE. The paragraph below said otherwise and the code matched it; see
"THE TWO-PLAYER KEY MAP" further down.)*

What that took: two skins rather than one, a lane's track index within
its OWN player's panel (a flat lane 7 is that player's track 0), an
anchor per field, a note object per field so the two are judged and
scored apart, and player two's presses resolved through slot 1. The
judging, the two scrolls, the two scores, the gauge failure rule, the
battle overlay, the result and the ranking were already written for it.

Measured: the two-player chart compares at 65.3% against the original,
its two fields carrying an equal share of the notes as the original's do,
and the one-player runs are unchanged (5K chart 54.6%, catch 87.5%).
**AND THE BATTLE METER IS TWO CLIPS**, which is why the port only had a
needle: it drew `battle_counter` and a hand-placed banner and none of the
dial. The original's six draws, in this order - `battle_OBJ.str` gives
the mask and plate at (259.5,205.5) 120x140 under blends 1/3 then 2/2 and
carries the WINNER plate in its third cell at (283,219) 73x13, latched
rather than redrawn; then the needle over it; then `battle_OBJ2.str` puts
battle_obj2 at (290,276) 59x61. All six now match, sizes and blends
included, and the chart went 65.3% -> 72.9%.

One measurement worth keeping: `draw_texture_rot`'s origin is NOT
`draw_texture`'s - it turns the quad about its centre, so the corner the
recorder logs is not the argument. Moving the needle to the (268,236) the
recording shows put it 2.5 px out; the (270,238) it already had is right.

### The final 2026-09-08 sweep - fifteen runs, after the last three fixes

The parked option layer, the key panel at its texture's size and the GF
overlay's four pixels, measured across every recording:

* **every keys SELECT gained two to three points** - 5K 50.8 -> 53.0,
  7K/10K/14K/scratch 52.8 -> 55.0, Street/catch 52.4 -> 54.5, Ruby 51.9
  -> 54.6, silent3 54.1 -> 56.3, and the between-stage selects 47.7 ->
  50.1/50.6 and 49.7 -> 52.1. That is the parked layer, which is
  invisible; the pixel figures on those screens did not move, as they
  should not have.
* **ScratchMix's chart 53.4 -> 55.9%**, which is the four pixels.
* **the CV2 7-key run 81.4 -> 84.2% on its READY screen and 31.1 -> 32.3%
  on its chart**, which is the key panel no longer squashed.
* the note-skin run held at 81.0% / 71.2%.

The rest of the table moves by one to three points in both directions
between runs and that is the noise floor, not a change: a READY screen
recorded 360 frames against 382 when the machine was busy, and every
chart carries the judgement divergence described above. Where a number
matters, read the pixel columns and the static screens.

**The state of the board.** Title 95%, ranking 96%, the CV2 select 97%,
the mode intro 86%, the course wheel 93%, the mode select pixel-identical
on the frame it samples, the test menu's input page 0.6% of pixels off.
The charts sit where the two effects above put them.

### THE ORIGINAL'S RECORDINGS HAVE NO BGA - a harness limit, not a defect

Measured 2026-09-08: on every chart the original draws nothing at all
behind the field. Its largest draw on a 5-key frame is the 155x372 lane
fill and the right half of the screen is black; the port plays the song's
`.spv` full screen. The song ships one, the cabinet plays it, and the
owner confirms the original is supposed to - the movie is ASF/WMV and
wants Windows Media through the launcher's Proton prefix, which is not
decoding it here.

**The port must not be changed to match this.** Matching would be a
fidelity regression. It is why every chart row prints `video` in the
pixel column rather than a number, and it costs one unmatched
full-screen quad a frame in the draw list. Until that prefix has a
decoder, the right half of a chart frame cannot be compared at all.

### Why the CHARTS split 32%-89%, and what that number measures

The chart screens run from 31.9% (ClubMix) to 89.5% (catch) and the
effector-panel fix barely moved them. Measured 2026-09-08, it is two
things and NEITHER is a drawing defect.

**One: the score is dominated by JUDGEMENT AGREEMENT, not by drawing.**
The control is exact. `play5k_hits` and `silent3` are the same mode, the
same song and the same 110 notes; one presses them and the other presses
nothing at all. Their charts score **55.3% and 76.6%**. Twenty-one points
of difference with an identical draw list, because a press that lands in
a different window changes the score, the combo and the judgement flash -
and those three SCALE with the combo count, so a differing combo also
moves and resizes them. On play5k_hits the original judged KOOL 106 /
MISS 4 against the port's KOOL 87 / COOL 23 / MISS 0: the port hits
everything, twenty-three of them a window late. That is an input-timing
question and it belongs to GAMEPLAY-AUDIT.md; this screen will follow it
without being touched.

**Two: everything that scrolls pairs only to a sub-frame**, which is the
metric limit already recorded, and it costs in proportion to how much of
the frame is scrolling. The beams are two-vertex lines and are countable:

| run | chart | draws/frame | beam lines/frame | lines |
|---|---|---|---|---|
| playcatch_hits   | 89.5% | 35.5 |  0.0 |  0% |
| silent3          | 76.6% | 25.5 |  4.1 | 16% |
| playruby_hits    | 63.5% | 38.0 |  4.5 | 12% |
| play5k_hits      | 55.3% | 29.0 |  3.9 | 13% |
| playscratch_hits | 53.4% | 38.9 | 12.4 | 32% |
| playcv2_hits     | 47.5% | 54.8 | 15.5 | 28% |
| play7k_hits      | 37.3% | 62.8 | 21.1 | 34% |
| playstreet_hits  | 36.9% | 46.1 | 12.7 | 28% |
| play14k_hits     | 34.4% | 47.6 |  8.7 | 18% |
| course5k         | 35.9% | 57.2 | 26.2 | 46% |
| play10k_hits     | 31.9% | 56.4 | 19.3 | 34% |

EZ2CATCH draws no beams at all and scores 89.5%; the busiest keys charts
are a third beams and score in the thirties. The two effects compound -
a busy chart is also one with more notes to judge differently.

**So a chart's percentage is not a fidelity figure and should not be read
as one.** The screens whose draw lists are static - title 95%, ranking
96%, mode intro 86%, the CV2 select 97% - are where this metric says
something. On a chart, only a texture the port does not draw AT ALL, or
draws in the wrong place by a whole element, is a finding; the rest is
the two effects above.

### The 2026-09-08 sweep, every run refreshed

Every port recording re-taken against the kept originals after the day's
fixes. The READY screen is the headline - it was the effector panel
running on the song's clock, and it was wrong in every mode:

| run | READY before | after | mode intro | chart before | after |
|---|---|---|---|---|---|
| play5k_hits      | 59.2% | 89.6% | - | 54.9% | 55.3% |
| play7k_hits      | 61.8% | 90.4% | - | 37.1% | 37.3% |
| play10k_hits     | 39.7% | 90.0% | - | 27.9% | 31.9% |
| play14k_hits     | 58.9% | 75.7% | - | 32.4% | 34.4% |
| playstreet_hits  | 60.7% | 90.0% | - | 33.1% | 36.9% |
| playscratch_hits | 58.8% | 83.7% | 66.6 -> 85.7% | 52.9% | 53.4% |
| playcatch_hits   | 61.1% | 85.5% | 66.6 -> 85.7% | 89.0% | 89.5% |
| playruby_hits    | 65.4% | 94.6% | - | 70.7% | 63.5% |
| course5k         | 55.3% | 83.6% | - | 31.1% | 35.9% |
| silent3          | 59.2% | 89.6% | 66.6 -> 85.7% | 73.8% | 76.6% |
| playcv2_hits     | 28.2% | 81.7% | - |  2.0% | 47.5% |

TWO OF THOSE NUMBERS ARE THE MEASUREMENT, NOT THE PORT, and both were
checked rather than assumed:

* **playruby_hits' chart fell 70.7% -> 63.5%.** Its effector panel now
  matches the original exactly (182 frames, 0..181, gone before the
  chart) and its score readout is drawn digit-for-digit at the same
  eleven positions. What differs is the score's VALUE: the two sides
  judge the scripted presses differently, the digits diverge, and the
  comparer pairs a mismatched glyph to the nearest same-texture draw and
  reports a spurious "+7, +0". The same row on play5k_hits reads the same
  way and was dismissed once before as a pairing artefact - correctly.
  This whole family follows the judgement, not the drawing.
* **playscratch_hits' READY screen recorded 145 frames against 382.** The
  port ran that one slowly - six recordings back to back - and dropped
  frames; the chart mark still fired at the right TIME, which is exactly
  what the latch is for. Before the latch it would have missed entirely
  and taken the whole run's pairing with it.

### Four the ORACLE COULD NOT HAVE FOUND (the owner, 2026-09-08)

Reported from playing, not from a recording, and worth writing down as a
statement about the harness as much as about the port.

1. **THE GHOST NOTE.** `[TargetBar]` carries ONE ENTRY PER NoteAniTexture
   variant - twelve on the keys styles - and they are not the same
   picture. Entries 0..6 are the flat `target_bar_` at (460,363) 140x6;
   7..11 are `target_circle_`, `target_disc_`, `target_star_`,
   `target_turtle_` and `target_gem_`, 32 tall at y 341 with their own x -
   the note's own shape sitting on the judgement line as the thing to hit.
   The port took `bars[0]` always, so every skin past the sixth drew a flat
   bar. **The recordings could not have caught it: no script had ever left
   note skin 0.** `scripts/note5k.osc` now steps the skin to 7 (CIRCLE) on
   the option panel before picking a song, and both sides draw
   `target_circle_3` at the same place - chart 70.9%, select 78.9%.
2. **CV2's effector row did nothing**, and that was this port's own note
   saying so: the four dials were stamped to the values the original shows
   on entry with a comment that there was no dial. inputCV2Mix @0x441fa0's
   tail is four counters, one per button - reverse (0..1), the speed dial
   (0..0x14, with the `11ambit` floor of 2 and the StreetMix1st four-stop
   hop 1->2, 3->6, 7->10), the note skin (0..1, skipped on sub-mode 8) and
   the BP readout (0..1) - and the readout's cells 5..8 show them. **No
   script had ever pressed an effector on the CV2 select.**
3. **CV2's background music restarted on every cursor step.** Its select
   plays a looping `ModeSelect.ssf` where the other modes play a per-song
   preview, and the port had put it in the PREVIEW's handle - which is
   stopped and freed on every step, because that is the preview's rule
   (`m_sndPreview->q5()` in the `moved` arm). They are two objects in the
   original and the step touches only the first. **The oracle records no
   audio at all and never could have seen this.**
4. **CV2's 7-key charts lost their two extra lanes.** The role of the
   effector row is decided by mode - in the 7-key family the buttons ARE
   keys six and seven - and the port asked the SESSION's mode, which on a
   CV2 stage is `CV2Mix`. So the test came out false and the two lanes'
   presses were eaten by the boost toggles instead of judged. It now asks
   the descriptor the LANES came from, which is the sub-mode, so the two
   cannot disagree again.

Also fixed in passing: `--note-style` was thrown away by any session that
went through the wheel, because the select hands its own counter back as
1P's note skin at stage start and that counter began at zero whatever the
flag said.

### The flavour screens' credit plate, and what the RESULT's gap really is

**The mode intro scored exactly 66.6% in every run that had one, and the
whole of it was one missing pair of draws.** The original carries the
credit overlay there - credits_mask + freeplay at (191,439) on all 460
frames - and so does the ranking's interlude, measured on ranking5k's
tail. The port drew neither. With three draws a frame on the original
against the port's one, 66.6% is arithmetic rather than a coincidence,
which is what made the figure identical across runs. Measured after:
catch's mode intro 66.6% -> 85.7%, and ranking5k's ranking - which the
interlude folds into - 92.5% -> 92.9%.

The plate is NOT universal on these screens and the flag is per screen:
the health warning compares pixel-identical with ONE draw and the select's
exit eyecatch has two, so neither carries it. The original gives every
screen its own ShowCredit, which is why this is a list and not a rule.

**The result screen's 67-80% is not a drawing defect at all.** Its diff is
15,525 small-font and 12,075 big-font glyphs, on both sides, at exactly
the same rectangles - the port's NUMBERS differ. So do the grade plate
(rank_s2 against rank_a), the place (1 against 2) and the all-combo
badge, all of which follow from them. On play5k_hits the original judged
KOOL 106 / COOL 0 / MISS 4 where the port judged KOOL 87 / COOL 23 /
MISS 0 from the same scripted presses. That is a judgement-window or
input-latency question and it belongs to GAMEPLAY-AUDIT.md, not here; the
result screen will follow it without being touched. The one thing on that
screen that is drawing is `tt_result_round`, one pixel left.

**And the mode select's 75% is invisible furniture, like the song
select's.** Its diff is three `tt_modeselect_notice` draws a frame (one of
them zero pixels wide, the other two parked at x 645 with alpha 0), the
mode plates the wheel keeps off-screen at x -449 and 575 at alpha 0, and
the original's fade quad against the port's fill. Frame 549 of that screen
compares **pixel-identical, 0.0% off**, and frame 0 is 0.4% off. Nothing
to do there; the score is the metric's floor and not a defect.

### The READY screen and the effector panel - FIXED 2026-09-08

Three faults, found on play10k_hits (its READY screen was the worst on
the board at 39.7%) and all three general.

1. **The effector panel ran on the SONG's clock, not the director's.**
   It is the director's own chart, ticked once a frame from construction,
   so on the original it pops up and slides away again BEFORE the READY
   count ends: measured, its 182 frames are the first 182 of the play
   screen and it never appears on the chart at all. The port advanced it
   by the song's ticks, which are zero until the music starts - so the
   panel sat frozen through the whole READY hold and then played out over
   the first 183 frames of the song, on screen for three seconds of chart
   the original has it gone for. Ticking it on the entry clock took the
   READY screen from 39.7% to 90.0% on 10K, 58.9% to 75.7% on 14K and
   59.2% to 89.6% on 5K.
2. **The speed readout carried the panel's origin.** The ctor @0x41dcc0
   gives RubyMix's pair BOTH charts (0,55), but hands modes 4 and 8 their
   -239 to chart0 ALONE (EZ2DECOMP/src/panels.cpp:898-910). The port moved both,
   putting ClubMix's three speed digits 239 pixels left of where they
   belong.
3. **The credit plate's row is per director, and two modes park it off
   the bottom.** Two different rules:
   * the keys director's m420d90 @0x420d90 places it at 735 for mode
     (a quoted block of the reconstruction is left out of this copy)
   * the catch and GF directors read theirs from the mode's own `.gds`
     `[ShowCredit] Coord1` (EZ2DECOMP/src/maingame.cpp:406 and :597) - 664 for
     EZ2CATCH, 435 for ScratchMix in the shipped tree.

   setPos adds five, which is where the plate's 440 comes from. Measured
   across the recordings: **740 on ClubMix and SpaceMix, 668 on catch,
   440 on the other seven.** The port drew 440 everywhere but catch.
   And the setting is module-level where the original gives every screen
   its own ShowCredit, so a stage that moves it has to put it back - it
   did not, and 10K's result and ranking inherited the field's 740 (the
   ranking fell from 95.9% to 88.5% until the restore was added).

### The keys song select, and what its 50% is made of

Measured 2026-09-08 on play5k_hits. The screen scores about 50% on the
draw match in every keys run, and that number is misleading: **more than
half of the original's own draw list there is entirely off the screen** -
100 of 193 draws on a typical frame. The parked option layer sits at
x 713..1339, the rank table at x 757..814, the difficulty panel at
y -356..-228. What the port is missing, per frame, is 20 draws and all
but two of them are invisible:

| missing on the port | where | visible? |
|---|---|---|
| the option layer: p_effectpop + mask, effector_cate/random/note/auto, style_mask/style_5keymix1/style_cover | x 713..1339 | no |
| six of the rank table's glyphs (69 against 75) | x 757..814 | no |
| the difficulty panel: level_sel_grad, level_top_font, four level plates | y -356..-228 | no |
| tt_usekey2_panel + mask, effector_judgechange + mask | on screen at alpha 0 | no |
| one o_levelcursor | (0,0), 16x16 | yes |
| one disc-mask on the focused entry | the carousel | yes |

**THE FOCUSED SONG'S DISC ART WAS NEVER LOADED - FIXED.** That last row
was the tell. `st.bigdisc_for` and `st.bigdisc_tier` say which cursor and
tier the loaded art belongs to, and the loader skips its work when they
already agree with the cursor; main.c memset the state to zero and seeded
several other caches to -1 but not these two, so with the cursor at zero
the FIRST song never loaded its disc at all. The port drew the 64-pixel
`discsmall` thumb blown up to 176 and took m431ae0's UNFOCUSED arm for
the focused entry - which is why it drew the base mask once instead of
twice and the ring three pixels larger instead of the same size. Only
moving the cursor fixed it, and a player who opens the wheel and presses
start sees the blurred thumb for the whole screen. Seeded to -1, the
draw list's structure now matches the original's exactly: six disc-masks
(two on the focus), five ring masks, the sizes 112/176/115/176 alike.

What remains on the carousel is about a pixel, and it is NOT a code path
- both sides now run the same one. The arc's two trig tables disagree
with plain single-precision trig, and not by a consistent angle:

    index 180   sine agrees to 0.00025, cosine is off by 0.00236
    index 80    cosine agrees,          sine is off by 0.00308

so the focused disc lands 1.18 px high (its y is the cosine term) and the
first unfocused one 1.11 px right (its x is the sine term), while their
other axis is exact. A table generated by repeated float32 rotation was
tested and is far too accurate to explain it, so the original's tables
are not a straightforward `cos(i*2*pi/1024)`; without their contents -
which the project's handling rules keep out of this tree - this is not
reproducible by picking a better formula. Parked at about one pixel.

### The operator test menu

TEST at the title, SERVICE twice, FX1: the original is inside INPUT TEST
(the button and turntable state page, 입력 테스트, FX1 shown held, the
128 encoder readouts), the port is still on the top list with the cursor
on LIGHTING TEST - one row further than two SERVICE presses should reach -
and FX1 opened nothing, though the port's own hint reads "Effect 1 Button
to Enter". The port paints its text as 5,000 fill rectangles a frame
(the pixel font); the original's page is eight quads. Note the original's
"2EZConfig V2.0" footer is the launcher's own version patch, not the
game's. **FIXED 2026-09-08** (testmenu.c): every page row is a cursor
stop (buildMenu adds rows 1..7 alike and nextRow skips only a disabled
row; the port had VIDEO TEST, SOUND TEST and BOOKKEEPING unselectable, so
two SERVICE presses overshot to LIGHTING TEST), and FX1 is the enter key
like TEST (SystemMenu::update2 handles states 1 and 6 in one arm).

**AND THE INPUT TEST PAGE ITSELF, FIXED 2026-09-08 (second pass).** The
port drew a two-column table of channel names and their key bindings
there; the original draws the CABINET, and the two screens shared 0.1% of
their pixels. TestInput's constructor @0x4754b0 IS the layout and it is
reconstructed byte-for-byte in EZ2DECOMP/src/testinput.cpp: twenty
`add(kind, x, y, lit, dim)` markers, `kind` the cabinet slot (ez2/lamps.h
has the map), the two colours one hue at full and half alpha - white for
the keys and STARTs, red for the effector row, blue for the two raised
keys of each side. drawItem @0x475a90 has three shapes, which is why the
count is twenty and only eighteen rectangles appear: slots 0x0f and 0x17
PRINT their turntable's raw encoder byte as three digits instead of
drawing a box, the two pedals draw 54x21, everything else 22x33. All
eighteen quads now match the original's exactly.
Two more came out of it: the encoder rests at **128**, not 0 - the port
seeded that value only when an analog device was bound, so an unbound
turntable read 000 where the cabinet reads 128 - and the port's own
`PORT SETTINGS` row is now off in faithful mode, leaving the cabinet's
eight rows and nothing else.
Measured: the page's mean pixel difference went 25.24 to **1.56** and the
share off by more than 16 went **99.9% to 0.6%**; over the whole screen,
17.89/61.0% to 3.40/1.4%.
What is left there is CAPTIONS ONLY, and it is not fixable: the original
was recorded with its Korean language setting, and its strings are the
binary's own .rdata - the decomp carries their addresses, not their
bytes, and copying them in is what the project's handling rules forbid.
The port draws the English captions the reconstruction does carry
("Input Test", "Effect 1 + 3  to Exit", "Version %d.%02d" at (460,440)).
The draw MATCH on this screen is not a usable signal either way: the
original's text never reaches Direct3D at all - its menu page issues zero
draws - while the port paints each glyph as a run of untextured quads.
Only the pixel figures mean anything here.
* **7K / STREET, from the 2026-09-08 batch - FIXED** (scene/skin.c): the
  lane guide lines sit OUTSIDE the lane (m462e00: the left at x -
  LineWidth, the right at x + w; 7K's 3-pixel lines were three pixels
  inside); the target bar draws at its TEXTURE'S size, not the .pvi Size
  (m42bce0 passes w = h = 0: 7K's style says 300 and the bar is 215,
  Street's 160 and it is 162), and the beam clamp takes the texture's
  height (f1850 = heightOf); the judgement bomb's row is the track's
  bottom plus the bar's sway plus HeightHotSpot (gamepanels.cpp:5733),
  not the judge row - 7K's flare_bar was 11 px high. What still keeps
  these charts near 35%: the port's chart runs 3-5 px (a sub-frame)
  ahead of the original's at the same recorded time, so every note and
  beam pairs by texture but not by pixel; the effector lanes' notes are
  variant _1 on the original and _0 on the port; and the score and
  combo digits differ in value. A Street rerun's play screen lasted 96
  frames instead of 380: a load stall at play entry ran the READY count's
  wall clock down with no presents - environmental, seen once.
* **THE NOTE TEXTURES CYCLE WITH THE BEAT - FIXED 2026-09-08**
  (scene/skin.c): Panel::m42b470 hands the note-run drawer `frame =
  cycleFrame(f28, f2c)` - the target bar's own counter - so every note
  shows variant 0 for a third of the beat and 1..4 a sixth each
  (measured: note_bar_blue_3 on 5K, note_bar_effect_1 on 7K). The port
  had pinned variant 0 after the old (frame/4)%count flicker; the six
  files are the animation after all, beat-locked. **THE SUB-FRAME LEAD**:
  faithful mode no longer draws the chart at the predicted present time
  (the port's latency trim), the oracle's chart mark is raised a frame
  before the port's zero (the original's song clock starts some 12 ms
  after the hooked start() call), and the comparer searches a small clock
  offset when pairing chart frames. What remains is the two recorders'
  frame-time jitter - up to half a frame, 3 px at 7 px a frame - so a
  scrolling note pairs by texture and lane but rarely by pixel; the chart
  draw match tops out near 55% on 5K by this metric while every static
  element pairs.

### StreetMix, replayed with the launcher's additions off

KOOL 792 / MISS 8 on the original, KOOL 798 / MISS 5 on the port, both to
the result. A 12-second freeze fifteen frames into this stage, seen once
with the launcher's instant keysound and late input sampling on (the
original's clock ran through it and its first 52 notes were missed), did
not recur with them off; the driver now records the game with both
disabled.

### EZ2CATCH

The original's catch field: `panel_left` at x -0.5 and `panel_right` at
535.5 (opaque, ONE/ZERO), the score digits top right at 549,90, the
catcher `bar####`/`barm####` at 93.5,366.5, the notes entering at y
-127.5. The port draws `panel_right` on the LEFT (-0.5) and no
`panel_left`, the score bottom left at 159.5,438.5 (the 5K place), the
bar 28 px right and 10.5 px low, and its notes enter at y -69.5, with the
panels alpha-blended. Key presses cannot play catch on either side (a
note is caught by moving the catcher), so its judgement is untested; the
original's catch director scores through a different sink (@0x472fc0) and
leaves no trace either. **FIXED 2026-09-08** (ez2/pvi.c, scene/skin.c,
play.c, from the 2026-09-08 catch recording): the catch styles spell the
GrooveLight keys BackCoord/BackSize/BackBitmap and the parser matched
names where the original reads values in order - so panel_left and
panel_right had no coordinates and panel_right drew at 0; the "score at
549,90" is the MaxCoolCombo readout (the style's own Coord 550,91), the
score is at 160,439 on both sides; the catcher chart sits at (field x +
paddle x - 10, target y - 10) (CatchPanel's update, gamepanels.cpp:4693)
where the port centred it on the paddle at the row (28 right, 10 low);
a catch fruit enters two sprite heights above the field (the drawer's y
is the fruit's bottom); the catch panel fills all thirteen lanes with
their bk colours (alpha 0) where the keys panel draws one overlay; its
key panel is alpha-blended; and the credit plate is parked at y 668, off
the screen, by the catch director. Verified against the recording in the
next batch: catch chart draw match 37% -> 89%. Then (same day): the
catch styles list MissStr before FailStr and CatchPanel::m4700f0 reads
the five strings positionally (kool, cool, good, FAIL, MISS), so a
dropped fruit - a MISS judge - shows the file's Fail.str plate; the
parser is positional for those two now. The catch judgement plate rides
the paddle (field x + paddle x - 280, gamepanels.cpp:4686); the fruit
keeps variant 0 (no beat cycle); the catcher chart's first frame is
bar0001; the disabled TargetBar draws nothing; a missed fruit keeps
falling to the field's bottom (the port hid it at the paddle), and a
note is dropped once its top edge passes the track's bottom, as the tap
drawer does.

### ScratchMix

The same family as 5K: a `speedfont*` readout the original does not draw,
notes entering 3.5 px lower, the field overlay on the half instead of the
integer, the frame alpha-blended instead of opaque. The turntable presses
the generator writes (`tt p1 4 N`) register on neither side, so the
mode's judgement is untested.
**FIXED 2026-09-08** (scene/skin.c, play.c): ScratchMix runs on the GF
panel family, whose key panel and target bar are alpha-blended 5/6
where Panel's are opaque and additive; the bar is its texture's 150
(the style says 160); a lone player gets the other side's wait plate
(the GF director's countListC() < 2). Scratch chart draw match 43% ->
53%. Still open there: the field overlay is 4 px narrower on the
original (ff0 - 4) than the port's track union, and the notes sit a
pixel or two off in the recorders' jitter.

### After the result: the ranking screen

After a cleared 5K stage the original leaves the result on its own after
1782 frames and runs the RANKING screen (0x48d3f0, 987 frames here: the
top five, then the name entry that key 1, key 3 and START drove) before
the next song select. The port went from its result straight to the next
song select - its ranking and name-entry screens never ran between stages
- and its result stayed up 2147 frames, until the scripted START. **FIXED
2026-09-08** with the place decision above: the port now runs result,
name entry (the original's ranking screen's keys-mode face, 447 frames
against the original's 987 - its look is a separate matter, 98% of pixels
differ) and the next select, 110 KOOL. (The
"~15 ms late" the port's presses showed under the oracle was the
recorder's own stamp - a press delivered after frame f's present is what
frame f+1 samples, on the original too - and with the stamp corrected the
port's presses land at 0 ms: KOOL 110 / MISS 0 on this stage.)

### The sweep, in one table (tools/oracle/summarize.py, 2026-09-08)

Every run: what each side reached, what each judged. Recordings under
`/path/to/ez2oracle/<run>/`, report in `report/report.md`.

| run | original screens | port screens | orig judged | port judged |
|---|---|---|---|---|
| play5k_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > result | stage 1: KOOL 106  COOL 0  GOOD 0  FAIL 0  MISS 4  max combo 58  score 31800  gauge 100.0  (110 events) | (+11.5 ms) KOOL 100 COOL 6 GOOD 0 MISS 4 |
| playruby_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > result | stage 1: KOOL 131  COOL 0  GOOD 0  FAIL 0  MISS 2  max combo 97  score 39300  gauge 97.2  (133 events) | (+11.1 ms) KOOL 129 COOL 0 GOOD 1 MISS 3 |
| playstreet_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > result | stage 1: KOOL 792  COOL 2  GOOD 0  FAIL 2  MISS 8  max combo 363  score 237900  gauge 100.0  (804 events) | (+8.7 ms) KOOL 798 COOL 0 GOOD 0 MISS 5 |
| play7k_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title | stage 1: KOOL 731  COOL 2  GOOD 0  FAIL 0  MISS 20  max combo 376  score 219600  gauge 74.4  (753 events) | (-13.8 ms) KOOL 61 COOL 10 GOOD 0 MISS 28 (+33.2 ms) KOOL 0 COOL 1 GOOD 0 MISS 33 |
| play10k_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > result | stage 1: KOOL 947  COOL 0  GOOD 3  FAIL 3  MISS 12  max combo 348  score 284223  gauge 100.0  (965 events) | (-16.6 ms) KOOL 833 COOL 131 GOOD 0 MISS 0 |
| play14k_hits | warning > title > mode > select > play > chart > result > ranking | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title | stage 1: KOOL 389  COOL 0  GOOD 0  FAIL 0  MISS 12  max combo 205  score 116700  gauge 91.0  (401 events) | (-8.3 ms) KOOL 7 COOL 1 GOOD 0 MISS 31 (+130.3 ms) KOOL 0 COOL 0 GOOD 1 MISS 29 |
| playcatch_hits | warning > title > mode > select > play > chart > modeintro > select | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title |  | KOOL 0 COOL 0 GOOD 0 MISS 27 KOOL 0 COOL 0 GOOD 0 MISS 27 |
| playscratch_hits | warning > title > mode > select > play > chart > modeintro > select | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title |  | KOOL 0 COOL 0 GOOD 0 MISS 34 KOOL 0 COOL 0 GOOD 0 MISS 34 |
| playcv2_hits | warning > title > mode > select > play > chart > select > play > chart > select > play > chart > gameover > title | warning > title > mode > select > play > chart |  | (+6.0 ms) KOOL 997 COOL 41 GOOD 3 MISS 4 |
| ranking5k | warning > title > mode > select > play > chart > result > ranking > select | warning > title > mode > select > play > chart > result > select | stage 1: KOOL 108  COOL 0  GOOD 0  FAIL 0  MISS 2  max combo 42  score 32400  gauge 100.0  (110 events) | (-17.2 ms) KOOL 87 COOL 23 GOOD 0 MISS 0 |
| silent3 | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title | warning > title > mode > select > play > chart > modeintro > select > play > chart > gameover > title | stage 1: KOOL 0  COOL 0  GOOD 0  FAIL 0  MISS 110  max combo 0  score 0  gauge 0.0  (131 events); stage 2: KOOL 0  COOL 0  GOOD 0  FAIL 0  MISS 21  max combo 0  score 0  gauge 0.0  (131 events) | KOOL 0 COOL 0 GOOD 0 MISS 23 KOOL 0 COOL 0 GOOD 0 MISS 23 |
| course5k | warning > title > mode > select > play > chart | warning > title > mode > channel > eyecatch > play > chart > modeintro > eyecatch > play > chart > gameover > title | stage 1: KOOL 0  COOL 0  GOOD 0  FAIL 0  MISS 299  max combo 0  score 0  gauge 0.0  (299 events) | KOOL 0 COOL 0 GOOD 0 MISS 69 KOOL 0 COOL 0 GOOD 0 MISS 49 |
| testmenu | warning > title > test | warning > title > test |  |  |

| run | screen | orig frames | port frames | draw match | pixel diff | off >16 |
|---|---|---|---|---|---|---|
| play5k_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| play5k_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| play5k_hits | mode | 550 | 194 | 60.5% | 3.14 | 7.3% |
| play5k_hits | select | 1158 | 1157 | 27.4% | 1.75 | 1.1% |
| play5k_hits | play | 382 | 380 | 28.8% | video | - |
| play5k_hits | chart | 7894 | 8243 | 4.5% | video | - |
| play5k_hits | result | 1782 | 1917 | 80.3% | 100.15 | 96.8% |
| playruby_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| playruby_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| playruby_hits | mode | 640 | 284 | 61.8% | 3.14 | 7.2% |
| playruby_hits | select | 1158 | 1157 | 26.0% | 1.75 | 1.1% |
| playruby_hits | play | 382 | 351 | 30.3% | video | - |
| playruby_hits | chart | 8173 | 8246 | 3.2% | video | - |
| playruby_hits | result | 1736 | 1917 | 71.9% | 78.78 | 91.3% |
| playstreet_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| playstreet_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| playstreet_hits | mode | 730 | 374 | 62.5% | 3.14 (outside the video) | 7.2% |
| playstreet_hits | select | 1158 | 1157 | 26.7% | 11.43 (outside the video) | 19.5% |
| playstreet_hits | play | 382 | 380 | 27.5% | video | - |
| playstreet_hits | chart | 8067 | 8225 | 1.0% | video | - |
| playstreet_hits | result | 1782 | 2018 | 78.0% | 85.67 (outside the video) | 91.5% |
| play7k_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| play7k_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| play7k_hits | mode | 800 | 444 | 68.0% | 3.25 (outside the video) | 7.5% |
| play7k_hits | select | 1158 | 1157 | 27.4% | 11.46 (outside the video) | 19.5% |
| play7k_hits | play | 382 | 380 | 27.8% | video | - |
| play7k_hits | chart | 7997 | 1394 | 1.8% | video | - |
| play10k_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| play10k_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| play10k_hits | mode | 890 | 534 | 68.7% | 3.24 (outside the video) | 7.4% |
| play10k_hits | select | 1158 | 1157 | 27.4% | 11.46 (outside the video) | 19.5% |
| play10k_hits | play | 382 | 370 | 8.2% | video | - |
| play10k_hits | chart | 8170 | 8274 | 1.7% | video | - |
| play10k_hits | result | 1782 | 2018 | 65.7% | 99.52 (outside the video) | 96.6% |
| play14k_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| play14k_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| play14k_hits | mode | 980 | 624 | 69.3% | 3.24 (outside the video) | 7.4% |
| play14k_hits | select | 1158 | 1157 | 27.4% | 11.45 (outside the video) | 19.5% |
| play14k_hits | play | 382 | 309 | 30.3% | video | - |
| play14k_hits | chart | 7976 | 380 | 0.8% | video | - |
| playcatch_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| playcatch_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| playcatch_hits | mode | 1030 | 674 | 69.8% | 3.15 (outside the video) | 7.3% |
| playcatch_hits | select | 1158 | 1157 | 26.7% | 11.46 (outside the video) | 19.5% |
| playcatch_hits | play | 382 | 380 | 3.5% | video | - |
| playcatch_hits | chart | 8226 | 1255 | 2.8% | video | - |
| playcatch_hits | modeintro | 460 | 460 | 66.6% | 0.77 | 1.6% |
| playcatch_hits | select | 1513 | 794 | 23.8% | 20.51 (outside the video) | 30.6% |
| playscratch_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| playscratch_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| playscratch_hits | mode | 1120 | 764 | 70.2% | 3.15 (outside the video) | 7.3% |
| playscratch_hits | select | 1158 | 1157 | 26.7% | 11.46 (outside the video) | 19.5% |
| playscratch_hits | play | 382 | 380 | 30.7% | video | - |
| playscratch_hits | chart | 8191 | 708 | 6.2% | video | - |
| playscratch_hits | modeintro | 460 | 460 | 66.6% | 0.77 | 1.7% |
| playscratch_hits | select | 1526 | 194 | 16.0% | 35.96 (outside the video) | 50.9% |
| playcv2_hits | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| playcv2_hits | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| playcv2_hits | mode | 970 | 959 | 68.7% | 8.37 (outside the video) | 21.7% |
| playcv2_hits | select | 1038 | 951 | 37.2% | 33.52 | 35.7% |
| playcv2_hits | play | 198 | 189 | 4.2% | video | - |
| playcv2_hits | chart | 952 | 12941 | 2.0% | video | - |
| ranking5k | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| ranking5k | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| ranking5k | mode | 550 | 194 | 60.5% | 3.14 (outside the video) | 7.3% |
| ranking5k | select | 1158 | 1157 | 27.4% | 11.44 (outside the video) | 19.5% |
| ranking5k | play | 382 | 380 | 28.8% | video | - |
| ranking5k | chart | 8173 | 8239 | 5.0% | video | - |
| ranking5k | result | 1782 | 2147 | 67.8% | 96.80 (outside the video) | 91.7% |
| ranking5k | select | 513 | 2923 | 28.5% | 12.39 (outside the video) | 20.2% |
| silent3 | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| silent3 | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| silent3 | mode | 550 | 194 | 60.5% | 3.14 (outside the video) | 7.3% |
| silent3 | select | 1158 | 1157 | 28.2% | 11.43 (outside the video) | 19.5% |
| silent3 | play | 382 | 380 | 28.8% | video | - |
| silent3 | chart | 8178 | 1706 | 4.0% | video | - |
| silent3 | modeintro | 460 | 460 | 66.6% | 0.77 | 1.6% |
| silent3 | select | 858 | 857 | 28.4% | 12.69 (outside the video) | 20.1% |
| silent3 | play | 382 | 370 | 29.2% | video | - |
| silent3 | chart | 1772 | 1740 | 4.1% | video | - |
| silent3 | gameover | 237 | 236 | 31.9% | 1.01 | 1.8% |
| silent3 | title | 1061 | 7940 | 82.5% | 9.41 | 16.2% |
| course5k | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| course5k | title | 361 | 360 | 92.7% | 3.30 | 6.6% |
| course5k | mode | 870 | 514 | 68.2% | 3.03 (outside the video) | 6.9% |
| course5k | select | 738 | 4809 | 10.7% | 35.68 | 55.3% |
| course5k | play | 382 | 370 | 25.6% | 3.47 | 5.2% |
| course5k | chart | 812 | 274 | 5.5% | 7.26 | 8.8% |
| testmenu | warning | 601 | 600 | 50.0% | 0.00 | 0.0% |
| testmenu | title | 121 | 120 | 95.0% | 8.33 | 15.8% |
| testmenu | test | 900 | 900 | 0.0% | 7.91 | 5.1% |
