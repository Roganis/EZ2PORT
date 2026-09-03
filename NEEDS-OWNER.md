# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first within each group. When one is settled, fold the answer into the
code or the doc that needs it and delete the entry (a one-line record of
where it went is kept at the bottom).

---

## THE SHORT VERSION, 2026-09-03

One open item.

| # | What | What to do | What it unblocks |
| --- | --- | --- | --- |
| K | **Which keys erase on the name entry?** | one press of each on the cabinet's name entry | whether the port's key map (from the bytes) or your report (blue erases) is right |

## K. The name entry's erase keys

You reported: blue keys erase, white keys enter a letter. The bytes say the
opposite. `g_rankKeyRows` @0x4ae498 holds `{0x0a, 0x0b, 0x0c, 0x0d, 0x0e}`
for player 1 - input slots for keys 1..5 in order, the same slots the
5keymix `.gds` maps to lanes 1..5 left to right - and the name entry
(`../src/rankingname.cpp:199-222`, matched) erases on rows [0] and [2]
(keys 1 and 3) and types on rows [1], [3] and [4] (keys 2, 4 and 5). Keys
1, 3 and 5 are the white keys on every EZ2 panel, so the bytes say WHITE
1 and 3 erase, and blue 2 and 4 plus white 5 type. The port does exactly
that and is unchanged.

**What to do:** on the cabinet's name entry, press key 1 (leftmost) once
with a letter already typed. If it erases, the port is right and the
report was the other way round. If it types, the cabinet's key wiring or
its build differs from these bytes, and I will swap the map to match the
cabinet and say so.

---

---

## Settled, and where each answer went

* **A. Where the TOTAL RESULT goes** - the screen audit's reachability
  pass: its flag is raised only by the four radio runners at the fourth
  stage. Built there (`SCREEN-ROADMAP.md` item 13). Standard sets never
  show it, so no trace was needed.
* **B. A live EZ2Catch / scratch trace** - no longer needed by the port:
  the paddle is built from `m46d360` and tuned by ear (D.2), the catcher is
  read from the code (D.3). Its last purpose, PuzzleNote's trigger, is a
  decomp question now (`REQUESTS.md`).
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
