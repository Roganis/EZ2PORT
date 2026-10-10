# beatmania III in the port — the BGA engine, and the song set

beatmania III (Konami Firebeat, game code GCC01, "The Final") ships its
background animations in a bytecode form completely unlike the EZ2 `.scr`/`.str`
scenes the port already renders (`scene/bga.h`). This document records what the
format is, what has been decoded and verified, and the concrete work to render
it inside the port. It is a handoff, written so the reimplementation can proceed
without re-deriving the format.

Nothing here distributes copyrighted bytes: addresses into `HIKARU.EXE`
(PowerPC, loaded at `0x80000000`) and structure layouts are analysis, and the
one image shown was decoded from the user's own disc, not committed.

**Source material** lives outside the port, in `../../BM3-extract/` (gitignored):
`hikaru_raw.bin` (the game executable, 1 MiB), the extracted CD tree under
`cd/`, and a Ghidra project (`bm3ghidra.rep`). The analyzer written this session
is `../../BM3-extract/bm3idx.py`; the GCZ image decoder is
`../../BM3-extract/gcz2png.py`.

## 1. What a BM3 BGA is

Two files per scene, in a set folder such as `cd/BG/GIRL/`:

- **`N.GCZ`** — one or more 1024×1024 sprite atlas pages (a "VRAM page"). These
  are the pixels: every character, face, letter and effect the scene draws is a
  rectangle somewhere on one of these pages.
- **`INDEX.IDX`** — a header, tables that carve the pages into sprites, and a
  **bytecode program** run by an interpreter in the executable. The program
  creates, moves, scales, fades and deletes sprites over time, on ten
  cooperative threads, against a 60 Hz clock and the current bar number, and it
  reacts to the player's judgement and key presses.

So a BM3 BGA is **a little animation VM driving a sprite compositor**, not a
pre-rendered movie and not a layer-keyframe clip. This is the single most
important fact for the port: there is no shortcut that turns it into the
existing `.str` clip model. It has to be interpreted.

Scope of the library (498 `INDEX.IDX` files across `BG/`, `COMMON/`, `CORE/`,
`MEM/`, `MIZ/`, `RND_UK/`, `FINAL/`, `ENDING/`, `SYSTEM/`; 1342 `.GCZ` pages):

| per scene | min | median | max |
|-----------|----:|-------:|----:|
| GCZ pages | 1 | 3 | 10 |
| sprite cells | 3 | 31 | 213 |
| animation objects | 4 | 34 | 1002 |
| program segments | 0 | 1 | 37 |

## 2. The GCZ image page — DECODED AND VERIFIED

Container:

```
+0  u32 LE  decompressed size
+4  ...     Bemani LZSS stream  (firebeat/utils/lzss.py, the ring-buffer variant)
```

Decompressed payload:

```
+0  'GC\0\0'
+12 u16 BE width, u16 BE height     (1024 x 1024 for BGA pages)
+20 u32 BE vram byte count
+24 ...    raw K057714 (GCU) VRAM, 16 bpp big-endian ARGB1555
           bit15 = opacity/transparency flag, R=bits10-14, G=5-9, B=0-4
           (MAME src/devices/video/k057714.cpp: pix = (r<<10)|(g<<5)|b)
```

`gcz2png.py` decodes every page in the library. Verified this session:
`cd/BG/GIRL/0.GCZ` decodes to a correct 1024×1024 atlas (character sprites,
faces, "LOVELY SPACE GANG" text, star icons). **This half of the pipeline is
finished** — it maps directly onto the port's `ezTextureFromPixels` /
`ezTextureSub` seam (`platform/platform.h`): load a page as one texture, then
hand out sub-rectangles per cell.

The bit15 flag is opacity, and the draw path chooses per-sprite whether bit15==1
or bit15==0 means "draw" (the object command's transparency-enable and
inverse-transparency bits — see the GCU `draw_object` decode in
`../../BM3-extract/k057714.cpp`).

## 3. INDEX.IDX layout (big-endian throughout)

```
+0   u32 script_off          start of the SCRIPT section
+4   u32 gcz_count           number of .GCZ pages this scene uses
+8   u32 section[0]  cells   } byte offsets of the four data tables,
+12  u32 section[1]  (parts) } from the file start
+16  u32 section[2]  tracks  }
+20  u32 section[3]  anims   }
+24  16 × 24-byte page-name records ("/BG/GIRL/0.GCZ"), NUL-padded
```

**EVERY DATA SECTION STARTS WITH A 4-BYTE LEAD WORD; the records begin at
`section[n] + 4`.** This is the single fact that makes the whole format decode,
and missing it is why a first attempt produced page-sized slabs instead of
sprites. It is not a guess — it was measured across all 498 scenes (below).

The pages stack in VRAM at their natural heights (pitch 1024), so a cell's `y`
is an absolute row in the concatenation of the pages in order, i.e. `page =
index of the page whose row range contains y`. For the common all-1024-tall
case that is `y / 1024`.

### Data tables — VERIFIED

- **cells** — at `section[0] + 4`, 8 B: `u16 x, y, w, h`, a sprite rectangle on
  the stacked VRAM. **Measured: 100.0% of all 8-byte records in all 498 scenes
  are in-bounds rectangles at `+4` (`x+w <= 1024`, `y+h <= total height`),
  against 29.3% at `+0`.** Rendering a scene's cells produces exactly the
  individual sprites — characters, faces, speech bubbles, text plates.
  (At runtime cells are copied into per-page blocks and addressed
  `(page << 16) | index`, `FUN_80006a5c` reading
  `base + page*0x2000 + index*8`; the high half of every cell reference carries
  the page, decoded by `FUN_8000558c`. That is the runtime layout — in the file
  they are one flat table.)
- **anims** — at `section[3] + 4`, 0x20 B. **Measured: 100.0% valid across all
  498 scenes at `+4`, against 11.8% at `+0`.** Fields (as `s16` unless noted):

  | off | field |
  |----:|-------|
  | 0 | type — 0 = plain cell blit, 2/3 = nested anim; **< 0 ends a run**, −2 ends the table |
  | 2 | cell index |
  | 6 | duration divisor (`local_60 = local_60*100/this` when > 0) |
  | 8 | start time (inclusive) |
  | 10 | end time (exclusive) |
  | 12 | time bias |
  | 16, 18 | pivot / blit params (`param_6`,`param_7`; type 2 subtracts them scaled) |
  | 20 | `int` position keyframe track offset |
  | 24 | `int` scale keyframe track offset |
  | 28 | `int` alpha keyframe track offset |

  An "anim" is a **run** of consecutive records terminated by one with
  `type < 0` (`FUN_80009268` walks the run; `FUN_80008a9c` draws each member
  whose `[start, end)` window contains the current time).
- **tracks** — `section[2]` is a variable-length keyframe pool. **The track
  offsets in an anim record are byte offsets from `section[2]`'s start, with no
  `+4` lead** (verified: anim 0 of GIRL has `tpos = 716` → a clean two-key track,
  and `716 + 3*8` lands exactly on the next track). Keys:
  - position and scale: 8 B `{s16 time, s16 a, s16 b, s16 pad}` — `a,b` are
    `x,y` for position and `xscale,yscale` for scale (64 = 1:1, and the engine
    applies `x += (key_x << 6) / xscale`).
  - alpha: 4 B `{s16 time, u8 a0, u8 a1}`.
  - A track ends at `time < 0`. In practice also stop when `time` stops
    increasing — some offsets run straight into the next track.
- **parts** — `section[1]`, 0x14 B records, read by `FUN_80006f00` /
  `FUN_80006e08` as `{u16 cell, s16 dx, s16 dy, s16 xscale, s16 yscale, s16 p6,
  s16 p7, u16 alpha}`. A frame record names a *range* of these, so a "part" is
  one piece of a multi-piece sprite. This section is empty in many scenes
  (all-zero in GIRL) and is the least exercised of the four.

### The SCRIPT section — a segment playlist

Starting at `script_off + 8`, the script is a sequence of **segments**, each:

```
group1: u32 n1, n1 × (u32 startA, u32 startB)     "anim" thread table  (FUN_80043e1c)
group2: u32 n2, n2 × (u32 startA, u32 startB)     "seq"  thread table  (FUN_80043ef0)
group3: u32 n3, n3 × (u32 startA, u32 startB)     "track" thread table (FUN_80043fd4)
        u32 until_measure                          advance when the bar counter reaches this
```

All `start*` are byte offsets from `script_off + 8`. `FUN_80044134` loads one
segment's three thread tables; `FUN_8004428c` (fired by `FUN_80043968` when the
bar counter reaches `until_measure`) pauses everything and loads the next
segment. A segment whose first count is 0 rewinds to the base — the loop. GIRL
has 13 segments with `until_measure` 11,14,19,23,…,99: the BGA is authored bar
by bar.

Each thread's `startA`/`startB` point at a bytecode entry. The interpreter
(`FUN_80044bb0`) runs one thread until a command yields a positive frame-wait,
then round-robins; `FUN_80044cf0` evaluates a tagged 32-bit operand.

## 4. The operand encoding (`FUN_80044cf0`)

Every 32-bit operand is tagged:

```
& 0x40000000   read variable, index = value & 0xFFFF   (index 0x22 reads the bar counter)
& 0x80000000   rand(a, b)      a = value & 0x3FFF, b = (value>>16) & 0x3FFF
& 0x20000000   rand(var[a], var[b])   a = value & 0xFF, b = (value>>16) & 0xFF
& 0x01000000   negative 24-bit immediate (value | 0xFE000000)
else           positive 24-bit immediate (value & 0xFFFFFF)
```

There are 34 variables (`var[0..0x21]`), plus the bar counter as `var[0x22]`.
`rand(a,b)` is `FUN_80043918` = `a + rng % (b-a+1)`.

## 5. The opcode table — 65 handlers, and it starts at `0x800E560C`

**THE TABLE BEGINS FIVE SLOTS BEFORE THE OBVIOUS RUN OF HANDLERS.** The sixty
consecutive handler addresses that are easy to spot start at `0x800E5620`, and
reading the table from there renumbers every opcode by five. That is what kept
the walk desynchronised: the first instruction whose length then came out wrong
threw the rest of the thread off, and every object created afterwards landed at
a nonsense slot and a nonsense position. The dispatcher accepts `opcode <= 0x40`
— sixty-five entries, not sixty — and the five that were missing sit just above
the operand evaluator in memory:

| addr | op | what it does |
|------|---:|------|
| `0x80044dbc` | 00 | **END** — returns without moving the PC, which the dispatcher reads as a return: pop the call stack, or end the thread at depth zero |
| `0x80044ddc` | 01 | nop, PC += 4 |
| `0x80044e10` | 02 | jump to `base + word@+4` |
| `0x80044e58` | 03 | count-down loop on `var[byte@+2]`, jumping to `base + word@+4` until it reaches zero |
| `0x80044f18` | 04 | hold — does nothing and does not advance, so the thread stays put |

With those five in place every thread body in the library ends exactly on the
next entry point, which is the check that settles it: in `COMMON/RAINBOW` the
group-3 threads run `0xea8..0xec4` and `0xec4..0xed8` and finish on an END at
the last word of each, with no byte left over.

Every other handler is decompiled in `../../BM3-extract/vm_ops.c` — **at the
numbering that file was generated with, which is five below the real one.** A
command is `u8 opcode, u8 frames_to_wait, …operands`; each handler advances the
PC by its own size. The table below is at the file's old numbering; **add 5 for
the real opcode.**

| op | size | name | what it does |
|---:|-----:|------|------|
| 00 | 0x14 | anim.new | create anim object in a slot (res id, x, y, mode, priority) |
| 01 | 0x08 | anim.del | delete the anim in a slot |
| 02 | 0x08 | anim.waitend | skip next command until the anim finished |
| 03 | 0x14 | cell.new | create a plain sprite (cell) object |
| 04 | 0x08 | cell.del | | |
| 05 | 0x14 | seq.new | create a sequence object |
| 06 | 0x08 | seq.del | | |
| 07 | 0x04 | backdrop | set the clear/backdrop image (−1 = none) |
| 08 | 0x08 | var.set | `var[b2] = operand` |
| 09 | 0x0c | var.addwrap | add, wrapping within [lo,hi] |
| 0a | 0x08 | var.mul | `var[b2] *= operand` |
| 0b | 0x04 | var.not | `var[b2] = ~var[b2]` |
| 0c | var  | switch | jump on `var[b2]`; N cases of (value,target); ends the block |
| 0d | 0x04 | set_field_c4 | |
| 0e | 0x04 | set_field_c6 | |
| 0f | 0x04 | mask.save | save the render mask |
| 10 | 0x04 | mask.restore | |
| 11 | 0x04 | mask.orfff | |
| 12 | 0x04 | hide.all | hide all objects |
| 13 | 0x04 | show.all | |
| 14 | 0x08 | wait.measures | wait until a bar count |
| 15 | 0x08 | yield/ret | evaluate and return the value (thread wait / end) |
| 16 | 0x08 | call | push return, jump to target (call stack per thread) |
| 17 | 0x10 | thread.start | spawn a child thread (var, main entry, exit entry) |
| 18 | var  | group1.reload | pause group-1 threads, re-read an inline thread table |
| 19 | var  | group2.reload | |
| 1a | var  | group3.reload | |
| 1b | 0x0c | anim.setfield | |
| 1c | var  | var.shuffle | Fisher–Yates shuffle a set of variables (1+count bytes, padded) |
| 1d | 0x04 | set_keymask | `_DAT_802566c0` |
| 1e | 0x08 | anim.show | |
| 1f | 0x08 | seq.show | |
| 20 | 0x08 | cell.show | |
| 21 | 0x10 | anim.pos | |
| 22 | 0x10 | seq.pos | |
| 23 | 0x10 | cell.pos | |
| 24 | 0x0c | anim.speed | |
| 25 | 0x0c | seq.speed | |
| 26 | 0x0c | anim.alpha | |
| 27 | 0x0c | seq.alpha | |
| 28 | 0x0c | cell.alpha | |
| 29 | 0x10 | anim.scale | |
| 2a | 0x10 | seq.scale | |
| 2b | 0x10 | cell.scale | |
| 2c | 0x08 | mask.set | OR a bitmask into the render mask |
| 2d | 0x08 | mask.clear | AND-NOT a bitmask |
| 2e | 0x04 | var=lastkey | store the last key channel into a variable |
| 2f | 0x04 | neontype | `FUN_800a6d34` (a "NeonType" effect selector) |
| 30 | 0x08 | cell.new2 | second cell constructor (system layer) |
| 31 | 0x54 | judge.table | install a 2P×5 (main,exit) reaction table on judgement |
| 32 | 0x04 | judge.fire | `FUN_80044680` — pick a reaction column by the judge state |
| 33 | 0x04 | ext_db58 | writes `_DAT_8010369c` |
| 34 | 0x08 | ext_db88 | indexed store |
| 35 | 0x0c | ext_dbcc | 2-index store |
| 36 | 0x08 | ext_dc24 | |
| 37 | 0x04 | ext_39038 | writes `_DAT_80103680` |
| 38 | 0x04 | var=rand16 | `var[b2] = rng & 0xFFFF` |
| 39 | 0x08 | var.add | `var[b2] += operand` |
| 3a | 0x24 | text | draw a string via a glyph table (`FUN_80037d68`) |
| 3b | 0x18 | anim.clip | clip an anim object to a rectangle |

The three `reload` opcodes (0x18–0x1a) and the switch (0x0c) set the PC
themselves; `var.shuffle` (0x1c) reads a byte count then that many bytes, padded
to a word boundary.

**THE NUMBERING HAS NOW COST TWO MISTAKES, AND BOTH WENT THE SAME WAY: a value
from THIS table (the pre-shift numbering) was used where the real opcode was
needed.** One was in `ez2/bm3.c` — the five slot-table ternaries, which sent
every `anim.*` and `seq.*` instruction to the cell table (measured on the disc:
0 of 642,935 `anim.show` lookups found an object) — and one was in this document,
in the `03`/`05` rows above. **The `case` labels in `ez2/bm3.c` are the real
ones and that is what the emitters wrote**: any slot-table choice, and any new
table here, must be keyed to the real label. Measured on the disc, the
anim/seq/cell families in order are:

| real op | family | base the handler reads |
|--------:|--------|------------------------|
| 0x23/24/25 | anim/seq/cell `.show` | ANIM, KIND-B, KIND-A |
| 0x26/27/28 | `.pos` | the same three |
| 0x29/2a | `.speed` (anim, seq) | ANIM, KIND-B |
| 0x2b/2c/2d | `.alpha` | the same three |
| 0x2e/2f/30 | `.scale` | the same three |

and the two non-anim kinds are settled by the DATA rather than by the names:
op 0x08 (the earlier `03`) creates 998 objects across the library whose
operand is always a valid CELL index, against 0x0a (the earlier `05`) at 16
objects, so the earlier `03`/`05` rows above were the two the swap had
reversed. `cell` is also the list drawn by `FUN_8000746c` (the 0x800070xx
helper cluster); `seq` is the frame-strip list `FUN_80007fd4` ticks.

### Opcodes 0x18 / 0x19 / 0x1a — RESOLVED by running the VM

These were the one open item, and reading `FUN_80046018` literally as a
`{count, count×(startA,startB)}` re-read was **wrong**. They are a **fixed
24-byte record that spawns ONE thread** into group 1 / 2 / 3, whose last two
words are its entry pair:

```
+0  op, wait, 2 pad      +4, +8, +0xc  three operands
+0x10 u32 main entry     +0x14 u32 exit entry        (offsets from script+8)
```

Proof from `cd/BG/GIRL`: the three consecutive `0x1a` records at `0x31c`,
`0x334`, `0x34c` name mains `0x394`, `0x3b8`, `0x3dc` and all share the exit
`0x400`. Each main is a real body (`set_gate; anim.new slot=2 res=N`) and `0x400`
is the matching teardown (`anim.del slot=2; set_gate`). With this reading the
group-1 thread stops running off the end of its script and scenes play
continuously.

## 6. The generic / random BGA table (`0x8007a85c`)

123 entries of `{char* path, s16 kind, u16 flags}` naming the `MEM/`, `COMMON/`
and `RND_UK/` scenes. `FUN_80079b04` picks one at random (weighted by `kind`
1..4 and the `flags` bitfield, avoiding repeats via a used-array at
`0x8007d980cc`). These are the "attract"/random visualiser backgrounds a song
without its own scene falls back to — the analogue of the EZ2 generic sets. A
port can ignore this at first and only assign each song its authored scene.

## 7. How the interpreter renders (the object model)

Three parallel object systems, each a linked list the frame tick walks:

- **cells** (`_DAT_801000c4` list, `FUN_8000746c` draws): a static sprite —
  one cell rectangle blitted at (x,y) with scale/alpha. Draw is `FUN_80006c7c`,
  which is the GCU `draw_object` command (position, w/h, x/y scale as 6.6 fixed
  point, blend mode, alpha, flip).
- **seqs** (`_DAT_801000c8` list, `FUN_80007fd4` advances, `FUN_80006f00`
  draws): a frame strip — steps a frame index by a per-object rate and blits the
  current frame's cell.
- **anims** (`_DAT_801000cc` list, `FUN_80009340` advances, `FUN_80009268` →
  `FUN_80008a9c` draws): the rich one — a motion object with keyframe tracks for
  position, scale and alpha, linearly interpolated between keys against the
  object's own frame counter, with loop / ping-pong / hold end modes.

Every draw ends at `FUN_80006c7c`, the single GCU object blit. In the port that
is one `ezDrawQuad` (or `ezDrawTex`) of a page sub-rectangle with a colour/alpha
and a blend mode — exactly the primitives `scene/bga.c`'s `draw_blit` already
uses for `.str` clips. The blend modes are the same D3D-style factors the port's
`ezSetBlend` takes.

### 7.1 Two rules the VM forced out, and the remaining gap

Both were found by running the machine, not by reading it, and both are total
show-stoppers if missed:

- **An anim reference is a RUN NUMBER, not a record index.** `FUN_80008248`
  converts: run 0 starts at record 0, and run *n* starts at the record after the
  *n*-th terminator. Treating the id as a record index lands on terminators and
  draws nothing. With the mapping, 19 of the 26 `BG/` scenes draw.
- **Object fields are 16-bit, so operands must be truncated to them.** The
  evaluator returns a 24-bit negative immediate as `v | 0xfe000000`; the engine
  then stores it into an `s16` x/y/scale/alpha field. Keeping the full 32-bit
  value throws sprites millions of pixels off-canvas — every scene renders
  black, with the members counted as drawn.

**The gap: `seq` and `cell` object drawing.** The VM creates all three object
kinds and the anim path composites; `seq` (frame strips, `FUN_80007fd4` →
`FUN_80006f00` → the 0x14 part records) and `cell` (`FUN_8000746c`) are not
wired to the renderer yet. The obstacle is that `section[2]` holds **more than
one record type** — the anim keyframe tracks live there at byte offsets (proven),
but indexing it by 8 for seq frame strips yields records whose terminator is in
the wrong field, so the strip table's true base is still unresolved. Many scenes
hold mostly `seq` objects, so closing this is what lifts scene coverage.

## 8. Bringing it into the port — the plan

The port's BGA seam is `scene/bga.h` (`ez2_bga`), which already dispatches
between an EZ2 `.scr` scene, a DJMAX `.vcq` scene and a movie. A BM3 scene is a
third scene kind. Recommended: a new backend, `scene/bm3bga.c`, exposed through
the same `ez2_bga_open_file` shape so `tools/ez2play/play.c` and `ez2bga` drive
it unchanged, selected by the `INDEX.IDX` extension / `GC` magic.

Phased, each phase independently testable with `ez2bga`:

1. **Reader** — **DONE in Python** (`bm3idx.py`, `bm3render.py`): header, page
   names, all four data tables and the segment playlist, verified at 100% on the
   whole library. Remaining work is transcription to C.
2. **Page loader** — **DONE in Python** (`gcz2png.py` + the cell map): LZSS +
   GCZ decode to RGBA and the cell → sub-rectangle map, proven by rendering a
   scene's every sprite. In C this is `ezTextureFromPixels` per page plus
   `ezTextureSub` per cell.
3. **Static compositor** — **DONE in Python** (`bm3render.py`): anim runs, the
   `[start, end)` window test, position/scale/alpha keyframe interpolation, and
   the blit. It renders real composited frames of real scenes and animates them
   over time. In C this is one `ezDrawQuad` per member, which is what
   `scene/bga.c`'s `draw_blit` already does for `.str` clips.
4. **The VM** — **BUILT AND RUNNING in Python** (`bm3vm.py`): the 26-slot
   three-group thread table, per-thread call stacks and wait counters, the
   operand evaluator, the 34 variables, the segment playlist driven by the bar
   counter, and the opcode dispatch. **All 493 scenes run 900 frames with zero
   errors**, spawning threads and objects and advancing segments, and anim
   objects composite to real animation (see §7.1).
   Remaining inside phase 4: `seq` and `cell` object drawing (§7.1).
5. **Gameplay reactivity** (optional, in-game only): feed the judge table
   (opcode 0x31 / `FUN_80044680`) and last-key (0x2e / 0x1d) from the port's
   score state so the BGA reacts to play, as the original does. Off the critical
   path — a scene renders fine time-only without it.
6. **Wiring**: assign each song its scene. The BM3 extractor already writes a
   `bga` path per song into `songs/index.json`
   (`../../BM3-extract/bm3extract.py`); the importer that lands BM3 songs into
   the port (`ez2/usersongs.c`, a `[Bga] Scene =` key already exists) points at
   the copied `INDEX.IDX` + `.GCZ` pages.

### Effort and recommendation

Phases 1–4 now all run in Python: the format reads at 100% across the library,
every sprite extracts, the VM executes all 493 scenes without error, and anim
objects composite to real animation. What remains is

1. **`seq` and `cell` object drawing** (§7.1) — the last format unknown, and the
   thing that decides how many scenes look right.
2. **Transcription to C** behind the `ez2_bga` seam as `scene/bm3bga.c`.
3. Phase 5 (gameplay reactivity) and phase 6 (wiring scenes to songs), both
   small and both optional for a first landing.

Everything needed for (2) is settled; (1) is a bounded piece of RE with a clear
question — where the seq frame-strip table actually starts.

## 8.1 WHAT IS BUILT - it renders in the port

The engine is implemented and working. `ez2bga` plays any scene, and a song
package carrying one shows its background in game.

| piece | where |
|---|---|
| reader, GCZ/LZSS decode, the VM | `ez2/bm3.c`, `ez2/bm3.h` (in `ez2core`) |
| sprite pages, cells, compositing | `scene/bm3bga.c`, `scene/bm3bga.h` |
| wired into the BGA seam | `scene/bga.c` - `ez2_bga_open_file` recognises an index by content and `ez2_bga_draw` dispatches |
| the tool | `tools/ez2bga.c` - pass an `INDEX.IDX` |
| songs get their scene | `tools/bm3install.py` |

```bash
ez2bga /path/cd/BG/JUNGLE/INDEX.IDX --at 4 --shot frame.bmp
python3 tools/bm3install.py --extract /path/BM3-extract --songs userdata/songs
```

`bm3install.py` gives each package its scene and names it in `song.ini` as
`[Bga] Scene`, which `ez2_usersongs_bga_scene` already resolves - so the
existing in-game path in `tools/ez2play/play.c` needs no change.

**TWO KINDS OF BACKGROUND.** Only 30 of the 303 songs name a scene in the song
table; the rest draw a generic one, which the original picks at random from a
123-entry table over `MEM/`, `COMMON/` and `RND_UK/` (`FUN_80079b04`). The
installer reads that pool off the extracted disc rather than copying the table
out of the executable, and picks per song by a stable hash of its key.

### A BEATMANIA BACKGROUND IS PLAYED, NOT WATCHED

The single biggest thing about this engine, and the one that decides whether
most of the library renders at all: **a scene's group-1 thread only sets it
up. The animation lives in thread groups 2 and 3, which the original advances
on every note HIT and MISS** (`FUN_80044338` / `FUN_800444b4`, driven from
`FUN_8007a638` with the two lane masks `FUN_8003caf4` accumulates). A generic
background has *no other source of movement at all* - it runs four commands,
creates one object and then sits perfectly still forever.

Measured over all 498 scenes, at three times each:

| | scenes that draw |
|---|---:|
| time only | 32 (6%) |
| with hits and misses fed in | **403 (81%)** |

So this is not a refinement, it is the difference between a black screen and a
working background. `ez2_bga_hit` / `ez2_bga_miss` carry it, `bga_judge` in
`tools/ez2play/play.c` forwards every judgement, and `ez2bga --beat N` fires a
synthetic hit every N frames so a scene can be seen moving without a chart.

### Time, and why the background was black most of the time

Two bugs, both about the clock rather than the drawing:

- **A SMALL STEP BACKWARDS IS NOT A SEEK.** The clock the play loop hands the
  BGA is `now + ezPresentEtaMs()` - a monotonic time plus a *prediction* of the
  next present - and the prediction jitters, so it steps back a millisecond or
  two constantly. `advance_to` restarted the VM on any backward step, which put
  the scene back to frame 0 several times a second: the setup thread ran, its
  objects were created and destroyed again, and the background was black almost
  always. It now holds on a small step back and rewinds only past
  `REWIND_FRAMES` (two seconds), which is a real seek.
- **EVENTS ARE ACCUMULATED OVER THE FRAME, NOT FIRED PER NOTE.** A hit steps
  the cut list on by ONE, and the original collects the judged lanes into two
  masks and acts once a frame (`FUN_8003caf4` fills them, `FUN_8007a638` acts).
  Firing per note runs a chord straight through several cuts and a dense chart
  through the whole list every second, each picture replaced before it can be
  seen. `bga_judge` now only sets bits and `bga_flush` dispatches once a frame.

### How much of the canvas a scene actually covers

Coverage varies enormously by scene, and a scene that fills only a corner is
the artwork, not the renderer. Measured over the 62 distinct scenes the
imported songs use, best of three samples under play:

| scene | canvas covered |
|---|---:|
| `BG/V_SKA_N` | 90% |
| `BG/J_HIPHOP` | 65% |
| `BG/ENDING_2` | 51% |
| `BG/HOUSE` | 50% |
| `BG/DJKONAMI` | 47% |
| `COMMON/RAINBOW` | 47% |
| `MIZ/JAM` | 33% |
| `BG/HIKOUKI` | 3% |

`BG/ENDING_2` is the one to look at to judge the implementation: the
beatmania III emblem across the whole canvas with its grid overlay, coloured
glows and a mirrored reflection along the bottom - every cell, position, scale
and blend correct at full size. Four songs draw it, "Stop Violence!" among
them. `BG/HIKOUKI` at the other end is a single star on black, which is simply
what that scene is.

### It is drawn FULL SCREEN

**A beatmania III background fills the display and the play field sits on top of
it** - so the port draws it across the whole 640x480 design space, as authored,
taking the same COVER / NATIVE / BACKDROP treatment as an EZ2 scene.

The difference between the two games is only *which part* the field hides: BM3
centres its field, so the middle of the picture goes under it, while EZ2 puts
the field at an edge and covers one side instead. That is a difference in
composition, not a reason to move or shrink the background, and boxing the
scene into the free space beside the field - which this did briefly - is wrong:
it shrinks every sprite and puts the art somewhere it was never composed for.

`ez2_bga_set_rect` still exists and will scale a scene uniformly into any
rectangle of the design space, for a caller that wants that. Nothing asks for
it.

### SOLVED: the sprite that "repeated" down the screen

Some scenes used to draw one sprite two or three times at slightly different
offsets — an emblem that looked like it repeated down the screen, and a
48-frame flipbook that stacked all 48 frames at once instead of playing them.
Three separate faults, all now fixed:

1. **The opcode table started five slots too late** (section 5). Every
   instruction length was the wrong one, the walk desynchronised inside the
   first thread, and the garbage that followed created extra objects at
   nonsense slots. Because a slot number out of range simply fails to register,
   each bogus `anim.new` leaked a new object instead of replacing one, which is
   exactly what "the same sprite three times" looks like.

2. **The group opcodes are variable-length.** `0x1d`/`0x1e`/`0x1f` (0x18–0x1a
   at the old numbering) each REPLACE a whole group's thread table, read inline
   out of the instruction stream by `FUN_80043e1c` / `FUN_80043ef0` /
   `FUN_80043fd4`: a `u32` count then that many `(main, exit)` pairs, so the
   instruction is `8 + 8 * count` bytes. They were modelled as a fixed 24-byte
   spawn of one thread.

3. **An anim reference is a RECORD INDEX, not a run number.** `FUN_80006144`
   packs the low 16 bits of the operand straight into the object handle as the
   record to start at. `FUN_80008248`, which does convert a run number into a
   record index, is not reached from any opcode.

Two more that were making the picture wrong rather than absent:

- **A member of type 2 is a nested run, not an undrawable record.**
  `FUN_80008a9c` recurses into the run starting at the record's `cell` field
  with the frame remapped as `(frame - start + bias) * 100 / dur`. Skipping
  those left the flipbook scenes empty.
- **The keyframe sampler has no "the track ends where the times stop
  increasing" rule.** That was a guess and it truncated tracks that share the
  pool with their neighbours. `FUN_80008a9c` trails two cursors, and takes
  three cases in this order: the cursor never moved, so hold the FIRST key;
  the cursor ran onto the terminator, so hold the LAST key; otherwise
  interpolate. A track whose first key has a negative time contributes nothing.
- **A scale key is a percentage whose reciprocal is the engine's scale.**
  `FUN_80005624` returns `0x1900 / key`, so 100% becomes `0x40` and a bigger
  number means a SMALLER sprite. Reading the key as a multiplier inverted every
  scaled member and blew the small ones off the screen.
- **TRACK OFFSETS ARE FILE-ABSOLUTE, not relative to `section[2]`.** The loader
  copies the whole scene into its 64 KB slot and hands the compositor a pointer
  four bytes into it, so a record's `tpos`/`tscale`/`talpha` is a byte offset
  from the start of the FILE plus four. Two independent checks agree: read that
  way a flipbook member's key times come out EQUAL TO ITS OWN FRAME WINDOW
  (`win(0,2)` with keys at t=0 and t=2, `win(2,4)` with keys at t=2 and t=4),
  and the smallest offset in 448 of the 457 scenes that have an anim table is
  exactly `section[2] + 8`, which is where the pool starts. Every base relative
  to `section[2]` was wrong, which is why position and scale sampled plausible
  values in one field and zero in the next, and why almost every scene drew a
  handful of slivers in a corner instead of its picture.
- **THE PIVOT IS AN ANCHOR, AND IT IS SCALED.** `p6`/`p7` name the point inside
  the cell that sits at the object's position, usually its centre, and it is
  subtracted in the units the sprite is drawn in - `x - (p6 << 6) / scale`,
  which the nested branch of `FUN_80008a9c` spells out.
  **A WARNING ABOUT HOW THIS WAS GOT WRONG:** it was removed once, on the
  strength of a render comparison made while the keyframe tracks were still
  read from the wrong base. With the positions themselves garbage, subtracting
  a correct anchor made the picture worse, so the anchor took the blame. Fix
  the base first, then judge the anchor.
- **A CELL CAN STRADDLE TWO PAGES.** The `.GCZ` files are not independent
  atlases: they are consecutive chunks of one tall stacked VRAM, and a cell's
  `y` is a row in the whole stack, so a rectangle can begin near the bottom of
  one page and end in the next. Rejecting those cells - which is what a
  one-page sub-texture lookup does - punches holes in an animation.
  `MEM/GRASS` tiles 341-pixel flipbook frames three to a row across a
  1024-row page, so every third row of frames crosses a boundary, and the
  animation lost six of its sixty frames three times round. They are built in
  one streaming pass: decode each page once, copy whatever rows each
  straddling cell needs, free it, move on.
  **THIS IS THE COMMON CASE, NOT AN ODDITY: 2271 cells across 365 of the 498
  scenes cross a boundary.** Most of those scenes still drew something, so the
  fault hid as missing frames and half-built pictures rather than a black
  canvas; the count of scenes drawing anything moved only from 442 to 455
  while 53 changed what they draw.
- **ONLY EXACTLY 0xFFFF TURNS THE BACKDROP OFF, AND THE VALUE IS UNSIGNED.**
  `FUN_800454ac` compares the halfword against -1 but hands the setter the
  unsigned one, so a colour whose top bit is already set - which is most
  saturated colours, since that bit is the opacity flag - is a colour and not
  a switch. Treating every negative halfword as "no backdrop" threw the ground
  out from under those scenes.
- **THE HIGHEST LAYER IS THE FURTHEST BACK.** An object's layer is
  `10 - the byte at +3` of the create instruction, which the original hands the
  display list as a priority, and a HIGHER number is further away. Sorted the
  other way the backdrop is painted last and swallows everything in front of
  it. `BG/KICK`, the background of `12.4`, settles it: its second half is a
  full-screen fire at layer 10 with two dancers at 8 and 9, and painted the
  wrong way round the song loses both dancers behind a wall of flame - which is
  what the owner reported. Measured across the library with
  `tools/bm3fingerprint.py`: 42 of the 498 scenes render differently at the
  four sample instants, and the ones that do are the ones with something
  behind something else.
- **A RUN'S MEMBERS PAINT BACK TO FRONT.** `FUN_80009268` submits a run's
  records first to last, but the display list is consumed the other way, so the
  LAST record is the furthest back. This is measured, not read out of the
  display-list code, and the measurement is unambiguous: `MEM/BUS`'s run is
  three staggered copies of the bus followed by a plain brown swatch scaled to
  500%. Front to back the swatch is an opaque wall over the whole scene; back
  to front it is the ground the bus stands on. `MEM/GOHST`'s title card, the
  screen inside `MEM/CUTIE04`'s television and `BG/FASTPLAY`'s caption all come
  right with it and nothing came out worse.
  The object list agrees: `FUN_80008434` inserts at the head and `FUN_80009340`
  walks from there, so the NEWEST object is submitted first and ends up on top
  - which is what drawing objects oldest-first already does.

Measured after all of the above: **455 of the 498 scenes draw**, and the
remaining 43 are accounted for rather than broken.

**FORTY SCENES HAVE NO PROGRAM AT ALL.** Their script section is eight zero
bytes: `BG/DEMO`, `BG/DJKONAMI`, `BG/FASTPLAY`, every `CORE/MISS*` and the
`MEM/MISS*` set. There is nothing for the VM to run because the game itself
creates their objects - they are reaction and interface animations driven by
game code, not scene programs. A player built on the VM alone draws nothing
for them, correctly.

That leaves three, and all three draw at other moments: `MEM/KANBAN` between
one and nine seconds, `FINAL/V149_B` early, `FINAL/V149_D` around sixteen.
**So no scene that carries a program fails to draw.**

Two other counts worth keeping: 41 scenes have no anim table (a zero
`section[3]` is valid, not a broken file - the CORE clips are built from cells
alone), and every scene parses.

`FUN_80044bb0` dispatches through `-0x7fefc8e8` = `0x80103718`, which is past
the end of the 1 MiB RAM dump, so the live table itself still cannot be read.
It did not need to be: searching the dump for the four unexplained handler
addresses found all four sitting immediately below `0x800E5620`, which is where
the real table starts.

### STILL OPEN

- ~~The keyframe pool's base.~~ **SOLVED — the offsets are file-absolute.**
  See below.
- **Member type 3** calls a per-scene hook (`-0x7feb6680`) that the shipped
  data never installs; it is left undrawn.
- **The `seq` object** draws through the PARTS table, which is 20 zero bytes in
  489 of the 498 scenes.

## 8.2 HOW THIS IS TESTED WITHOUT LOOKING AT IT

Every decode fault in this port's history was found by looking at a picture and
noticing something. That does not scale to 498 scenes and it does not survive a
change made months later, so there are now three sweeps that do not need eyes.

**`tools/bm3audit.py <disc>` - the format, in half a second.** Walks every
thread of every scene with the real instruction lengths and reads every
keyframe track. Both come out at 100%: 5224 of 5224 walks reach an end opcode
and 29411 of 29411 tracks read cleanly. It is a second reading of THIS
DOCUMENT rather than a second call into `ez2/bm3.c`, so a disagreement is a
finding either way.

**`tools/bm3audit.py <disc> --selftest` - proof the numbers mean something.**
A check that reports 100% whatever it is fed is not a check. This re-runs the
sweep with each decode fault the port actually shipped put back, and fails
unless the rate collapses:

| what is put back | walks | tracks |
|------------------|------:|-------:|
| nothing (as shipped) | 100.0% | 100.0% |
| opcode table five slots late | 0.0% | 100.0% |
| opcode table five slots early | 60.8% | 100.0% |
| keyframe offsets read from `section[2]` | 100.0% | 32.7% |

Both live in the suite as `bm3_audit` and `bm3_audit_selftest`, run when
`BM3_LIBRARY` points at the disc.

**`tools/bm3fingerprint.py` - what changed, rather than what is right.**
Renders every scene at four moments and records the sprite count and a hash of
the frame. The numbers mean nothing on their own; the diff between two runs is
the product, and a change meant to touch one thing that moves eighty scenes has
said something no assertion would have. The sample times are deliberately not
whole seconds: most scenes loop once a second, so sampling at 1, 2, 3 catches
the same frame every time and a broken animation looks perfectly stable - which
is how `MEM/GRASS` hid six missing frames for a whole session.

**A sanitizer sweep** over all 498 scenes, played for 25 seconds each with hits
and misses (`-fsanitize=address,undefined`), reports nothing. It found two
shifts of a negative position key, which is undefined in C; they are multiplies
now.

**What none of this measures is FAITHFULNESS.** They catch faults; they cannot
tell you the picture matches the arcade. For that the real machine has to run,
and it now does: `tools/bm3oracle/run.sh probe` boots this disc in MAME
headlessly and reads the engine's state out of its memory. One command; it
converts the disk images the first time and reuses them after. Three things are
already settled by it.

**THE ADDRESS SPACE IS CONFIRMED.** The opcode dispatch table at `0x800e560c`
in the running machine begins with `0x80044dbc`, the thread terminator. The
whole opcode numbering in section 5 was derived from a RAM dump; this is the
same table read back out of the live game.

**THE BACKGROUND IS FULL SCREEN, WITH THE FIELD ON TOP.** A frame of the attract
demo shows the scene filling all 640x480 and the two note lanes, the effector
panels and the score plates drawn over it. That is what this port does.

**AND THE SCRIPTLESS SCENES REALLY ARE DRIVEN BY THE GAME.** Fingerprinting the
scenes loaded during the attract mode by their cell tables identifies one as
`BG/DEMO`, which is among the forty whose script section is eight zero bytes.
Its objects exist in the engine's list while no program is running, so a player
built on the VM alone is right to draw nothing for it.

**AND THE OBJECT TABLES AGREE.** This is the measurement the harness exists
for: read what the arcade's own engine created for a song's background, run the
same scene through `ez2/bm3.c`, and compare field by field.

| scene | the arcade's engine | this port |
|-------|--------------------|-----------|
| `MEM/HUNYAKO` | record 58, endframe 180, (0,0), scale 64x64, alpha 16 | record 58, endframe 180, (0,0), scale 64x64, alpha 16 |
| `BG/DJKONAMI` | record 6, endframe 20, (0,0), scale 64x64, alpha 16 | the same |
| `BG/DJKONAMI` | record 210, endframe 720, (0,70), scale 64x64, alpha 16 | the same |

Identify scenes by their CELL TABLE, not their anim table. Anim tables are
shared wholesale - the first sixteen records of 114 scenes are identical, being
the standard two-frame flipbook header - so an anim match means nothing. Cell
tables are near-unique: `MEM/HUNYAKO` has exactly one candidate on the disc.
Matching on anims first sent me chasing a disagreement in `COMMON/BALL` that
was only ever a misidentification.

**WHAT TOOK SIX RUNS TO SEE: THE MACHINE WANTS TWO COINS.** The screen says so -
`1P PLAY 2 coin(s)` - and with one coin in it sits on an option panel that
looks exactly like song select, where Start toggles `DOUBLE` and the pedal
toggles `TRANSLUCENT`. Every button theory was wrong; the machine was simply
never in credit.

### THE FRAME AN OBJECT IS DRAWN AT IS NOT THE ONE IT STORES

`FUN_80009340` takes a copy of the frame counter BEFORE it advances it and
hands that copy to the compositor, so the stored counter always runs one ahead
of the picture. Drawing with the stored value put every animation in the
library one frame early. 369 of the 498 scenes render differently once it is
right.

And a REVERSED object does not count down. The counter still climbs; the drawn
index is mirrored, `endframe - frame - 1`. That reaches the same pictures in
the opposite order while keeping one end-of-run test for both directions, and
a renderer that decrements instead shows a different frame every time.

Both came out of a frame-exact comparison against the running machine, and
neither is visible in a still - the picture is *a* frame of the right
animation either way.

**AND THERE IS NO DIMNESS DIFFERENCE**, which is what the comparison was
started to look into. Measured over the background area of a matched frame the
port is 2.8% BRIGHTER than the arcade, flat regions agree to within one level
of 255, and the disagreement is entirely the animation phase above. The
impression of dimness came from the side-by-side: an arcade frame carries the
play field's dark panels across the top and bottom and a note lane down each
side, which makes the whole thumbnail read darker than the background it is
covering.

**A caveat on the harness.** A snapshot taken in MAME's frame-done callback is
the frame just presented, while a memory read in the same callback is the state
after that frame's update. The two are one frame apart, so an object's stored
counter and the picture beside it do not correspond directly; expect the
pictures to line up one index away from where the arithmetic says.

### A MISS IS A NOTE THAT WENT UNHIT, AND NOTHING ELSE

What reaches the background is a mask of notes the player did not take
(`FUN_8007a638`'s third argument), and a miss RESTARTS the current group-3
thread - it does not advance it, which is the one place the miss stepper
differs from the hit stepper. A scene's reaction is usually full-screen, so
restarting it too often makes it flash instead of play.

`EZ2_J_FAIL` is a key pressed where no note was, and an instalment of a hold
let go. Both are EZ2 ideas that beatmania III has no notion of, and counting
them as misses fired the reaction several times a second.

### Two traps worth keeping

- **`ezDrawTex` does not bind.** It supplies the quad and the atlas UVs and
  nothing else, so an unbound draw comes out as a solid white rectangle -
  with a perfectly correct silhouette, position and size, which makes it look
  like a texture-decode bug rather than a missing `ezBindTexture`.
- **A screenshot belongs before `ezPresent`, not after.** The swap leaves the
  back buffer undefined, so a shot taken after it is black however much was
  drawn. Every other path in `ez2bga` already did it in that order.

## 8.3 THE BACKGROUND CHANGES SEVERAL TIMES A SONG - AND THIS PORT NEVER SWITCHES IT

A song does not have *a* background. 274 of the 312 song-table entries carry a
SCHEDULE instead of a scene path, and the engine walks it as the measure counter
climbs, throwing the current background away and picking a new one each time it
passes an entry. `RUGGED ASH` changes at measures 0, 9, 17, 24, 34 and 44;
`I LIVE JUST 4U` changes every four bars, seven times. This port picks one scene
per song at import and shows it from beginning to end, which is the whole of the
owner's report that "most songs never change from the first scene they load".

It also explains the other half of that report. `BRILLIANT 2U` draws `MEM/TOTAL`,
a mosaic that tiles one animated cell at two scales - authored, and verified
member by member: every nested instance draws exactly one cell, the right one
for its frame. It only looks like "all of its scenes at once" because it is on
screen for four minutes when the arcade would have replaced it after eight bars.

**The song-table entry.** The BGA sub-record sits at `entry + 0x20`
(`TABLE_BASE - 8 + n * 0x3c + 0x20`, the numbering `bm3extract.py` already uses):

| offset | meaning |
|-------:|---------|
| `+0x00` | the authored scene path, or zero - 38 songs |
| `+0x04` | the CHANGE SCHEDULE, or zero - the other 274 |
| `+0x08`, `+0x0c` | a movie, checked before either |
| `+0x10` | the selector struct `FUN_80079b04` reads |

**The schedule** is a list of 8-byte records, `{s16 measure, u16 selector, u16,
u16}`, ending at a negative measure. `FUN_8007a700` compares the running measure
against the head and `FUN_80079ed0` consumes one entry (`ptr += 8`), stops the
current scene, advances a FOUR-SLOT VRAM rotation, starts the next and picks the
one after that.

**WHERE THE SCHEDULES LIVE, AND WHY NOTHING KNEW ABOUT THEM.** At
`0x801089ac..0x8010cf84` - immediately past the end of the 1 MiB RAM dump every
other finding in this document came from, and empty at boot because they are
loaded with the song. `tools/bm3oracle/run.sh schedrun` dumps the region out of
the running machine while a song plays, which is the only way anything here has
seen them.

**The pool** is 123 entries at `0x8007a85c`, each `{char *path, u16 intensity,
u16 mask}` with intensity 1..4. `FUN_80079b04` keeps an entry when
`mask & (selector & 0xff)` is set, when its intensity falls in the band the
selector's bits choose - `0x2000` gives 1..1, `0x4000` gives 1..2, neither gives
2..4 - and when bits `0x100` and `0x200` match exactly. A used scene is marked so
the same one is not handed out twice.

**BUILT.** Three pieces:

`tools/bm3sched.py` reads the pool out of the executable and the schedules out
of a dump taken from the running machine, and writes both as JSON.
`tools/bm3install.py --schedules` resolves each change to a scene - the named
one for a zero selector, otherwise a stable pick from the eligible set, skipping
anything that draws nothing and not repeating one within a song - installs each
into `bga0/`, `bga1/`, ... inside the package, and writes
`[Bga] Scenes = <when>:<path> ...`. `ez2_bga_add_change` takes them, and
`ez2_bga_draw` swaps as each one comes due.

**AND `<when>` IS A TIME, NOT A MEASURE - BARS ARE NOT EVENLY SPACED.** The
schedule counts measures and the port used to place them by dividing the
elapsed time by one bar of the header BPM. That is only the truth on a song
whose tempo never moves. bmson carries the bar lines one at a time in `lines`,
and on `The Least 100 sec` there are **109 of them, from 0.1 to 4 beats long**:
its last change came out twenty seconds late and two of them fell past the end
of the music, so they never happened at all. Swept over the bank, **15 of the
241 scheduled songs were more than two seconds out and three had a change past
the end**, the worst by 34 seconds on a 68-second song.

So the importer times every measure against the song's own bar lines
(`bmson2ez.bar_line_seconds`) and writes seconds with a trailing `s` -
`28.915s:bga3/INDEX.IDX`. `ez2/usersongs.c` reads both spellings and
`ez2_usersong_scene.seconds` is negative when the entry gave a measure, which
is what every package written before 2026-09-15 carries; play.c then falls back
to the old multiply and says so on the console. **An installed bank is brought
up to date by re-running `bm3install.py --schedules`** - it re-resolves and
re-installs the scenes over the existing packages and rewrites the line, in
minutes rather than the hours a full `bm3import.py` costs. A measure past the
last bar line - the bmson stops listing bars where the chart stops, and a few
songs schedule a change beyond that - is extrapolated from the last spacing
rather than left in the other unit.

**AND A CHANGE AT MEASURE m LANDS ON THE m-TH BAR LINE, NOT BAR LINE m**
(owner report 2026-10-10: "the scenes change one measure too late"). Read out
of the executable: the counter at `0x80103674` is set to ZERO when a song
starts (`li r11,0; sth r11,0x3674(r12)` @`0x8003b0a8`), and the measure event
(type `0xc` in the chart's event loop) does `++count` FIRST and then calls
`FUN_8007a700(count)`, which fires the head of the schedule when
`head.measure <= count`. So the first bar line makes the count 1, and measure
`m` comes due on the m-th line - counting the first as one. The importer
indexed `lines[m]`, a whole bar late on every song whose first line is at 0
(all but one: `Tokyo European Espresso` has none there, and the line the old
code invented at 0 happened to make it right). Two more details of the same
walk: the schedule's FIRST entry is consumed at load (`FUN_80079d24` picks it
before play), so it is up from the start whatever measure it names; and one
measure event fires at most ONE entry, so two due on the same bar go a bar
apart. `bm3install.fire_times` replays exactly that, and
`bm3install.py --schedules FILE --retime` re-times an installed bank IN PLACE -
the scenes stay as they were picked, only the times move. 1,819 changes over
the 241 scheduled songs moved, every one matched back to its schedule entry.

**AND THE SAME COUNT DRIVES THE INSIDE OF A SCENE - and a scene's clock starts
when it comes in** (owner report 2026-10-10, against an arcade recording of
`Rest my mind`: "the switch from the monkey on a bike to the face is at 23
seconds, not 25; at 43 the woman should start moving, ours arrives at 46").
Two faults, both visible only next to the real game:

- A scene's segment playlist advances when `until <= count`
  (`FUN_80043968`), and the count it is handed is the SONG'S measure count -
  the very `count` the event loop just incremented (`FUN_8007a700` calls it
  before looking at the schedule). The port handed it `floor(t / bar)` from
  the scene's own start, which is 0 on the first bar line where the arcade
  says 1: every segment one bar late. BG/HIPHOP's segments end at 6, 10, 18,
  26, 31, which is 12.70, 22.86, 43.17, 63.49 and 76.19 s at the song's true
  94.5 BPM - the owner's 23 and 43 exactly - where the port drew them at
  25.40 and 45.71. And it was a FIXED bar at the header BPM, so a song whose
  bars are not one length drifted further. `ez2_bga_set_bar_times` now hands
  the scene the chart's own bar lines (the ones the field draws), and
  `measure_at` counts them.
- A scheduled scene was drawn on the SONG'S clock, so one that came in at
  30 s was run through 30 s of its program in its first frame: it arrived
  half-way through, its setup already over. `MEM/KANBAN` builds its tile wall
  one tile at a time from empty in the arcade; the port showed it eight tiles
  in, 0.05 s after the change. `ez2_bm3_scene_set_origin` starts a scene's
  clock at the change's scheduled time, and the bar that brought it in is not
  handed to it again (the arcade counts the measure first, then swaps).

Two things fall out of timing them properly. **Consecutive changes to the same
scene are one change**: the schedules name a path again at the next measure or
two - `The Least 100 sec` names one at measures 2, 10 and 19 - and once those
land 0.2 seconds apart, re-opening the scene means three full page loads that
each take longer than the gap. `bm3install.schedule_line` keeps the first.
**And the first change is the scene already open**, because `Scene` is written
from it; play.c skips a leading entry that names what it has just opened rather
than loading it twice.

**AND "SKIPPING ANYTHING THAT DRAWS NOTHING" IS FOR THE POOL ONLY.** The
alive-list veto in `resolve_schedule` was applied to every candidate, a NAMED
scene included - and a named change has no alternative to fall back to, so
vetoing it does not substitute anything, it deletes the change. `The Least 100
sec` names `FINAL/V149_A..D`, none of which is in the generic pool, and all ten
of its named changes were being dropped; across the bank the veto was silently
deleting **695 of 2,090 changes** (5.8 a song instead of 8.7). The filter now
applies only where there is a pool to pick from.

**A CHANGE COSTS NOTHING AT THE MOMENT IT HAPPENS.** A scene is a hundred
milliseconds or more to open - four megabytes of LZSS to inflate, convert and
upload per page - and a song does this up to thirty-one times, so the next scene
is opened the moment the current one starts and its pages are brought in ONE PER
FRAME (`ez2_bm3_scene_open_deferred` / `..._load_step`), the same way this file
already prefetches a `.str` record's textures. The swap itself is a pointer, and
it is held back until the new scene is whole: a background with holes in it is
worse than the old one staying a moment longer.

Measured on `RUGGED ASH`: six backgrounds, changing at measures 0, 9, 17, 24, 34
and 44. `ez2bga --changes 0:a,8:b --bar-seconds S --trace` drives the mechanism
without a song (and `--changes 2.25s:b` the timed spelling); the `bm3_change`
and `bm3_change_timed` ctests hold both. In a real run,
`EZ2_BGA_TRACE=1 ez2play ...` prints each change as it lands.

## 9. The songs - the BM3 bank on the wheel

`tools/bm3import.py` puts the whole set on the select strip in its own **BM3**
bank, beside CUSTOM and DJM, each song carrying the background above.

```bash
python3 tools/bm3import.py --extract /path/BM3-extract \
                           --root "$EZ2_ROOT" \
                           --out ~/.config/ez2port/songs
```

**`--out` MUST BE THE DIRECTORY THE GAME ACTUALLY READS**, which is the config
directory's `songs/` - `~/.config/ez2port/songs` on this machine - because
`ez2port.sh` passes no `--songs` and `main.c` then falls back to
`ez2_cfgdir()/songs` (usersongs.h). Importing into the repository's
`userdata/songs` puts 7.4 GB somewhere the game never looks and the bank
simply does not appear. If the packages are already elsewhere, symlinking each
one into the config directory works - `ez2_vfs_subdirs` stats rather than
reading `d_type`, so a linked package folder is found normally.

And rebuild `build/`, which is what `ez2port.sh` launches: `check.sh` builds
`build-check/` instead, so a suite run leaves the launcher's binary stale.
The script warns, but the warning goes to a notification when it is started
from a desktop entry.

It writes one route-3 package per song (BMSON.md section 7) through
`bmson2ez.py`, then stamps `Category = BM3` and `[Bga] Scene`.

**Modes.** The set is single-play and double-play only, so:

| beatmania III | port mode |
|---|---|
| single play (619 charts) | StreetMix, 5K Standard |
| double play (568 charts) | ClubMix, 10K Standard |

The source's own `mode_hint` is overridden. The extractor tags a single-play
chart `ez2-5k-scratch` whenever it has no pedal, which is 612 of the 619 - only
the rare "Foot ver." charts use one - so following the hint would strand
almost the entire set in ScratchMix. Which mode a chart is *played* in is a
choice about this wheel, not a property of the data.

**Tiers are assigned, not read.** Every chart calls itself just "SP" or "DP",
so all four of a song's would land on NM and overwrite each other. Within a
song and a mode the charts are sorted by their own level and given NM, HD,
SHD, EX in order. That fits exactly: no song in the set has more than four
charts in either mode (the distribution tops out at 4 SP and 4 DP).

**Alternates are skipped.** 34 song-table entries are a second chart-set for a
title already listed, which the extractor named `"<title> (2)"`. Dropping them
leaves 269 songs.

**Backgrounds.** These animate only while you play - see "a beatmania
background is played, not watched" above. 28 songs name their own scene; the
other 241 get a generic one
from the `MEM/`/`COMMON/`/`RND_UK/` pool, chosen by a stable hash of the song
key so it never changes between runs - the original picks at random from a
123-entry table (FUN_80079b04), which this reads off the disc instead of
copying out of the executable. The scene files are symlinked, not copied,
because one scene is a few megabytes and is shared by many songs (`--copy-bga`
for a self-contained tree).

**The bank.** `EZ2_SONGDB_BM3` (`ez2/songdb.h`) is group index 49, one past
DJM; `song.ini`'s `Category = BM3` names it, `tools/ez2play/select.c` draws the
label, and the strip runs as far as the last bank this mode actually has songs
in. A `System\SongSelect\Sortimage\category_50.bmp` overrides the rendered
label if you would rather draw one.

**MOST SCENES ON THE DISC ARE NOT BACKGROUNDS, and picking one is the whole
game.** The folders hold reaction clips beside them - every `CORE/` one, and
`MEM/MISS1..11` - which draw *nothing* until you miss and then play a failure
animation. Hand a song one of those and it sits black through the whole chart
and flashes something broken-looking when you drop a note. That is what a
scan-everything pool produces, and it is what `CORE/CORE20_B` did to
"321 STARS".

The test that separates them is **what a scene does under ordinary play, which
is mostly hits** - not whether it ever draws at all:

```bash
for f in $(find /path/BM3-extract/cd -name 'INDEX*.IDX'); do
    ok=0
    for t in 3 7 12 18; do
        n=$(ez2bga "$f" --at $t --beat 18 | grep -o '[0-9]* sprites')
        [ "${n%% *}" -gt 0 ] && ok=$((ok+1))
    done
    [ $ok -ge 3 ] && echo "$f"
done > pool.txt        # 51 scenes; drop ENDING/ and 44 remain
python3 tools/bm3install.py --extract /path/BM3-extract \
        --songs "$HOME/.config/ez2port/songs" --pool-list pool.txt
```

That pool is the arcade's own visualisers - `MEM/NEON`, `TECHNO01`, `SAIKE01`,
`SURF02`, the `BG/` genre backgrounds, `COMMON/` and `MIZ/` - and it puts
**254 of 269 songs** on a background that stays alive while you play. The
other 15 are songs whose *own* authored scene is sparse under hits;
`--replace-silent` swaps those for a pool one too, trading fidelity for a
picture.

**As imported:** 269 songs, 265 in StreetMix and 248 in ClubMix, 7.4 GB.

**The bar clock.** A scene's program is authored bar by bar, so
`ez2_bga_set_bar_seconds` hands it the song's own tempo (four beats at the
chart's BPM) in `tools/ez2play/play.c`. Without it the animation drifts away
from the music.

## 10. Reference index (all in `../../BM3-extract/`)

- `bm3idx.py` — the analyzer: parses every section and disassembles the
  bytecode. `python3 bm3idx.py cd/BG/GIRL/INDEX.IDX`.
- `bm3render.py` — the phase 1–3 reader and static compositor. `Scene(dir)`
  exposes `cells`, `anim(i)`, `runs()`, `run_starts()`, `anim_id_to_index(id)`,
  `cell_image(i)`, `draw_run(start, t)` and `draw_run_obj(...)`.
- `bm3vm.py` — **the VM**. `VM(scene)` holds the threads, variables and objects;
  `vm.tick()` is one 60 Hz frame, `vm.bar(n)` advances the segment playlist, and
  `bm3vm.render(scene, vm)` composites the live objects. `bm3vm.run(scene, vm,
  frames, frames_per_measure)` drives both clocks.
- `gcz2png.py` — GCZ → PNG, whole-library. Proven.
- `vm_ops.c` — all 60 opcode handlers, decompiled.
- `refs.c`, `funcs_at.c` — the loader and object-system functions.
- `k057714.cpp`, `rf5c400.cpp` — MAME GCU (video) and SPU (audio) references.
- `bm3.py`, `bm3extract.py` — the chart/keysound/song-table extractor (a
  separate, already-working pipeline; charts land as bmson).
