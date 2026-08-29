# Requests from the port session to the decomp session

The port must not edit `src/` or `include/` (see `OWNERSHIP.md`). When it needs
a change there, append an entry here and the decomp session makes it and
re-verifies with reccmp.

## Format

    ### <what is needed>
    - **why**: what breaks without it
    - **evidence**: an address whose disassembly proves the change is right
    - **status**: open / done (commit)

Evidence is not optional. "The port would be tidier" is not a reason to touch a
verified layout; "function 0x4xxxxx reads +0x18 as a float, so the `int` there
is wrong" is.

---

### Read `Obj4323C0::drawOne` (the select left rail's marker draw)

- **why**: the port's select screen has every M1 piece except the left rail
  `m438d30` @0x438d30, which hands each visible entry to `drawOne` at x=76.5
  with a banded y and brightness. Without knowing what one marker draws, the
  rail cannot be rendered.
- **evidence**: the call sites inside `m438d30` (src/songselectpage.cpp);
  the vtable/class of Obj4323C0 names the body.
- **status**: open

### The disc pulse globals' writer (g_37dcf30 / g_37dcf34 / g_37dcf38)

- **why**: the focused disc's draws size themselves `g_37dcf38 + s` and
  nudge by the other two (m431ae0). The port takes all three as zero, so
  the focus has no heartbeat. Whatever animates them is unreconstructed.
- **evidence**: the three globals' writers in `.text` (readers are in
  m431ae0 @0x431ae0 and m4394e0 @0x4394e0).
- **status**: open

### What consumes the eased angle pair at +0x20c0d4 / +0x20c0d8

- **why**: every input handler steps the target by 2π/count and eases the
  angle a third per tick, and nothing reconstructed reads either field. The
  port reproduces the arithmetic but drives nothing with it.
- **evidence**: the fields' readers in `.text` outside the input handlers.
- **status**: open

### The EZ2DJ 1st background format's PLAYER

- **why**: the parser is done in the port (12/12 shipped headerless `.scr`
  walk clean) but the runtime that consumes the parsed table at +0x102138 -
  what the two per-frame words mean, how the cursor at +0x103538 advances -
  is unreconstructed, so those songs keep the legacy playback path.
- **evidence**: the readers of +0x102138 / +0x103538 in the BackGround
  classes (the parser is @0x41b0c0 / @0x46b0e0, src/bgparse1st.cpp).
- **status**: open

---

## Observations for the decomp side (not requests — no layout change asked)

### 2026-08-16 — what the live trace says about the hold family in `src/holdtick.cpp`

- **`oracle-30912708.trace` is *theboy* 5KeyMix nm** (31 holds; record
  lengths 48/96/144/192, four/nine/nine/nine of them). It carries **309**
  hold-pump sink calls (`ret 0x42fba6`, all `grade 5, count 1, flag 1`) and
  **none at all** from the tick @0x42f4e0. 4·3 + 9·7 + 9·11 + 9·15 = 309, so
  `Obj422DD0`'s slot-8 `buf[2]` is the **beat** (48 chart ticks / 192 song
  ticks), the step is `beat/4`, the length divided is the RECORD's (biased by
  6), and the count really is `length/step − 1`. That settles the unit
  question at the end of `docs/PORT-DELTAS.md`. The game's own note total
  (+0xe105bc) came out as 551 = 242 heads + 309 instalments.
- **The pump owns the held frames.** Read literally, the poller @0x41fb20
  calls the tick @0x42f4e0 on any lane whose key state did not change since
  the last frame (`cmp (%ebp),%esi; jne` at 0x41fe0c → 0x430970 only on a
  change), which would run the tick during a steady hold as well; the trace
  shows it never pays there. Whatever the mechanism, the port models held →
  pump, released → tick. ~~Worth a look if 0x41fb20 is ever reconstructed.~~
  **SETTLED (2026-08-29, from `src/ez2djinput.cpp`)**: the sweep that charges
  the tick on unmoved keys is the SUSTAINED variant `m420130` @0x420130, and
  the caller @0x424f6a selects it only when `g_1b5f2e0` (autoplay) is up; the
  plain sweep reports edges only. So held → pump in normal play is the code's
  own behaviour, not just the trace's - the port's model stands.
- **One correction to the reading of the commit @0x42fd90:** the
  below-threshold press branch at **0x42ff5a never clears `pay`** — only the
  above-threshold branch does (0x42fe73, restored at 0x42ff4d). The recon's
  `pay = 0;` at the top of that `else` is not in the binary; a hold head under
  `Panel+0x38` commits like a tap. And the release average is confirmed dead:
  `pay` cleared at 0x4300f1, gate at 0x43014e, no `flag = 0` commit in 778
  live events across both traces.
- **`PlayerSlot::m42f2d0` @0x42f2d0 (a spine STUB) is the per-track NOTE
  COUNTER** that `sumTracks` @0x42f480 feeds into `noteCount` (+0xe105bc; the
  caller at 0x430940 then stores `noteCount * 300` into +0x3c8 = the maximum).
  Read for the port (`ez2_note_counted` in `port/ez2/score.c`): walk the
  track's records through the chart object's slots 11/12 (`*0x2c` first,
  `*0x30` next, with `push 1` and two out-buffers); per type-1 record count the
  head unless kind ∈ 9..12 (0x42f33d); kinds 7..12 add no instalments; mix
  style 7 / negative option / kind 6 → 0x42f443: +1 only for a kind-6 hold
  (`width > 6`); otherwise a hold adds `width / step − 1` clamped up to 1 with
  the COUNTER's own ladder — 1: /2, 2: /8, 3: /16, **4: /32** (0x42f402), else
  /4 — which disagrees with @0x42fbf0's on kinds 4/5. Frame 0xd0, five
  0x20-byte query buffers, `ret 4`. `noteCount` = 551 for theboy 5KeyMix nm.
- **The Judge's expiry scan @0x426ab0** (~~unreconstructed~~ — now
  `Judge::tick` in `src/judge.cpp`; the port's reading below was verified
  against it line for line on 2026-08-29, nothing to change, see the note at
  `EZ2_JUDGE_UNHIT` in `ez2/score.h`) is where a note
  nobody pressed becomes a MISS: per lane cursor it fetches the record (slots
  11/12 of the chart object at Judge+0x24dc), and once `now > start + window
  + 1` (window = `lane[-0xc]` or `lane[-0x18]` by `g_1b2ef1c`; a lane whose
  `[-0x58]` flag is 1 grades 5 at `start` instead - autoplay) it stamps the
  state's f7, calls `setState` (slot 18) and then **`sink2->v0(&sound, grade,
  1)`** - the director's second sink @0x4202f0, which forwards to the keys
  commit @0x42fd90 with `flag = 1`, i.e. the PRESS path. So a missed hold
  head starts a hold at grade 1 through @0x42fbf0 (below-threshold branch),
  and the tick @0x42f4e0 then pays MISS per instalment. A second block fires
  at `start + width - 1` for a hold whose f8 is still 0: `sink2->v0(&sound,
  5, 0)` - a KOOL RELEASE commit with `flag = 0`, which the commit drops for a
  booked hold (`snd[lane].id != -1`) and otherwise runs with grade forced to
  0 unless `PlayerSlot+0xe105b8` is set. Neither trace shows a `flag = 0`
  or grade-0 sink call, so the port leaves the tail commit alone.
- **`+0xe105b8` is "RadioMix with the audience panel"**: @0x42e17c sets the
  byte to 1 iff `stricmp(g_modeName, "RadioMix") == 0 && g_useAudiencePanel ==
  1`, else 0 (@0x42e186). It gates the commit's release-path grade (forced to
  0 otherwise, 0x43013f), the tick's per-lane KOOL override (0x42f645) and the
  keys commit's press-path grade zeroing. Both traces have `rate[0] == 0.0`
  in the director block, so the grade-0 release commit is inert.
  `oracle-32735067.trace` is *stargazer* 5KeyMix nm (110 notes, no holds).
