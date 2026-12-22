# The cabinet's lamps

The input side of the same job is `BINDINGS.md`; the two share a device-key
vocabulary and a config directory on purpose.

Built 2026-08-31. The activation logic is transcribed from the reconstruction's
own matched functions - every constant below is followed by the address it came
from - and the binding layer is deliberately shaped like 2EZConfig's, so a
person who has already mapped their board there does not map it again.

---

## 0. The short answer

| | |
| --- | --- |
| how many lamps | **32 output channels**, in four bytes at ports `0x100`..`0x103` |
| what lights them | two things: slots **routed** to a channel, and screens setting one **outright** |
| where the model lives | `ez2/lamps.[ch]` - no dependencies, tested with nothing plugged in |
| where the bindings live | `~/.config/ez2port/lights.ini`, `ez2/lampcfg.[ch]` |
| what writes them | `platform/common/ezlight.c`, over SDL3's hidapi |
| the numbering | **2EZConfig's**, on purpose - see part 4 |
| the tool | `ez2lights --list` / `--walk` / `--bind` |

A machine with no lighting board is the normal case and is not an error. The
model runs either way; nothing is written and nothing complains.

---

## 1. Thirty-two channels, four ports

`tick @0x40cc90` ends every engine tick with four `_outp`s:

    one write per byte of `flags`, to ports 0x100, 0x101, 0x102 and 0x103,
    when the I/O board was found

`flags[4]` is at `Obj40C180+0x420274`, and `setOutput @0x40c780` does the
division that says what a channel is:

    byte = channel / 8, bit = channel % 8; set or cleared

So **channel `c` is bit `c % 8` of port `0x100 + c / 8`**, and there are 32 of
them. That is the whole hardware model; the rest is which channel is which lamp
and what turns it on.

## 2. Which channel is which lamp

The names are 2EZConfig's (`src/common/include/game_defs.h`, whose DJ output
tables decode the same four ports bit for bit). Every one is confirmed by a
call site in the reconstruction, which is the part worth having - the two
projects derived this independently and agree.

| channel | port | bit | lamp | the call site that proves it |
| --- | --- | --- | --- | --- |
| 0..3 | 0x100 | 0..3 | Red L/R, Blue L/R | `TestLighting::setLamps @0x475dd0` lights them one at a time; `MainGameDirector` clears all four on entry (three sites) |
| 4 | 0x100 | 4 | Neons | `gfupdate2` / `catchupdate2` / `ez2djupdate2` pulse it |
| 8, 9 | 0x101 | 0, 1 | P1 / P2 START | `updateStartLamps @0x44b2c0` |
| 0xa..0xd | 0x101 | 2..5 | Effector 1..4 | `m4189e0 @0x4189e0` routes slots 6..9 to them |
| 0x10..0x14 | 0x102 | 0..4 | P1 key 1..5 | `m418a50 @0x418a50`, `setPlayerLamps @0x41bd20` |
| 0x15 | 0x102 | 5 | P1 turntable | both scratch slots route to it |
| 0x18..0x1c | 0x103 | 0..4 | P2 key 1..5 | `m418af0 @0x418af0`, `routeOutputs @0x418c10` |
| 0x1d | 0x103 | 5 | P2 turntable | likewise |

**The "effector" lamps are the sixth and seventh key lamps.** 2EZConfig names
0xa..0xd after the physical row of buttons above the keys; the game lights them
as the extra key lamps of a 7-key layout. Both are true of the same four lamps,
and the game's own data says so twice: the shipped `.gds` descriptors give key
six of player one the cabinet code **6** and key seven the code **7**
(`ez2/gds.h`), which is exactly the slot range `m4189e0` routes, and
`setPlayerLamps`' 7-key arm hands player one lamps 0xa and 0xb and player two
0xc and 0xd.

Bits 6 and 7 of words 2 and 3 - channels 0x16, 0x17, 0x1e, 0x1f - are raised by
`resetInputState @0x40c820` and by nothing else in the game. They are not in
2EZConfig's table either. `ez2_lamps_reset` reproduces them rather than
deciding they are dead.

## 3. What lights a lamp

### 3a. Routing: a lamp follows a button, with no screen code involved

Each of the 26 input slots `bindButtons @0x418c90` creates carries a `channel`
field, and `applyOutputs @0x40c940` resolves the whole table once a tick:

* a slot in state **2 or 3** (just pressed / held) **drives** its channel and
  **claims** it, so a later slot cannot pull it down;
* a slot in state **0 or 1** (up / just released) **releases** the channel, but
  only while nothing has claimed it - and does **not** claim it itself;
* channel `-1` is skipped.

That asymmetry is load-bearing, not incidental. `m418a50` gives slots `0x0f`
**and** `0x10` the same channel `0x15`: the turntable's two directions share one
lamp, and either alone must light it. Simplify the claim away and the second
slot turns the lamp off in the same tick the first turned it on.

The five routing functions, all reproduced in `ez2_lamps_route`:

| function | slots | channels |
| --- | --- | --- |
| `m4189e0 @0x4189e0` | 6..9 | 0x0a..0x0d |
| `m418a50 @0x418a50` | 0x0a..0x10 | 0x10..0x15, **0x15 twice** |
| `m418af0 @0x418af0` | 0x12..0x18 | 0x18..0x1d, **0x1d twice** |
| `m418b90 @0x418b90` | 0x0a..0x0e | 0x10..0x14 (keys only) |
| `routeOutputs @0x418c10` | 0x12..0x16 | 0x18..0x1c (keys only) |

Routing is set at stage setup and undone at teardown - it is a state change,
not something re-decided every tick.

### 3b. Screens setting a lamp outright

| screen | what it runs |
| --- | --- |
| mode select | `blinkAlternateLamps @0x44b330` - every other key lamp, **15 frames on of 30**, occupied seats only, the 0xa..0xd bank held down throughout. Only `modeselectupdate2.cpp:74` calls it; the title does not |
| title | `TitleDirector::tickLamps @0x44e050` - with no seat taken, a walk on a **148 BPM beat** (`TitleSong::step @0x44deb0` raises the strobe every 405.4054 ms from the moment the title is built; decomp dbfae60): each beat lights the NEON for 8 frames, and as it goes out the step moves - two beats a picture, the four effector lamps / player one's row / player two's row / all sixteen, then round again. The first frame with a coin in (`m_restart == 1`) restarts the walk. Until 2026-10-01 the port held the first picture, because the strobe's writer was not yet found. From the START press that takes a seat (`m44dec0`, `m_attract = 1`) every lamp flashes on an **11-frame cycle, 6 dark / 5 lit**. The port ran the mode select's blink here until 2026-09-05 |
| song select | keys **2 and 4 follow their buttons** for a joined seat (`inputRubyMix @0x43b8d0` and every mode handler: `getState(0xb) == 3 -> setOutput(0x11, 1)`, else 0) on top of the blink below |
| song select | `SongSelectDirector::update2 @0x446540` - a **different** blink: **30 of 60**, no shared bank, and ClubMix / SpaceMix / 10RadioMix / 14RadioMix light both rows whether or not each seat is occupied |
| song select | the effector row shows the options (`ez2_lamps_select_fx`): layer down, effector 1 blinks 30 of 60; layer up, it is lit, and 2..4 are lit for an option that is set and blink for one that is not; closing flashes all four three times in 15 ticks. CV2Mix lights its four dials instead |
| channel select | the song select's blink and effector row - it is the same screen in the original. Keys 2 and 4 do not follow their buttons in the four radio modes, and 10RadioMix leaves the effector row alone while the option layer is shut (no idle blink, no closing flash) |
| in game | the four both-panel modes arm **both** rows' routing whoever is seated (`update2 @0x4249e0`); the lamps follow the physical buttons, whichever seat was taken |
| title, select | `updateStartLamps @0x44b2c0` - with enough credit a START lamp lights for a seat that has **not** joined. It is an invitation, so the sense is inverted |
| in game | `BattleMode::update2 @0x41c660` - a 60-tick counter driving `setPlayerLamps` on below 40 and off from 40 |
| operator LIGHTING TEST | `TestLighting @0x476020` - the neon on one row, the four cabinet lamps as a five-way pick on another (`setLamps @0x475dd0`, whose table is `{-1, 0, 1, 2, 3}`), and the ctor arms all three routing groups so every key lamp follows its button |
| every teardown | `setFlags(0)` - which writes **7** to each word when on, not 0xff |

`setPlayerLamps @0x41bd20` is the per-mode shape, and it cross-validates the
mode table exactly:

* modes 4, 5, 8, 9 (**ClubMix, SpaceMix, 10RadioMix, 14RadioMix**) light both
  rows unconditionally - the same four modes the select screen's blink tests by
  name, which is a good sign both readings are right;
* modes 0, 1, 2, 6, 10, 11 light an occupied row only, and **mode 0 - 5KeyMix -
  holds the turntable lamp back**, which is correct: 5KeyMix has no turntable;
* modes 3 and 7 (**7StreetMix, RadioMix**) add two of the shared bank to each
  row - a 7-key layout;
* mode 12 (CV2Mix) falls through and the lamps are left alone.

## 4. The bindings, and why they are 2EZConfig's

2EZConfig binds a light to a **device** and an **output index** on it:

    (a quoted block of the reconstruction is left out of this copy)

where `outputIdx` is the flat position over the device's HID output controls -
`HidP_GetButtonCaps(HidP_Output, ...)` first, ranges expanded, then
`HidP_GetValueCaps(HidP_Output, ...)`:

    outputIdx <  buttonCount  ->  buttonOutputStates[outputIdx]
    outputIdx >= buttonCount  ->  valueOutputStates[outputIdx - buttonCount]

**The port uses the same numbering, and that is the point.** An output index is
what a person works out by watching their cabinet, one lamp at a time; making
them do it twice would be the whole cost of the feature. There is no `HidP_` on
Linux, so `ez2/hidout.c` parses the report descriptor itself and produces that
same flat order - one-bit controls as buttons, wider ones as values after them,
usage ranges enumerated, constant padding skipped but still occupying bits. It
is not a general HID stack; it exists to agree with 2EZConfig about what
"output 3" means. `tests/test_lamps.c` checks it against three descriptors,
including the awkward one (an input item, padding, buttons and an 8-bit
intensity in one report).

Two things differ, both deliberate:

* **the device key.** A Windows device path is meaningless here, is not stable
  across a reboot on Linux either, and cannot be typed. `lights.ini` uses
  `vid:pid` - what `lsusb` prints - with a `#n` suffix for the n-th identical
  board;
* **`;` is the only comment marker.** `keys.ini` also takes `#`; this file
  cannot, because `#` is part of the device key. Taking it as a comment would
  turn `0810:e501#1, 16` into a binding on the *first* board of that make - a
  binding that parses cleanly and drives the wrong lamp, which is the one
  failure this format exists to avoid.

The file:

    [Lights]
    ; <light name> = <vid:pid>[#n], <output index>
    P1 1         = 0810:e501, 0
    P1 Turntable = 0810:e501, 5
    Neons        = 0810:e501, 16

An unknown light name is reported by line number, not guessed at.

## 5. Mapping a board

    ez2lights --list          what is plugged in, and every output on it
    ez2lights --walk          flash each output in turn - watch the cabinet
    ez2lights --bind "P1 1" 0810:e501 0
    ez2lights --check         which bindings resolve to real hardware
    ez2lights --lamps         the lamp names, and the game channel each one is

`--walk` is the fast way: it prints an output's number and label, flushes, then
lights it, so what you read and what you see happen together.

**Writing to a HID device needs permission.** On a stock Linux desktop
`/dev/hidraw*` is root-only, so an unprivileged run finds the board, cannot open
it, and says so - naming the vid:pid, because from the outside "cannot open" and
"no board" look identical. A udev rule is the fix.

## 6. Where it runs from

`scene/lights.c` is the one file that knows the model, the bindings and the
hardware; a screen calls `lights_frame(shape, mode_name)` once a frame and
`lights_off()` on the way in and out. In `tools/ez2play.c` that is the title,
the mode select, the song select, the play loop and the operator's **LIGHTING
TEST** page (`ez2play --test`, row 3 - the row that was visible and unserved
until the lamps existed). Every other screen is dark, which is what the
original's teardowns do.

The four port bytes also go out through `ezCabinetWrite(0x100 + i, ...)` - the
seam declared for exactly this and stubbed as "no board" since it was written.
On a PC that costs four calls into a stub. It is there because it is the one
path a real I/O board would arrive on.

### The one place the port's channels are not the cabinet's slots

Routed lamps follow **slots** - the 26 entries `bindButtons` creates, numbered
the way the `.gds` files number them. The port's `EZ_IN_*` enum is a different
numbering, and in one place a different *shape*: the four buttons above the keys
are exposed twice, as `EZ_IN_KEY6/KEY7` and as `EZ_IN_EFFECT1..4`. They are the
same four physical buttons, so `scene/lights.c` ORs each pair. Anything else
would leave a lamp dark under a pressed button.

## 7. What is not done

* **The credit model is `ez2/credit.[ch]`** (2026-09-03). `updateStartLamps`
  compares `Obj40C180`'s `have` against its `need`, and `lights_frame` now
  hands it `ez2_credit_enough` - always true at `need == 0` (free play), which
  is what a free-play cabinet shows.
* **Not tested against a real board.** There is no lighting hardware on the
  machine this was written on. The model, the binding file and the report
  builder are covered by `tests/test_lamps.c` (82 checks, no device touched);
  the device layer - enumeration, opening, writing - has been exercised only to
  the point of correctly reporting that nothing is plugged in. **The first
  person with a board should run `ez2lights --walk` before anything else.**
* **`ezCabinetRead` is still a stub**, so nothing feeds the slot trackers from a
  real I/O board; they are fed from the port's keyboard input. That is the input
  side of the same seam and is a separate job.
* **Nothing yet found lights the four cabinet lamps during PLAY.** The
  operator's LIGHTING TEST page lights them one at a time (`setLamps
  @0x475dd0`) and `MainGameDirector` clears all four on entry, but no
  reconstructed function sets them while a stage runs. Whatever drives the
  marquee - if anything does - is in a function not reconstructed yet, so the
  port drives them only from the test page.
