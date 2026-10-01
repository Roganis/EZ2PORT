# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first within each group. When one is settled, fold the answer into the
code or the doc that needs it and delete the entry (a one-line record of
where it went is kept at the bottom).

---

## THE SHORT VERSION, 2026-09-12

**Three open: N, O, P** (Q was found and fixed below, M closed 2026-09-28). They are the cabinet-day items of 2026-09-12
that the code alone cannot settle; each says what was checked and what
would settle it. Everything else is settled and recorded at the bottom;
new ones go above this line.

## Q. Freezes during gameplay - FOUND (2026-09-13): the late-present gate starved the screen

The owner's log (build 1585, "unplayable, maybe 15 fps"): the play loop ran
200 passes a second, but `presented` fell window by window from 120 to 36
per two seconds - 18 fps - while `skipped` climbed, with `swap 0.2 ms`. On
the cabinet's Windows AMD GL driver a swap does not block on the refresh
(it queues), so the gate's refresh estimate had no anchor: it measured the
interval between its OWN presents, fed that back, and every time the queue
filled and one swap blocked two or three refreshes the median ratcheted up.
It could only grow. Linux blocks every swap, which is why it never showed
here. Fixed in platform/common/ezlate.c: only a swap that blocked (>= 1 ms)
feeds the period and the anchor, and with no blocking swap in the last
eight the gate stands down and every pass presents. The entry below is kept
for the second thing the same log shows: the loads.

The same log times the loads on that machine: 2.9 s into the title, 0.9 +
0.8 s into the select, 4.0 s into the first stage (chart, keysounds, the
BGA preload) - these are the "black screens" of item P, and the per-pass
redraw costs 5 ms there against ~1 on a desktop.


"There are some freezes sometimes during gameplay, is everything properly
loaded before song starts?" It is, as far as the code says: the BGA scene
(every clip and texture, `ez2_bga_preload`) and every keysound are loaded
before the READY count, and the only load inside the play loop is the
2P WAIT plate on the first drawn frame of a one-player Ruby/Street/7K/
Scratch stage. What runs on the main loop during play and CAN stall it:
the song's movie decoding (ffmpeg, all cores, four frames of catch-up a
call - an HD-pack `.mp4` at 2x is more work than the game's `.spv`), the
late-present gate under vsync (a mispredicted vblank costs a refresh and
re-syncs), and audio underruns. Run a session with `EZ2_TRACE_FRAMES=1`
(a line every two seconds with the mean, the worst frame time, and the
presented/skipped/missed counts) and `EZ2_TRACE_SCREENS=1`, note the songs
that froze and whether they have a movie, and send the log. Locally
(2026-09-12) a three-stage 5KeyMix session showed no stall.

## P. The black screen between the result and the name entry / select

"The switch from result screen to either name entry or song select is with
a long black screen for no reason." The frames are the original's (the
oracle's ending5k run: result 1726 vs 1782, ranking 2903 vs 2904), so the
black is real time the frame count does not show - loading. Measured
locally 2026-09-12 with the new timestamps: result > name entry, name
entry > interlude, interlude > select each ~100 ms of load. The suspects on
a slower cabinet PC: the name entry opens `VRanking_bg.spv` (ffmpeg probe)
and 60 glyph/digit textures from the HD pack, the select rebuilds its song
list. `EZ2_TRACE_SCREENS=1` now prints `screen: NAME (t=N ms)` on every
screen change; a log from the cabinet says which gap it is and how long,
and then the load can be moved or cached.

## O. "The gauge/timing seems easier than in original game" - which chart, and what was easier

What was checked 2026-09-12: the gauge rates come from the chart's `.ini`
by the parser's positional slots (ez2/score.c, @0x4206e0 / @0x4207a0); the
windows are chart ticks, not milliseconds; the stage starts at 100 as the
ScoreKeeper's reset seeds it; a dead gauge stays dead (@0x42e7e6); and the
operator's `GameLevel` is read by exactly ONE function in the original's
.text besides its loader - EZ2Catch's gauge table (two references to
0x4a8d74 in the whole binary), so it does not scale the keys modes. Nothing
found. To chase it I need a song and a tier, and what "easier" was: the
gauge falling less per MISS, more per COOL, the windows feeling wider, or
the same play scoring higher. The oracle's judgement-sink trace on the
original (tools/oracle, `play5k_hits` and its twins) is the instrument if
it is the windows.

**FOUND AND FIXED (2026-09-12, second pass): THE WRONG-KEY RULE.** The
original's judge does not let a press go free just because its own key has
no note: judgePress @0x426700 hands a grade-0 stray to m4266c0, which walks
the other tracks the descriptor's `[JudgmentLink]` groups with the pressed
one - 5keymix.gds links all five key tracks 3..7 in one group - and answers
grade 2, a FAIL committed to the lane (combo broken, the .ini's Miss rate
taken), whenever any of them has a hit inside the window (m4265b0
@0x4265b0, whether or not that hit was already played). So on the cabinet a
wrong key near ANY note is a FAIL, and mashing every key through a dense
chart FAILs once per wrong press. The port had no such rule - every stray
press was free - which is exactly "I can still cheese through Bedlam 16 by
mashing." The port now parses `[JudgmentLink]` (ez2/gds.c) and applies the
rule at the press (play.c). Try Bedlam again; the hard/expert question
below still stands on its own.

ONE CONCRETE GAP FOUND. There is a player-toggleable HARD/EXPERT option in
the original - `g_1b2e89c`, set on the mode-select's second page and by a
song-select toggle (keysrank.cpp:61, songselecttoggle.cpp:43) - that DOUBLES
every gauge rate (the gauge falls twice as fast on a MISS/FAIL, @0x4206e0)
and lowers the note values. The port has the arithmetic
(`ez2_song_ini_apply_hard_gauge`) but nothing calls it: the session never
sets that option, and the port's mode select has no page-2 toggle to reach
it. So if the option was on for the original plays this feeling comes from,
the port's gauge falls half as fast - "kept my meter when it shouldn't." Do
you use the hard/expert page on the cabinet? If yes, the port needs the
toggle wired (a session flag, and eventually the mode-select page).

And note: on a DENSE hard chart, mashing that lands GOOD or better keeps the
combo and lifts the gauge, and a stray press between notes is a no-op that
breaks nothing - that is EZ2AC's own judging (game grade 0 consumes no note,
score.c / judgegrade.cpp), not a port bug. So some of "mashing kept my
combo" is the real game; the gauge staying UP under mashing is the part the
hard option would change.

(2026-10-01, asked again - "pedal plus start, iirc".) What the decomp
says: the song select DOES watch for codes typed with a pedal held
(SongSelectDirector::m446440 @0x446440 -> m4462e0 -> toggleOption
@0x434f70), and its table is in the exe at 0x4aaf18. Read from
EZ2AC_Unpacked.exe, its three entries are `-1 6 6 9`, `6 6 6`,
`-1 6 8 7 9 8 7 9`: the first and third start with a -1 no button sends,
so on this build only **pedal held + FX1 FX1 FX1** matches, and that is
toggleOption(1) = FIX TARGETBAR (the target bar stops swaying). Option 0
(the gauge-doubling HARD, radio modes only) and 2 (catch judging) are
unreachable by code. The mode select's HARD pick (its state 5, director
+0x95f4) has no transition into it in the decompiled update. No START is
involved anywhere. The port now gates FX1 on the pedals as the original
(so the code entry has room); the code entry itself is not built - say
if FIX TARGETBAR by code is wanted, or HARD by some other gesture.

## N. Game over on a failed stage - the fail SCREEN now appears directly (part fixed)

"Game over needs to be instant when a song is failed because of a low bar.
Currently when bar is depleted a fail sound triggers and when it ends the
fail movie appears; in the original that fail screen appears directly."
(the owner, stages 2 and 3, cabinet 2026-09-12).

**Fixed the visible half.** The original draws the full-screen fail
animation - GaugeOver.str's stgfail_seq0..39, additive over the field - the
moment the gauge dies, in EVERY keys/street mode, not RubyMix alone.
Measured on the original's own silent3 5KeyMix run (ez2oracle): stgfail_seq
paints over the last ~150 frames of the dead stage 2 where the port drew
nothing but the fail sound, then let the song's section run out before the
game-over screen. The port now opens and draws that clip for all non-catch
modes during the gauge-over ramp (play.c), so the fail screen appears at
the death, not after it.

**Open: the stage RULE.** With the fail animation in place the timing is
already the original's - the ramp runs ~120 ticks then the stage ends. What
follows still obeys the runners' round test (moderunner.cpp:876, m420570
@0x420570): a death on the LAST stage is game over; a death on an EARLIER
stage plays the fail animation, ends the stage, and goes to the next one -
the credit is not ended. Measured against the running original (silent3,
2026-09-08). If the cabinet's original really ends the credit the instant a
bar dies on stage 2, that contradicts the bytes at 0x417702
(`g_elemCount >= 2` before game over) - a recording of the original doing it
is what would settle it. Otherwise the fix above is the whole of it.


---

## Settled, and where each answer went

* **M. CV2Mix's scroll speed** - closed 2026-09-28 without a guess. There is
  no in-game option panel to build: the "option table" is forty words the
  song select publishes and each player copies at the stage's start, and
  word 13's second half IS the effector index `g_1b2e914`, so the CV2 rung
  starts on the select's SPEED dial (1 by the ctor) and the speed keys 9/10
  step it (m42ee40 @0x42ee40). CV2 now scrolls off `g_panelRateLadder`
  (1, 1.5, 2, quarters to 6, 10, 99): the default is 1.5x where the port
  ran 1.0x, and the recording's measured ratio was 1.435. ez2/optword.h,
  GAMEPLAY-AUDIT.md finding 6.

* **L. Two players sharing one voice per track** - you listened 2026-09-09:
  the original does cut voices in a two-player game, "not pleasant and
  pretty much a bug". So the port does NOT reproduce it. The engine's sound
  entries are indexed by chart TRACK and both players' lanes carry the same
  tracks, so on the cabinet each hit retriggers the other player's voice;
  the port gives every lane its own voice, and both players sound
  independently. What IS reproduced is the intent behind the same code -
  `PlayerSlot::beginStage` @0x4305a0 pans slot 0's tracks to 0 and slot 1's
  to 0x7f, so each player's keysounds come out of their own speaker
  (`lane_pan_pos`, tools/ez2play/play.c). **A deliberate deviation: do not
  "fix" it back to a shared voice in the name of fidelity.**
* **A. Where the TOTAL RESULT goes** - the screen audit's reachability
  pass: its flag is raised only by the four radio runners at the fourth
  stage. Built there (`SCREEN-ROADMAP.md` item 13). Standard sets never
  show it, so no trace was needed.
* **B. A live EZ2Catch / scratch trace** - no longer needed by the port:
  the paddle is built from `m46d360` and tuned by ear (D.2), the catcher is
  read from the code (D.3). Its last purpose, PuzzleNote's trigger, is a
  decomp question now (`REQUESTS.md`).
* **K. The name entry's erase keys** - you pressed them on the cabinet
  2026-09-03: WHITE keys 1, 3, 5 type, BLUE keys 2, 4 erase, and the
  screen's own Korean hint says so. The port now does that. The bytes as
  read (`g_rankKeyRows` @0x4ae498 seeded 0x0a..0x0e, erase on rows 0/2)
  say the opposite, so the runtime writer of that table - unreconstructed
  - does not leave the seed in place; noted at the port's key switch.
* **I. The 5RadioMix result's channel tag** - you looked 2026-09-03: the
  radio result shows nothing specific compared with a 5K standard result.
  So the cabinet's cell is not a visible channel tag, which is what the
  original's mode-6 -> `Channel_Tag\Radio` slip predicts for a channel
  absent from that folder; the port's difficulty tag in that cell was not
  what you saw either, so the cell now stays as it is and is not worth
  more of anyone's time. Recorded at the result's song draw in
  `tools/ez2play.c`.
* **J. The title's scanline** - you first read it as a drawn overlay,
  then (2026-09-03, later) concluded the cabinet runs this very binary and
  that the assumption was probably wrong. The bytes cannot draw it
  (`REQUESTS.md`), so the bytes are the authority: the port's synthetic
  draw is removed. If a title scanline ever shows up on the cabinet again
  in a way that is clearly part of the picture, reopen this with a photo.
* **C. The in-game option panel** - PARKED by your decision 2026-09-03.
  CV2Mix keeps the effector's own ladder, documented as wrong in
  `ez2/speed.h`; every other mode's speed is correct. The per-player option
  set already carries what the panel would set, so it can be built later
  without touching the session model.
* **D.1. The result's eight seconds** - the audit read the 1P auto-advance
  as 1,599 ticks (480 was the 2P bound) and the frame driver as 60 Hz.
  Landed as roadmap item 9.
* **D.2. The catcher's keyboard speed** - you played it 2026-09-03: a bit
  too fast. Halved: the key now feeds sqrt(0.5) into the same curve, 3 px a
  frame instead of 6 (`tools/ez2play.c`, the paddle block).
* **D.3. Which Catcher** - Catcher1 by default, from the song select's
  option counter plus one (commit b230039); you confirmed it.
* **E. The test pages** - all four built (`SCREEN-ROADMAP.md` items 18 and
  20). `EZ2AC.ini` is deliberately never written.
* **F. PuzzleNote's trigger** - moved to `REQUESTS.md`: which option word
  sets `f4f4` / `f51c` is a question for the bytes, not the cabinet.
* **G. 7dolls' four self-inconsistent samples** - you played it 2026-09-03
  and heard nothing wrong. No reading of those headers reconciles the
  fields, so there is no rate to play them at, and a silently dropped
  keysound is what "nothing wrong" sounds like too. The port keeps rejecting
  them; the verdict is recorded beside the rule in `ez2/ssf.c`.
* **H. EZ2CATCH's default noteskin** - you confirmed the strawberry is
  right. The port's style 1 default stands.
