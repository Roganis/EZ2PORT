# Checking the beatmania III background engine against the real game

SPDX-License-Identifier: GPL-3.0-or-later
Part of the EZ2DECOMP port. See ../../LICENSE.

`../bm3audit.py` checks this port against the format as written down, and
`../bm3fingerprint.py` reports what changed between two builds. Neither can say
the picture is the one the arcade drew. This is the harness for that: MAME runs
the real machine, and these scripts read its state while it does.

Nothing here needs the game to be modified, and nothing is committed but the
scripts.

## Setting it up

MAME 0.289 as a user flatpak, so it needs no root:

```bash
flatpak install --user -y flathub org.mamedev.MAME
```

The machine is **`bm3final`**, not `bm3`. The disc in this project is
`GCC01-JC-A`, which is beatmania III THE FINAL; booting it as the first mix
(`GQ972`) fails its security check and stops at the startup screen with
`E801 SECURITY ERROR`. That is the wrong-driver symptom, not a dongle problem -
the dongle dump is in the ROM set.

Two disk images are needed beside the BIOS, under `roms/bm3final/`:

| name | made from | with |
|------|-----------|------|
| `gcc01jca01.chd` | the program CD | `chdman createcd -i cd.cue` |
| `gcc01jca02.chd` | the hard disk | `chdman createhd -i hdd.img` |

`chdman` ships inside the flatpak, and `run.sh` below calls it for you; there
is no need to do any of this by hand.

## Running it

```bash
tools/bm3oracle/run.sh probe      # read the engine's object table
tools/bm3oracle/run.sh capture    # photograph the screen
```

That is the whole thing. The script creates its working directory, copies the
BIOS in, converts both disk images the first time and reuses them after, and
runs the emulator headlessly. It tells you where it is writing.

Paths it guesses, and how to correct one:

| variable | default |
|----------|---------|
| `BM3_EXTRACT` | `/path/to/BM3-extract` |
| `BM3_CD` | `$BM3_EXTRACT/cd.cue` |
| `BM3_HDD` | `$BM3_EXTRACT/hdd.img` |
| `BM3_BIOS` | `~/Downloads/bm3final.zip` |
| `BM3_WORK` | `~/bm3mame` |
| `PROBE_OUT` | `$BM3_WORK/probe.txt` |

`SECONDS_TO_RUN` bounds the run; `SHOT_FROM`, `SHOT_EVERY`, `STOP_AT` and
`COIN_AT` steer `capture.lua`. All are frame counts at 60 Hz.

Two things to know if you run the emulator by hand instead. The flatpak has its
own view of the filesystem and its own environment, so every path it must reach
needs a `--filesystem=` of its own and every variable the Lua reads needs an
`--env=`; and `-autoboot_script` needs an absolute path. Those are exactly the
things `run.sh` exists to get right.

A checksum warning on the CD is expected from a re-rip and does not stop it.
`-video none` still takes snapshots and runs at three to ten times real speed,
so nothing opens a window.

## What probe.lua reads, and why it is better than a screenshot

Comparing pictures can only say "that looks wrong". `probe.lua` reads the
engine's OWN state out of memory: the live object list, and for each object the
scene, the anim record, position, scale, frame counter and flags. That is
exactly what `ez2/bm3.c` reimplements, so the two can be diffed field by field
instead of eyeballed.

It first proves the addresses line up at all by reading the opcode dispatch
table and checking its first entry.

**THE ADDRESS SPACE IS CONFIRMED.** The table at `0x800e560c` in the running
machine begins with `0x80044dbc`, the thread terminator - which is the whole
basis of the opcode numbering in `../../BM3-BGA.md`, read back out of the real
game rather than out of a RAM dump.

It also fingerprints each loaded scene by its cell table, which is effectively
unique, so a scene in memory can be matched to a file on the disc. Doing that
during the attract mode identifies scene 3 as `BG/DEMO` - one of the forty
scenes whose script section is empty, confirming from the other side that the
game creates those objects itself.

## Getting it into a song

**THE MACHINE WANTS TWO COINS.** `1P PLAY 2 coin(s)`, as the screen says. With
one coin in it sits on an option panel that looks exactly like song select -
Start toggles `DOUBLE` there, the pedal toggles `TRANSLUCENT` - and six runs
went into button theories before anyone read the screen. `credit.lua` puts six
coins in, a couple of frames apart so each is counted, and then presses Start.

`session.lua` is `probe.lua` and `credit.lua` together: it plays the machine and
reads the engine at the same time, which is the run you want.

```bash
tools/bm3oracle/run.sh session
```

## Matching a scene in memory to a file on the disc

By its **cell table**, which is near-unique: `MEM/HUNYAKO` has exactly one
candidate across the whole disc.

**Not by its anim table.** Those are shared wholesale - the first sixteen
records of 114 scenes are identical, being the standard two-frame flipbook
header - so an anim match tells you nothing. Matching on anims first produced a
confident wrong answer and a hunt for a bug that did not exist.

**AND MATCH THE ROW OFFSETS, NOT JUST THE RECTANGLES.** A cell record is
`{x, y, w, h}` and `y` is a row in the whole stacked VRAM, so it is shifted by
wherever the scene was loaded - but the shift is the SAME for every cell of one
scene. Requiring a constant offset is what makes the fingerprint sharp;
comparing only `x`, `w` and `h` matches any scene with the same grid, which for
the tiled ones is over a hundred of them. `probe.lua`'s own change detection
has the same weakness - it watches the first eight cells - so a slot that
switches to a similarly laid out scene is not re-fingerprinted, and a
screenshot can end up compared against the wrong file. Trust an identification
only when the offset test leaves ONE candidate.

**The disc is complete.** Every one of the 123 pool scenes and all 365 scenes
named by a song exist under `cd/`, so an unidentified slot is an ambiguous
fingerprint and never a missing file.

## What it found

The object tables agree. For the two scenes that could be identified without
ambiguity, every authored field the arcade's engine set is the field this port
sets: the anim record, the run's frame count, the position, the scale and the
alpha. Only the runtime flag bits differ, and only in the transient ones the
tick sets and clears.
