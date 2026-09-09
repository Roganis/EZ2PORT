# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first within each group. When one is settled, fold the answer into the
code or the doc that needs it and delete the entry (a one-line record of
where it went is kept at the bottom).

---

## THE SHORT VERSION, 2026-09-10

**One open: M.** Everything else on this list is settled and recorded at
the bottom; new ones go above this line.

## M. CV2Mix's scroll speed - unpark item C, or leave it wrong?

Measured 2026-09-10 against the original, on the measure lines (they move
one clean step a frame): the original runs **3.0 px a frame** through most
of a CV2 chart and **3.6** after its tempo change; the port runs a
dead-constant **2.091** and never follows the change. Its own log says
`scroll: 100% x MeasureScale 1.60` where every other mode reads 250%.

The right model needs CV2's per-player speed RUNG, which lives in the
in-game option panel - the thing you parked as item C on 2026-09-03. The
ladder is known (1, 1.5, 2, quarter steps to 6, 10, 99, at 0x490228) and
ez2/speed.h warns that swapping it alone "would drive the right curve from
the wrong variable". The ratio the recording asks for is 1.435, which is
not a ladder entry - so a guess would be a fudge, not a fix.

Three ways out, and it is your call which:
1. leave it parked and accept that CV2's notes fall two-thirds as fast as
   the cabinet's;
2. build the in-game option panel (UI and input work, no session-model
   change - the per-player option set already carries every option it
   would set);
3. let me hard-code CV2's default rung to whatever makes the recording
   match, and say plainly in the code that it is fitted rather than read.

---

## Settled, and where each answer went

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
