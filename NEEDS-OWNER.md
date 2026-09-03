# Things that need the project owner

Written while working the roadmap unattended. Everything here is a decision
or an observation only someone with the cabinet, the hardware, or the
project's intent can settle - I have deliberately NOT guessed at any of them.

Newest first within each group. When one is settled, fold the answer into the
code or the doc that needs it and delete the entry (a one-line record of
where it went is kept at the bottom).

---

## THE SHORT VERSION, 2026-09-03

Two open items. Each says exactly what to do, because neither needs a full
session or any special setup.

| # | What | What to do | What it unblocks |
| --- | --- | --- | --- |
| I | **The 5RadioMix channel tag** | play ONE stage of any 5RadioMix course and look at the result screen that follows it | the radio result's tag cell (item I below) |
| J | **The title's scanline: drawn, or the monitor's?** | one look at the title screen | whether the port keeps a draw the binary cannot produce (item J below) |

Nothing here blocks ordinary progress. Everything else that was on this list
is settled and recorded at the bottom.

---

## I. The radio result's channel tag - match the cabinet's slip, or fix it?

Audit finding 29. In the radio modes the result screen shows the CHANNEL tag
where every other mode shows a difficulty tag; the port shows the difficulty
tag everywhere (`tools/ez2play.c`, the `Diff_%s` cell of the result's song
draw), so a course result wears a difficulty it does not have.

The original's map looks wrong. `ResultDirector`'s ctor
(`../src/resultctor.cpp:508`) sends **mode 6 to `Channel_Tag\Radio`** and
mode 7 to the same place, while 8 and 9 get `10Radio` and `14Radio`. Mode 6
is 5RadioMix; `Channel_Tag\5radio` exists with 89 files against `Radio`'s
56, and the song select ctor sends mode 6 to `channel_disc\5radio`. So a
5Radio channel that is not also present in `Radio\` should show no tag at
all on the cabinet. That reads like a copy-paste slip, and reproducing a
slip faithfully is a decision.

**What to do - you do NOT need a full course.** `runRadioMix` @0x416d60
(`../src/moderunner.cpp:1123`) runs the result screen after every stage
that ends normally (a failed stage goes straight to GAME OVER, with no
result), and the ctor loads the tag on the way in. So: start any 5RadioMix
course, play its first stage through - autoplay is fine if the cabinet
has it, or just survive it - and look at the result screen beside the
disc: a channel tag, or a blank? If blank, the port
reproduces the slip; if there is a tag, my reading of the mode numbering is
wrong and I go back to it. The TOTAL RESULT screen already draws a channel
tag through the port's own family map, and the answer decides that one too.

## J. The title's scanline - is it drawn, or is it the monitor's?

You confirmed (2026-08-30) that the cabinet's title screen has a scanline.
The port drew one on that evidence, by analogy with the mode select's own
`bg\Scanline.str`. The decomp side has since read the original's bytes
(`REQUESTS.md`, 2026-09-03): the title's `Common\Scanline.str` is attached
by the ctor and referenced by NOTHING else in `.text`, so the binary never
draws it; `Title.str`'s rows reference only `title0000..0019`, and that
backdrop art has no lines in it. The binary cannot produce a scanline on
the title.

**What to do:** look at the cabinet's title and mode select side by side.
The mode select's scanline is a DRAWN overlay - a dark line pattern that
is part of the picture, stops at the picture's edge, and is absent on the
song select. If the title's scanline is that same kind of thing, the
cabinet is running a build that draws it and this binary is not it, and
the port keeps its draw (as the marked deviation it now is). If the title's
lines are the monitor's own - visible on every screen alike, the CRT's
raster - then the observation was the display, and the port's draw goes.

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
