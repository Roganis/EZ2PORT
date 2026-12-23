# Project review - 2026-12-22

Seven areas reviewed side by side, plus the test suite in a release build and
an ASan+UBSan build. No code was changed. Tree reviewed: 5a86121 plus the
uncommitted DATA -> DATA2 path edits.

- **PROVED** - reproduced by running code. Often a harness on the port's own
  objects, not always the whole game.
- **READ** - from the code only; confirm before fixing.
- **[x]** - the cause was also checked in the code by a second reader.

Nothing ran on Windows or on the cabinet. Line numbers are from this tree.

## 0. Status, 2026-12-22 (after the owner's answer)

Theming is not being pursued and the card reader is another project: section
7 (ez2edit), the theme items in 4 and 6, and `../cardreader` are closed.

FIXED, each with a test: section 1 items 2-8; the bmson tier and movie items
of 4 (C and Python); from 6 the bm3 first-scene hitch, the .scr lookups and
movie disk reads; from 7 the `g_ntheme_arg` use-after-free and
`bmson2ez.py --force`; from 8 the ignored exit codes. No other item is.

Item 1, the backup, waits for the owner's choice of a place.

## 1. Do first

| # | What | Sure | Fix |
|---|---|---|---|
| 1 | No git remote (nor for ../cardreader): no other copy of the 668 commits was found. | PROVED [x] | Private remote, or `git bundle` to another disk |
| 2 | A fresh Windows configure fails: `thirdparty/ffmpeg-win/lib/pkgconfig/*.pc` still say /DATA/, and fetch-ffmpeg.sh's `SIG` omits `$PREFIX`, so it reports "already built". With the prefix corrected the whole target builds, 0 warnings. | PROVED [x] | sed the 5 files; add `$PREFIX` to SIG |
| 3 | Saves truncate the live file: ranking.c ~251, portcfg.c ~303, keyconf.c ~423, lampcfg.c ~329. A failed write leaves 0 bytes; the last three still report success. loudscan.c:55 removes before renaming on Windows. | PROVED [x] | One helper: temp, flush, sync, replace. ~80 lines |
| 4 | A ranking file of the wrong size blocks that chart's scores for good, silently (ranking.c ~332; main.c ~2094 ignores the result). | PROVED [x] | Set aside as .bad, start afresh, log |
| 5 | Wrong-key FAIL rule compares a panel row with chart tracks (play.c:4219). 5KeyMix: stray keys 1-2 are always free; a double press on keys 3-5 can FAIL. 2P appears to have no rule (READ). NEEDS-OWNER O says fixed. | PROVED 1P [x] | Use `lanes[lane]`, slot 0's links for 2P; a play-level test |
| 6 | Free play: START is dead after the TEST menu until SERVICE (credit.c:94, title.c:1067). | PROVED [x] | Re-seed `have` on leaving when `need == 0` |
| 7 | Coins and SERVICE are lost on song select (PROVED) and, by reading, in play and most other screens: credit_pump has 4 call sites. | PROVED [x] | Pump in menu_events and the play loop |
| 8 | GAME OPTION maps prices 1/4/5 only, and EXIT always commits: CreditCoins 2 became 0. | PROVED [x] | Write changed rows only |

## 2. Gameplay

- Releasing SCRATCH/KEY2/KEY4 while START is held leaves the key down
  (play.c:3907): a hold kept paying, 34 KOOL / 0 FAIL against 5 / 29. PROVED [x]
- The radio gauge is carried for P1 only (main.c:1914, play.c:3373). READ
- Presses are judged with the tick size at the note, so a tempo change between
  press and note misgrades (play.c:3028): 10,088 of 10.9M notes, 823 of 12,359
  charts, at some offset within 40 ms. PROVED offline
- Speed readout wrong at the start of radio stages: play.c:2489 reads `ini`
  before it is parsed at 2545. PROVED [x]
- 2P's FADER and PANEL rows do nothing (select.c:3728-3739; the BGA row works
  since 2026-12-23). READ
- g_bga_hits / g_bga_notice survive a stage (play.c:446, 608). READ
- Equal-time events sort in arbitrary order (play.c:3089). READ
- Notes past 32768 and scroll points past 4096 are dropped silently. READ
- 512 KB array on the stack (play.c:4856); Windows not tested. READ
- keysound_pick, the release scan, ez2_judge_stray and the draw loop still
  start at note 0 (PERF-REVIEW S2 is only part done). READ
- Early returns in play_chart leak the chart and skin. READ

## 3. Audio, input, lamps, GL

- After ezAudioRecover the clock can stand still for as long as the device was
  gone: `continuous` assumes a new count starts at zero, and the shared path's
  does not (ezaudio.c:892, 925). PERF-REVIEW P11. PROVED at clock level [x]
- A device lost in a menu is not noticed at the next stage (ezaudio.c:927). PROVED
- Quitting while the coin sound plays: credit_plate_free runs after
  ezAudioShutdown and indexes a freed list (main.c:2191). PROVED in a harness [x]
- `vtt` and velocity axes move per loop pass: 180 units/s at 60 passes, 2550
  at 850 (ezpad.c:726). PROVED [x]
- Mouse turntable truncates per event; nothing below sensitivity 5 for 1-pixel
  moves (ezpad.c:707). PROVED [x]
- Two identical boards: replugging the first makes two `X#1` (ezpad.c:98). PROVED
- After 24.9 days up, one touch fires both scratch directions (ezpad.c:441). PROVED
- The first lamp flush writes zeros to unbound HID devices (ezlight.c:293). PROVED, mocked
- Any pad plugged in reopens the lamp layer on the game thread (lights.c:262). READ
- ezTextureFree leaves the texture bound in g_stage_tex; latent. PROVED at API level
- ez2rank.py loses the session when it is killed; save after each stage. PROVED
- **Needs Windows, READ only:** WASAPI exclusive asks for buffer minus padding
  (ezwasapi.c:319); ASIO probes the position before start, so its hardware
  clock may never be used (ezasio.c:547); non-ASCII paths (fopen is ANSI, SDL
  is UTF-8 - an activeCodePage manifest may settle it).

## 4. Songs, themes, parsers

- Importing a bmson from a folder already named as its key copies its movie
  onto itself: 0 bytes (bmson.c:1329, 1033). PROVED [x]
- Difficulties not named HD/SHD/EX all become NM and overwrite each other, in
  bmson.c:1166 and tools/bmson2ez.py:1030. PROVED
- A theme's .pvi `Format` goes to snprintf unchecked (pvi.c:160,
  skin.c:1654). PROVED [x]
- A bad .ttf crashes stb_truetype (ttf.c:295). PROVED
- A bm3 jump near 2^32 passes the bounds check (bm3.c:1125, 1133). PROVED [x]
- `Scenes =` is cut at 511 bytes; the longest installed is 497
  (usersongs.c:168). PROVED [x]
- Folder names: no ASCII letters means no import; the same first 15 letters
  means one overwrites the other; over 127 bytes is skipped. PROVED
- A UTF-8 BOM hides a song.ini and resets a chart ini's level. PROVED
- WAV chunk length 0xFFFFFFF8 loops for ever (bmson.c:310). PROVED
- Titles are written unescaped: `Steins;Gate` comes back `Steins`. PROVED
- Failed imports are retried on every merge. PROVED
- DDS writer rounds mips up, reader rounds down (dds.c:210, 292). PROVED
- Chart v4-6 over-read; bar lines without a cap (chart.c:142, 453). PROVED
- keysound_index is quadratic: 6.5 s at 20,000 slices. PROVED
- A theme's text size has no limit (textspec.c parse_line). PROVED

## 5. Menus and settings

- Select never leaves an empty category once the countdown ends; an abandoned
  cabinet stays there (select.c ~3480). PROVED
- Saving settings drops unknown keys and comments; no single-instance guard. PROVED / READ
- An unknown `--option` is taken for a chart and the game exits (main.c:396). PROVED
- Values holding `;` do not survive settings.ini. PROVED
- A failed read of categories.ini overwrites it (usercats.c ~133). READ
- `rc` is uninitialised (main.c:236); signed shifts (select.c:1983). READ / PROVED
- Wanted: a warning when one key is bound to two channels.

## 6. Performance, measured

| What | Now | With the fix |
|---|---|---|
| First bm3 scene builds straddling cells on first draw (bm3bga.c:236) | one 8-24 ms frame, 6 of 6 songs | 0.2-0.8 ms; 1 line |
| .scr preload repeats name lookups (bga.c:420) | 5fellhound3 425-453 ms | 81-90 ms; ~25 lines |
| Later bm3 changes read INDEX.IDX on the game thread (bga.c:1369) | cold: 11 of 13 changes 8-29 ms | not prototyped; 30-60 lines |
| Cold stage load, HDD (play.c:2560) | 0.3-1.5 s | read-ahead once a song is decided; ~60 lines |
| Movies read from disk on the game thread (video.c:248) | fine when idle; one 1.2 s freeze on a busy disk | read into memory; ~40 lines |
| Themed select re-sends category pictures (scenehost.c:1036) | ~1270 redundant sends in 41 moves (stub library) | evict one slot, not all; ~10 lines |

Also: a movie that changes size mid-stream reads out of bounds (video.c:191,
PROVED); one unreadable bm3 scene blocks all later ones (bga.c:1369, PROVED);
image.c:69 passes 1-element arrays to sws_scale (PROVED); the title loads its
flipbook in its first seconds; scene_reload still stats during play; two latent
faults in clip_store; ruby_back misses load_all; movies show up to a frame early.

## 7. ez2edit and tools

- A failed save has already rotated the backups; repeated failures empty the
  clip and all three (core/io.c:29, 78). PROVED [x]
- Importing a theme with "replace" follows symlinks out of the theme, and
  installs truncated files (core/themes.c:118, 841). PROVED [x]
- Live preview use-after-free: `g_ntheme_arg` is never reset, so each restart
  keeps the last session's freed strings (ez2play/main.c:18, 266; ui/live.cpp:127).
  ASan: step7, step7b, step5scene. PROVED [x]
- A failed movie import destroys the current movie (core/assets.c:1204). PROVED
- A picture dropped on a scene tab goes to the current directory. PROVED
- "Replace" writes .abm but an existing .dds wins. PROVED
- Unsaved plate and card work is lost without a prompt. READ
- `bmson2ez.py --force` deletes before converting; bm3import.py deletes the
  whole `--stage` folder. PROVED
- mkrecs.sh replaces the shipped recordings with an empty zip when runs
  fail; an interrupted hdshrink.py leaves a cut .dds for good. PROVED
- Paths over 127 characters cut in screens.c; zip names over 1023 bytes read
  out of bounds (zip.c:458). PROVED
- Drafts are keyed by game path, not theme. READ
- Unquoted paths: bm3videos.py:144, ez2edit.sh:34. batch.sh:18 ignores
  EZ2_GAME_DIR. One-click Remove in the Themes panel. READ

## 8. Tests, build, release, docs

Suite, 118 tests with the game data: release 116 passed, 1 skipped
(bm3_render), 1 failed - `ez2edit_step4`, which passed 3 of 3 alone (its
double click probably depends on real time). ASan+UBSan: 114 passed, 1
skipped, 3 failed on the use-after-free above.

- 49 entries use PASS_REGULAR_EXPRESSION, so the exit code is ignored. PROVED
- 13 tests pass after skipping their game-data half. PROVED
- Coverage about 30 % without the game, 62 % with. Near zero: skinexport,
  bench, measure, chartmix, media/audio, bm3bga, bm3, portmenu, scenehost.
  play.c 42 %. PROVED
- Five tests write to fixed names in /tmp and collide when run twice. PROVED
- No sanitizer option, CI or hardening flags. READ
- The no-SDL3 configure is broken (CMakeLists.txt:1022, 1174). PROVED
- Shipped notices miss ez2embed.dll's 64 crates; dropin zips have no LICENSE. PROVED
- release.sh runs no tests, only warns without the ffmpeg source, and ships
  internal notes and all of 2EZConfig. READ
- Downloads have no pinned checksums; ffmpeg is 7.1.0. READ
- Docs: old `port/` paths, dead references, three test counts, ATTRIBUTION.md
  contradicts itself on fonts and ASIO. PROVED
- `.claude/worktrees/optimistic-gagarin-9deffc` points at the old disk;
  `git worktree repair` should mend it. READ

## 9. Held up

Frame cost (0.01-0.24 ms a frame for backgrounds); no allocation or file work
in the audio callbacks; no race found in the port's own code under TSan; 17 of
19 fuzz targets without a crash (one of the two was the harness); hold
arithmetic, tempo integration, session state; attract loop flat over 201
cycles; no secrets or game binaries in git.

## 10. For the owner

- Is ez2edit still wanted for the classic skin? If so its data-loss items come
  first; if not, freeze it.
- Still open from before: HARD/EXPERT and FIX TARGETBAR (NEEDS-OWNER O), black
  screens (P), BENCHMARK-ROADMAP steps 5-8, Catch C31 and C33-C35.
