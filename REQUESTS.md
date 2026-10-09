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
- **status**: done (2026-08-30, read from `src/songselectquad.cpp` @0x4323c0,
  integrated at 69.16% - a scheduler wall, semantics verified against the
  original bytes). One marker is ONE TEXTURED QUAD:

      p = elems[(i + 5*count) % count].item      // the entry's own KTexture,
                                                 // director+0x130, stride 0x374
      setBlend(2, 2)                             // additive
      c = grey<<24 | grey<<16 | grey<<8 | grey   // brightness in all 4 channels
      m404c50(p, x - off - 50,                   // both rail sites: off = 0
              (p->h - p->h*frac) * 0.5 + y + 41, // frac = 0 at both sites too
              p->w, p->h * frac,                 // so w = p->w, h = 0 ...
              0, 0, 1, 1, c, 0xffffffff)

  The zero height is NOT a zero-height quad: `m404c50` @0x404c50 substitutes
  the texture's own w/h for a 0 argument (`if (w==0) w=tex->w; if (h==0)
  h=tex->h;` - src/kgraphicsquad.cpp:482). So at the rail's `frac = 0` the
  marker draws at NATURAL size, top-left at (76.5 - 50, yy + 41 + p->h/2),
  tinted `bright` additively, full uv. (The original also loads 200.0f into
  xmm2 right before the call and never uses it - a dead load, no semantics.)

### The disc pulse globals' writer (g_37dcf30 / g_37dcf34 / g_37dcf38)

- **why**: the focused disc's draws size themselves `g_37dcf38 + s` and
  nudge by the other two (m431ae0). The port takes all three as zero, so
  the focus has no heartbeat. Whatever animates them is unreconstructed.
- **evidence**: the three globals' writers in `.text` (readers are in
  m431ae0 @0x431ae0 and m4394e0 @0x4394e0).
- **status**: done (2026-08-30) - **there is no writer. The port's zeros ARE
  the original's behaviour.** A byte scan of the whole `.text` for the three
  addresses finds exactly two clusters: the READS inside m431ae0
  (fild/cvtsi2ss at 0x431e42..0x432082) and one WRITE - the zero-clear at
  0x4482c0..0x4482d0, which is inside SongSelectDirector::update2 @0x446540's
  confirm phase (case 9, already in src/songselectupdate2.cpp: `g_37dcf30 =
  g_37dcf34 = g_37dcf38 = 0`). Nothing ever stores a non-zero value: the
  globals live in zero-initialized .bss and are only ever cleared. The
  focused disc has no heartbeat in the original either - the three are dead
  tuning knobs (debugger-poked, or vestigial). Do not animate them.

### What consumes the eased angle pair at +0x20c0d4 / +0x20c0d8

- **why**: every input handler steps the target by 2π/count and eases the
  angle a third per tick, and nothing reconstructed reads either field. The
  port reproduces the arithmetic but drives nothing with it.
- **evidence**: the fields' readers in `.text` outside the input handlers.
- **status**: done (2026-08-30) - **there are none.** A byte scan for the two
  displacements finds every reference between 0x43a32f and 0x442ccc, and
  every one of those addresses falls inside the thirteen mode-input handlers
  (the lowest cluster is inputEZ2Catch @0x43a150, the highest 7StreetMix
  @0x442770). No draw routine, no update, nothing else reads either field:
  the eased angle pair is write-only state - computed, eased, and never
  consumed, presumably vestigial from an older wheel renderer. The port
  reproducing the arithmetic and driving nothing with it is exactly what the
  original does.

### The EZ2DJ 1st background format's PLAYER

- **why**: the parser is done in the port (12/12 shipped headerless `.scr`
  walk clean) but the runtime that consumes the parsed table at +0x102138 -
  what the two per-frame words mean, how the cursor at +0x103538 advances -
  is unreconstructed, so those songs keep the legacy playback path.
- **evidence**: the readers of +0x102138 / +0x103538 in the BackGround
  classes (the parser is @0x41b0c0 / @0x46b0e0, src/bgparse1st.cpp).
- **status**: done (2026-08-30) - **the runtime is reconstructed, and it is
  the SAME script engine the SCR0 path uses.** Both parsers fill one table of
  0x14-byte `BgScriptRec { int measure; int beat; void *payload[3]; }`
  records at +0x102134 (include/backgrounds.h; the catch class 0xc lower),
  and the cursor at +0x103538 (`m_scriptCur`) belongs to the shared player:

  * **The two per-frame words are a MEASURE / BEAT pair** in the script
    clock's units. The walker `m41b370` @0x41b370 (src/backgrounds.cpp; catch
    twin m46b3e0) reads `t = owner->clock->tick() >> 2`, splits it as
    `t / 0xc0` measures + `t % 0xc0` beats (192 per measure), and fires the
    head record when `r->measure*0xc0 + r->beat - 0xc < now`.
  * **The cursor advances one record per fire**: latch the record's three
    payloads, `m_scriptIndex += 1`, `m_scriptCur = &m_script[m_scriptIndex]`.
  * **Per payload** (its first word is the sub-record KIND the parser
    (a quoted block of the reconstruction is left out of this copy)
  * **Per frame**, `m45c890` @0x45c890 ticks each latched chart; while
    f102124 is up only slot 0 ticks, and a non-zero slot in state 1 whose
    chart runs out clears the hold.

  So the port does not need a second player: feed the 1st-format parse into
  the same script engine as SCR0, with the two words as measure/beat.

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

---

## Filed 2026-08-30, from the port session's review of `85fb1a2..65c7227`

The three below came out of reading the last off-spine batch (the DDraw probe,
the KSoundDS half, KEZPlayer's remaining vftable slots). Two are documentation
rather than layout, and they are filed here anyway because in each case the
port would read the source and get the behaviour wrong.

### `KGraphics::m_fullscreen` (+0x4c) is read once, in a dead subexpression, and never written

- **why**: not a port blocker - a correctness question about a 99.38% function
  that may be one instruction from 100%. `src/obj405f80.cpp:125` builds the
  bring-up flags as

      (a quoted block of the reconstruction is left out of this copy)

  The trailing `| 4` is unconditional, so the `m_fullscreen` term cannot
  affect the result - it is dead as written. And `m_fullscreen` is read
  *only* here in the whole tree (`grep -rn m_fullscreen src include` gives
  this line and the declaration), while `include/ez2acapp.h:348` documents
  the field as "the .ini's FullScreen answer" that init leaves behind - which
  `Obj405F80::v2` never stores: its `.ini` answer goes to a local and to
  `flags` bit 0 only. So either the field's comment is wrong (nothing writes
  it, and it is not the FullScreen answer), or a store is missing from `v2`,
  or the `? 4 : 0` term belongs to a different bit.
- **evidence**: `Obj405F80::v2` @0x406170, the flags assembly before the
  `m406050` call; `KGraphics::m406050` @0x406050 for what each bit means
  (bit 0 fullscreen, bit 1 stereo-request, bit 2 build the z-buffer, bit 3
  suppresses DDSCL_MULTITHREADED in `m405680` @0x405680).
- **status**: done (2026-09-03) - **not an issue, the dead term is the
  original's.** The bytes at 0x4061ed..0x406225 are `mov edx,[esi+0x4c];
  neg edx; sbb edx,edx; and edx,4; or edi,edx; or edi,4` - the unconditional
  `or edi,4` is in the ORIGINAL, so the `m_fullscreen` term is dead there
  too and the reconstruction is byte-faithful here (the 99.38% residue is
  elsewhere in the function). And the field really is never written: no
  store to +0x4c of this object exists anywhere in `.text` (every `+0x4c`
  store in 0x404000..0x40d000 is `esp`-relative), the ctor @0x405f80 does
  not touch it, and the .ini answer goes to a local and to flags bit 0. So
  the header comment was the wrong part; `include/ez2acapp.h` now says
  "never written, one dead read" instead of "the .ini's FullScreen answer",
  and the flags line in `src/obj405f80.cpp` carries the 0x406225 note. For
  the port: treat the field as nonexistent; the fullscreen decision is the
  local and bit 0.

### Record what the `m_pairs` pair actually holds, at `m40f650` @0x40f650

- **why**: the port's audio layer states the OPPOSITE of what these three
  functions say, and its comment cites the original as authority.
  `platform/common/ezaudio.c` opens with "one buffer per sample, and playing
  it again RESTARTS it rather than layering a second copy ... a chart that
  retriggers a sample expects the previous one to be cut." Read together, the
  decomp says each keysound has TWO playable targets:

    * `createSamples` @0x40f800 stores the `.ezi` loader's own sample in
      word 0 of the pair, unconditionally;
    * `createSample` @0x40f7b0 stores a CLONE (`EzSubsystem::s5` =
      `KSoundDS::_CreateSample` @0x40eb80) in word 1 - but only when bit 0 of
      the sample's +0x04 is clear, and `src/ksoundds.cpp` names that bit
      "streamed". So streams get one target and static keysounds get two;
    * `m40f650` @0x40f650 alternates between the two on the cursor in
      `m_scratch[w]`, and `m40fbf0` @0x40fbf0 installs the picked target
      WITHOUT stopping the previous one unless the event byte is 0x14.

  `m40f650`'s current header comment describes a plain round-robin over two
  equal slots, and `m40f880` @0x40f880's calls word 0 "the flag" - neither
  reading survives `createSamples`, and the pair's real asymmetry (borrowed
  source + owned clone, which is also why only word 1 is freed) is only
  recoverable by reading three TUs at once.
- **evidence**: @0x40f800, @0x40f7b0, @0x40f650, @0x40fbf0, @0x40f880, and
  the `f04` bit-0 carve in `src/ksoundds.cpp`.
- **status**: done (2026-09-03) - **the reading above is correct and is now
  recorded** in `m40f650`'s header (src/kezplayertable.cpp) and `m40f880`'s
  (src/kezplayerreset.cpp): word 0 = the loader's own sample, borrowed
  (only ever cleared), word 1 = the `_CreateSample` clone, owned (freed),
  made only for a static sample (bit 0 of +0x04 clear; a stream keeps one
  voice). All three functions are at 100% except m40f880 (82%, an
  induction-variable merge, semantics verified).

  **But the behavioural conclusion is narrower than "ringing on", and the
  port's current layer is RIGHT for the common case.** The channel a note
  goes to is `entries[lane]` - the event walk @0x40ffa0 / src/kezplayerslots.cpp:248
  indexes the channel by the record's lane byte, one channel per lane. A
  retrigger of the SAME sample id on the SAME lane hits `m40fbf0`'s early
  `if (w == a->field_0x0c) return 1` - it never re-picks a voice - and then
  `m40f520` stops, rewinds and plays that same voice: a CUT and restart,
  exactly what `platform/common/ezaudio.c` does. The two voices only come
  into play when the same sample id is bound on TWO lanes (each bind
  steps the round-robin, so the lanes get different buffers and overlap),
  or when a lane rebinds to a different id and back. So: keep the
  per-sample restart; if you want the original's exact behaviour, give a
  static sample two voices and let each LANE keep its own, alternating on
  rebind. Streams: one voice, always cut.

### Mark `Obj40D230::m40d700` @0x40d700's uninitialized `fill` as a porting landmine

- **why**: the file documents the uninitialized read as faithful (`C4700`,
  the original really does read it on the plain data paths) - which is right
  for matching and wrong for anyone who ports the function, where the same
  code is undefined behaviour rather than a reproduction of it. The streaming
  ring is one of the few pieces of this batch the port will actually reuse
  (sixteen 0x5800 chunks, refill four behind the play cursor, silence byte
  0x80 at 8-bit), so the note is worth having in the source next to the flag.
- **evidence**: @0x40d700, the `else` arm where `streamPos + 0x5800 < fc`
  leaves `fill` unset.
- **status**: done (2026-09-03) - a PORTING LANDMINE paragraph now sits in
  the function's header in src/obj40d4e0.cpp, right after the C4700 note:
  initialise `fill` to 0 on that path, do not reproduce the read.

---

## Filed 2026-08-30 (second batch) - one confirmed gap, one correction

### `m_c07c4` is never ticked, and the cabinet says it must be

- **why**: the song select's option panel carries TWO style charts, and the
  second one is the preview a player actually reads between pedal presses.
  The ctor @0x435390 sets it up completely -

      (a quoted block of the reconstruction is left out of this copy)

  \- and then **nothing in the tree ever ticks it**. Four references, all in
  songselectctor.cpp; its one-shot twin m_c05a8 (STYLE_SELECT.str,
  `attach(res, 0)`) has 35 and is refreshed in three of update's arms.
  Checked by member name, by the raw offset 0xc07c4, by `&m_c07c4`, and
  against the six other attached-but-unticked charts (m_20cd2c and
  m_20d7b8 turned out to be ticked through a POINTER, which is the trap;
  m_c07c4's only address-taking is the ctor's own origin store).

  So on the evidence the chart is dead art - and it is NOT. **Confirmed
  against the cabinet by the project owner: the skin preview stays on
  screen between pedal presses.** The one-shot alone flashes and leaves
  nothing, which is what the port did before it drew the holder too.

- **evidence**: ctor @0x435390 (src/songselectctor.cpp:1591-1600, 1652);
  the twin's three refresh sites at src/songselectupdate.cpp:239, 359, 516.

  **Where to look**: update @0x443380's own header records `callcmp: 174
  call sites for the original's 221`, and attributes the whole 47-site
  shortfall to cl cross-jumping byte-identical switch arms - "every callee
  present". That test cannot see this: a missing `m_c07c4.m403940()` has
  the SAME callee (m403940) as the ticks that are present, so it costs a
  call site without costing a callee. A missing receiver is exactly the
  shape the cross-jump explanation would hide.

- **status**: done (2026-09-03) - **there is no missing tick. m_c07c4 is
  dead in the ORIGINAL BYTES, and the cabinet's persistent preview has a
  different, bytes-backed mechanism.**

  The proof does not go through the 83% reconstruction of update at all: a
  scan of the whole `.text` for the displacement 0xc07c4 finds SIX
  references - the member ctor in the director ctor (0x4355d8), the attach
  (0x438888), the origin stores through edi (0x4388bb/0x4388c3, which is
  why +0x214/+0x218 off it appear nowhere), the setCell (0x4389fa), the
  member dtor in the director dtor @0x431090 (0x43123d), and two EH unwind
  funclets past the game code (0x484b37, 0x484dfe). The ctor is one
  function from 0x435390 to its `ret` at 0x438ca6 (no other `ret` in the
  span), so none of those sites is a hidden neighbour. The only way to
  reach the chart without naming its offset is relative to its twin
  (0xc07c4 = 0xc05a8 + 0x21c, and update holds `&m_c05a8` in edi), and
  the displacements 0x21c, 0x430 and 0x434 occur NOWHERE in
  0x443380..0x448700 (update, update2 and everything between). Attach
  @0x4028b0 registers nothing (pure local state), so an engine-side draw
  list is not a route either. The original never ticks or draws it.

  **What keeps the plate on screen is the ONE-SHOT twin's re-arm.** In all
  three of update's arms (bytes 0x4436f3..0x443702; src/songselectupdate.cpp:243,
  363, 520):

      (a quoted block of the reconstruction is left out of this copy)

  `isDone` @0x402970 is `f20c >= head->fc` (every row past its last key);
  `seek(n)` @0x402d60 does `if (f8 > n) reset(); while (f8 < n) step();`
  - it rewinds the finished chart to tick 16 and steps it back there. So
  STYLE_SELECT.str plays its intro (ticks 0..15) exactly once and then
  cycles ticks 16..end forever: the plate never leaves. A player that
  "flashes and leaves nothing" is a port that ticks the one-shot to its
  end and stops - port the `isDone -> seek(0x10)` re-arm and drop the
  holder draw. The origin question is then moot: the original draws ONE
  chart here, at (833 - f_20c6c0, 317) every frame (the ctor's (322, 316)
  is overwritten before the first tick; the bytes at 0x4436ce..0x4436e6
  confirm the per-frame write).

### `rankingfall` - WITHDRAWN, it is played and I mis-grepped

The first batch filed this as "loaded but nothing plays sample[1..4]".
That was wrong. RankingDirector::update2 @0x45bc30 plays it at
src/rankingtick.cpp:165, in state 2, once per 46px row the score readout
crosses:

    (a quoted block of the reconstruction is left out of this copy)

`f109d88` IS `sample[1]` - rankingctor.cpp:130 declares `void *sample[6]`
at 0x109d84, so the ctor writes through the array and the tick reads
through the fields. Grepping the declaration's spelling found nothing;
the address is what resolves it. Nothing needed here - the port has no
score-readout ramp to hang it on yet, which is a screen feature rather
than a sound.

### The attached-but-never-ticked sweep - eight more, one of them mine

Prompted by m_c07c4 above: if one chart can be set up and never refreshed
because the reconstruction is missing its tick, others can be. Sweeping
every director ctor for `m_X.attach(...)` with no `m_X.m403940/reset/seek/
step/isDone` and no `&m_X` anywhere in src/ gives eight, plus m_c07c4
itself (which the sweep misses - its ctor takes `&m_c07c4` to store the
origin, so the pointer clause clears it):

    titlector       m_10a4    Common\Scanline.str
    modeselectctor  m_2904    1PLAYERWait.str
    modeselectctor  m_2b20    2PLAYERWait.str
    songselectctor  m_bd7f8   1PLAYERInsertCoin.str
    songselectctor  m_bda14   2PLAYERInsertCoin.str
    songselectctor  m_bdc30   1PLAYERPressStart.str
    songselectctor  m_bde4c   2PLAYERPressStart.str
    rankingctor     m_1310    Vranking\VrankingBG_2.str

- **why**: the port has been reading "attached, never ticked" as "dead
  art, do not port it", and m_c07c4 proves that reading can be wrong.
  The title's scanline is the sharpest case: the MODE select's own
  bg\Scanline.str (m_2f58) IS ticked, first thing in its update, while
  the title's Common\Scanline.str is not - the same overlay, one screen
  drawing it and the neighbour not. That asymmetry is what flagged
  m_c07c4, and it is here again.
- **evidence**: the eight ctor attach sites above; src/modeselectupdate.cpp:43
  for the scanline that IS ticked; and update @0x443380's callcmp note,
  which explains a 47-site shortfall as cross-jumped arms and cannot see a
  missing RECEIVER (same callee, one fewer site).
- **status**: done (2026-09-03) - **all eight are dead in the original
  bytes; none is a missing tick.** Same method as m_c07c4 above, per
  chart: every `.text` reference to the displacement, the enclosing
  function resolved by its real `ret` (each ctor range was checked for
  interior function ends - the title ctor's only `ret` is at 0x44f2da,
  the mode select's at 0x44c668, the ranking's at 0x45984e), and a check
  for indexed (SIB) addressing off each chart array's base:

      title      m_10a4   0x44ea9b, 0x44f092 - both in the ctor @0x44e9b0
                          (member ctor, attach); nothing else
      modeselect m_2904   0x44c273 - the ctor @0x44b8f0; the two
                          `mov ecx,[esi+0x2904]` at 0x4518e9/0x4518f4 are
                          ResultDirector::update2 reading ITS OWN +0x2904
                          (a different class)
      modeselect m_2b20   0x44c29a - the ctor; 0x451534 / 0x452d27 are
                          again the result director's own layout
      songselect m_bd7f8  0x435471 (member ctor), 0x437998 (attach) - the
      / bda14 / bdc30 /   ctor @0x435390 only, plus the dtor @0x431090
      bde4c               (0x43133d..0x43136d) and the EH funclets. The
                          array they sit in (m_bd3c0.., stride 0x21c) is
                          addressed only by plain `lea ecx,[reg+off]` -
                          the two ticked members have five sites each in
                          update, the four after them have none, and no
                          `(%reg,%idx,1)` form exists off 0xbd3c0/0xbd5dc
      ranking    m_1310   0x457b78, 0x45957e - the ctor @0x457a90; 0x4567ba
                          is the dtor @0x456750

  Same for the neighbours 0x26e8/0x24cc/0x2094 (mode select) and
  0xe88/0x10f4: only plain `lea`, all inside ctor/dtor/update as the
  reconstruction already has them. The reconstructions' ctor arms are
  correct and the ticks are absent because the ORIGINAL has none.

  So the two cabinet confirmations need another explanation than a
  missing receiver, and one of them has it: the STYLE preview is the
  one-shot's `seek(0x10)` re-arm (m_c07c4 entry above). For the title's
  scanline, the charts the title DOES tick every frame are
  `TitleLoop\Title.str` (m_1d4, looping, first thing in update
  @0x44df60), `Logo\Logo.str` (m_12c0) and the mode-specific m_a48 - the
  scanline the cabinet shows is almost certainly a row INSIDE one of
  those, Title.str first (the mode select needed a separate bg\Scanline
  chart because its layout chart is a different file). The port has the
  .str parser: check Title.str's rows for the scanline texture before
  keeping the synthetic draw. If the cabinet's title has a scanline and
  Title.str has no such row, the cabinet is running a different build
  than this binary - the bytes leave no third option.

### Withdrawn from the earlier sound sweep: the result's bonus voice

The first batch said the result ctor's count/bonus samples had no play
site anywhere. bonus DOES play: src/scoretransfer.cpp:151-152, in
ResultDirector::m451180 @0x451180, paying the pending bonus. The ctor's
local view spells them snd28ec/snd28f8 and include/directors.h spells the
same offsets m_28ec/m_28f8 - grepping the ctor's spelling finds nothing,
grepping the offset finds both. count (m_28f8) really is only ever
stopped (src/directors.cpp:142), so the port's own result_count.ssf
choice is still unchallenged.

---

## From the gameplay audit, 2026-08-30 (`GAMEPLAY-AUDIT.md`)

### `m40f520` @0x40f520 - is slot 4 a MUTE or a PLAY?

- **why**: it decides whether a missed note sounds. `src/tinyleaves.cpp`
  comments the function as "Stop the channel's target and mute it: slot 5
  then slot 4 with a zero". But its only caller is
  `KEZPlayer::applyEvent` @0x40fc50's note arm, which does
  `bind(w, b); setVolume(v); setPan(p); m40f520(a);` - setting a volume and
  a pan and then muting is not a sequence, whereas stop-then-play-unlooped
  is exactly a keysound retrigger. `KEZPlayer::reseedLane` @0x40ffa0 (slot
  32) ends the same way after picking the record nearest the clock, which
  only makes sense as "sound the note the player just hit".
- **what would settle it**: the vtable behind `SoundParam+0x24`
  (`IVolTarget`) - what slots 4 and 5 are. `m40fbf0` @0x40fbf0 calls slot 5
  to stop the OLD target before swapping, so slot 5 = stop is already
  established; slot 4 is the open one. `setPan` reaches the same vtable at
  +0x18, so the object is identified.
- **evidence**: 0x40f520, 0x40fc50 (src/kezplayer.cpp:153), 0x40ffa0
  (src/kezplayerslots.cpp:206), 0x40fbf0 (src/sound.cpp:58).
- **note**: the port's conclusion does NOT depend on the answer - that the
  player's own lanes are skipped by the event walk rests on the `!= 1`
  guard plus `setKind(h, (g_1b5f2e0 != 0) + 1)` in the stage setup, and on
  autoplay's kind 2 being what makes autoplay audible. Only the naming is
  in question.
- **status**: done (2026-09-03) - **slot 4 is PLAY; m40f520 is a
  retrigger.** The target behind `SoundParam+0x24` is the KSample
  (Obj40D4E0, vtable @0x488320, include/obj40d4e0.h), whose slots read
  straight out of `.rdata`: 4 -> 0x40d640 (`v4(on)`: latch the loop bit,
  then the DirectSound buffer's `Play(0, 0, flags)` - buffer slot 12), 5
  -> 0x40d6a0 (`v5`: buffer `Stop` slot 18 then `SetCurrentPosition(0)`
  slot 13), 6 -> 0x40d290 (`SetPan`), 8 -> 0x40d2e0 (`SetVolume`, which is
  why setLevel passes `q2 - 5000`, hundredths of dB). So `m40f520` =
  stop, rewind, play once. The "mute" comment in src/tinyleaves.cpp and
  the slot list in include/sound.h are corrected.

### Observation for the decomp side: `include/sound.h`'s `field_0x00`

- `include/sound.h:23` calls `SoundParam::field_0x00` "1 means the channel
  is busy". At the same offset, `KEZPlayer`'s lane entry carries the KIND
  the stage setup writes through `setKind` - 0 for an auto lane, 1 for the
  player's, 2 under the autoplay option - and `applyEvent`'s `!= 1` guard
  and `reseedLane`'s `== 0` early-out both read it that way. A busy flag
  would never be 2. The two comments describe the same field; the kind
  reading is the one the call sites support.
- **evidence**: 0x40fc50, 0x40ffa0, src/stagesetup.cpp:132,
  src/gfstagesetup.cpp:118, src/catchstagesetup.cpp:114 (a hard 0),
  include/judge.h:25 (which settles `g_1b5f2e0` as autoplay).
- **status**: done (2026-09-03) - agreed; include/sound.h now documents
  the field as the lane KIND (0 auto, 1 the player's, 2 autoplay).

### What exactly does `g_1b2ea28` @0x1b2ea28 mean?

- **why**: `port/ez2/session.h` maps the mode runner's FAILED input to it,
  and the runner @0x417670 (src/moderunner.cpp:1469) reads
  `c = g_1b2ea28` right after `runMainGame()`, ends the session on
  `round >= threshold && c == 1`, and runs the RESULT SCREEN only when
  `c == 0`. That is a "failed" reading. But the flag is also set to 1 on a
  NORMAL finish - m420570 @0x420570's arms (src/ez2djfinish.cpp:90, 101,
  129, 141, 160, 167, 182), whose own comment calls it "the win" - as well
  as on the gauge death (src/gfsink.cpp:34, `if (0.0f >= self->gauge)`) and
  at the end of the gauge-over ramp (src/ez2djupdate2.cpp:253). Read
  literally the result screen would never appear.
- **what would settle it**: what `runMainGame` returns, and whether anything
  between the finish and the runner's read clears the flag. The only clear
  in the play path is the stage-start one at src/ez2djupdate2.cpp:67, inside
  the `ready == 0` init.
- **evidence**: 0x417670, 0x420570, 0x4249e0, src/gfsink.cpp:34,
  src/ez2djupdate2.cpp:67 and :253.
- **note**: nothing in the port depends on the answer today - it feeds the
  session its own gauge flag, which is the reading the runner's game-over
  arm supports. This is to stop the ambiguity living in a comment.
- **status**: done (2026-09-03) - **it is the GAME-OVER latch, and the
  "win" comments were wrong.** The ambiguity dissolves one call deeper:
  every raise in `m420570` @0x420570 sits behind `if (d->m4204b0() == 0)
  return;`, and `m4204b0` @0x4204b0 (src/ez2djgameover.cpp, 100%) answers
  1 only when `PlayerSlot::m42e590` @0x42e590 says a run is over - the
  gauge at 0.0 (either list-A player's when two are up), or survival's
  published scale reaching the second gauge. So `m420570` is not "what a
  finished song means" but "does a dead gauge end the session" - its
  unlatch arms (audience panel, first-element radio, two-up) let the
  stage play on with the gauge at zero. The other raises agree: gfsink's
  `0.0f >= gauge`, update2's ramp (`g_1b2e898 >= 0x78`, the gauge-over
  counter) and the audience case `g_1b2ea28 = (g_1b5f184 == 1)`.
  `runMainGame` @0x416320 returns the screen's own run code (2 = the
  song ended normally, 6 = escape to test mode); nothing clears the flag
  between the finish and the runner's read because nothing needs to - a
  normal finish never set it. Clears are exactly where a fresh attempt
  starts: song select's update @0x443380 (0x443459), the stage-start init
  (src/ez2djupdate2.cpp:67 and the catch twin at 0x46e578), the ranking
  tick and the ending. One thing this does NOT settle: every `runResult`
  @0x415ec0 call site in src/moderunner.cpp sits behind `g_1b2ea28 == 0`,
  yet resultdraw / gfresultupdate / resultrank / rankingtick test the flag
  for 1 - how those readers are reached (the audience case, which rewrites
  the flag every frame, or a flow not read here) is open, and it does not
  change what the flag means. The port's mapping - FAILED -> g_1b2ea28 -
  is the right one. Comments fixed
  in src/ez2djfinish.cpp, src/ez2djgameover.cpp and at the definition in
  src/moderunner.cpp.

---

## 2026-09-03 - decomp session: how to apply the above to the port

The eight verdicts above are each in their own entry. This is the same
material re-sorted by what the port has to DO, so nothing has to be
re-derived from the per-entry prose. Every claim below was checked against
the original's bytes (byte scans of `.text` for the displacements and
globals, vtable slots read out of `.rdata`, ctor extents resolved by their
real `ret`), not against the reconstruction's score - the song select
update is at 83% and its ctor at 79%, and none of this depends on either.

### A. Song select: replace the holder draw with the one-shot's re-arm

- **Remove** the draw of the `STYLE_SELECT_nend.str` holder (m_c07c4). The
  original never ticks it: its offset is referenced only by the ctor, the
  dtor and two EH funclets, and no register-relative path to it exists.
- **Add** to the STR player the original's re-arm, exactly as
  src/songselectupdate.cpp:243/363/520 has it and the bytes at
  0x4436f3..0x443702 show:

      (a quoted block of the reconstruction is left out of this copy)

  `step` is the same per-row tween advance as `tick` without the draw
  (@0x4029b0); `reset` zeroes f8, f20c and the row cursors. Net effect:
  ticks 0..15 play once, ticks 16..end loop forever. Whatever the port's
  STR player calls these, the observable contract is: a one-shot chart
  that has finished is rewound to tick 16 and continues from there next
  frame; a one-shot that has not finished is left alone.
  In the port's frame-indexed clip API (`ez2_bga_clip_draw(c, frame)` over
  `ez2_bga_clip_frames(c)`, scene/bga.h) that is: advance `frame` each
  tick; when `frame >= frames` for this one-shot, set `frame = 16` instead
  of stopping. (The original's f8 is the tick counter the tween keys are
  keyed on - one per m403940 call - so "tick 16" is the 17th frame of the
  clip, not a time in ms.)
- **Origin**: one chart, at (833 - f_20c6c0, 317), written every frame
  before the tick (0x4436ce..0x4436e6). The ctor's (322, 316) is dead.
- **Check the data**: the port's .str parser can confirm that
  STYLE_SELECT.str's plate rows are still keyed at tick 16 and beyond. If
  they are, the cabinet's persistent preview is fully explained.

### B. Title: keep the scanline only if Title.str does not already carry it

- The title's `Common\Scanline.str` (m_10a4) is never ticked in the
  original (ctor sites only, at 0x44ea9b / 0x44f092, both inside the
  single function 0x44e9b0..0x44f2da).
- The charts the title ticks every frame are `TitleLoop\Title.str`
  (m_1d4, looping, first), `Logo\Logo.str` (m_12c0), the mode-specific
  m_a48, and the coin / attract / idle charts conditionally
  (src/titledirector.cpp:343-369). Parse Title.str: if a row references
  the scanline texture, delete the port's synthetic scanline draw - the
  looping background already produces it. If no row does, the cabinet
  is not running this binary, and the synthetic draw is a deliberate
  deviation that should be marked as one in SCREEN-AUDIT.md.
- The other six (1PLAYERWait / 2PLAYERWait, the four song-select
  InsertCoin / PressStart charts, VrankingBG_2) stay undrawn; the mode
  select's InsertCoin / PressStart / 1Player / 2Player charts that ARE
  ticked (src/modeselectupdate.cpp:942-957) are the ones to draw.

### C. Audio: keep the per-sample restart, model voices per lane if you want exactness

**APPLIED 2026-09-28 (FIDELITY-REVIEW.md A1-A3): the exact model is in,
as `ez2/kezvoice.[ch]`.** The port's old channel rebind cut the lane's
previous sample, and 64% of consecutive 5KeyMix notes change sample, so
"right for the case that occurs" was wrong for most presses. One correction
to the note below: the round-robin cursor is `m_scratch[w]` on the
KEZPlayer - one per sample id - not per lane.

- `platform/common/ezaudio.c`'s "playing it again RESTARTS it" is correct
  for the case that occurs: a channel is `entries[lane]`
  (src/kezplayerslots.cpp:248), and a same-lane retrigger of the same
  sample id short-circuits in `m40fbf0` (`w == a->field_0x0c`), keeps its
  voice, and `m40f520` stops, rewinds and plays that voice. Its comment
  should cite that, not "one buffer per sample".
- Exact model, if wanted: a STATIC sample (bit 0 of +0x04 clear) owns two
  voices - the loader's buffer and a DirectSound duplicate; a STREAMED one
  owns one. Each lane keeps a round-robin cursor per sample id, stepped
  only when the lane (re)binds to that id; binding does not stop the
  voice the lane held before unless the event byte is 0x14. So two lanes
  firing one static sample overlap on two buffers; a third lane cuts the
  first. Nothing in a single-lane retrigger changes.
- `m40f520` is play, not mute: stop + rewind + play-once. The port's
  reading that the walk skips the player's own lanes (`!= 1` guard, kind
  2 under autoplay) stands; rename anything the port called "mute".
- Volume and pan units on the target are DirectSound's: level -10000..0
  in hundredths of dB (`q2 - 5000` after the two /16129 scalings), pan
  -10000..10000.

### D. Session: the FAILED flag is right, and the "win" reading is gone

- `ez2/session.h`'s `failed` <-> `g_1b2ea28` mapping is correct. The
  flag is raised only behind a dead-gauge predicate (`m4204b0` ->
  `m42e590`: gauge at 0.0, or survival's scale reached), or by the
  gauge-over ramp, or per-frame from `g_1b5f184` under the audience
  panel. A normal finish never sets it; `runMainGame` returns the
  screen's run code (2 normal end, 6 test-mode escape) and the runner
  reads the flag straight after. Result screen iff 0; game-over screen
  iff 1 and the round threshold is met; else the loop continues.
- Clears to mirror: song select's update on entry, the stage-start init,
  the ranking tick's timeout arm, the ending.
- Still open on the decomp side (does not affect the port's mapping): how
  the result-side `== 1` readers are reached when every `runResult` site
  is behind `== 0`.

### E. Streaming ring: initialise `fill`

- If the port reuses `m40d700`'s ring (sixteen 0x5800 chunks, refill four
  behind the play cursor, 0x80 silence at 8-bit), set `fill = 0` on the
  `streamPos + 0x5800 < fc` path. The original reads it uninitialized
  there; the note is now in the function header.

### F. Nothing to do

- `m_fullscreen`: the field is never written and its one read is dead in
  the original too. The fullscreen decision is the .ini answer's local
  and bit 0 of the bring-up flags.
- `field_0x00` is the lane kind; the port already reads it that way.

---

## 2026-09-03 - port session: the eight verdicts reviewed and applied

Each of A..F above was checked against the port and acted on the same day.

- **A (song select style plate)**: applied. The `STYLE_SELECT_nend.str`
  holder is gone from `tools/ez2play.c` (field, load, free, draw); the
  one-shot now re-arms exactly as update's arms do - past its last frame
  the index becomes `16 + (over % (n - 16))`, so ticks 0..15 play once and
  16..n-1 cycle. **Data check done**: `ez2bga` renders STYLE_SELECT.str as
  30 frames at 60 fps; the plate is fully drawn from tick 15 to the end
  and nothing at all is drawn past frame 30, so the 16..29 cycle holds the
  plate steady. The origin is the per-frame (833 - slide, 317).
- **B (title scanline)**: checked. `Title.str`'s rows reference only
  `title0000..0019`; the backdrop frames are 256x512 tiles with no lines
  baked in; `Logo.str` has none either. So the binary cannot draw one, and
  the owner's 2026-08-30 observation is the only evidence for it. The
  port keeps the draw as a MARKED deviation (comment rewritten at the
  draw; `SCREEN-AUDIT.md` 1.14 and its DEAD table corrected) and asks the
  owner one more thing (`NEEDS-OWNER.md` item J): is the title's scanline
  a drawn overlay like the mode select's, or the monitor's own raster?
  The other six charts stay undrawn.
- **C (audio)**: `platform/common/ezaudio.c`'s header now cites the lane
  channel and the same-lane short-circuit, and records the two-voice
  static-sample case as the one thing it does not model. The port never
  named anything "mute"; its two m40f520 comments already said
  "retrigger".
- **D (FAILED flag)**: nothing to change; `ez2/session.h`'s mapping stands.
- **E (streaming ring)**: the port does not reuse the ring; nothing to do.
- **F**: nothing to do.

The decomp's own leftover from D - how the result-side `g_1b2ea28 == 1`
readers are reached when every `runResult` site is behind `== 0` - is
noted and does not affect the port.

## New requests, filed 2026-09-03 from `SCREEN-AUDIT.md` and the roadmap's leftovers

These were listed in the audit's "for the decomp side" section and never
copied here; the last two come from `SCREEN-ROADMAP.md` section 20's
still-open list and from `NEEDS-OWNER.md` item F.

### `SongSelectDirector::update2` @0x446540, the non-radio chase's third arm

- **why**: the decode reads `50.0f > d && d > nf * -50.0f`; the port
  (`ez2/selectwheel.c`) has `d > -50.0f` and calls it "exactly as
  compiled". If the lower bound really scales with `nf`, upward scrolling
  is not a flat 5/tick and the wheel's feel is wrong in one direction.
- **evidence**: the compare's operand in the third arm of the chase at
  0x446540 (src/songselectupdate2.cpp); one read settles it.
- **status**: done (decomp a370c23, 2026-09-30) - the bound is FLAT
  `d > -50.0f` (0x448528 / 0x4487ac compare against the pool constant
  itself); the port was right and the decomp's C was not.

### `KEZPlayer` slot 27 (`v27`) - what does it mean?

- **why**: `EZ2DJMainGameDirector::update2` @0x4249e0 reads it to end the
  stage. `include/ezscreen.h:457` calls it "nonzero while held", which
  cannot be right - the caller has no key test. The play reviewer's reading
  is the walk-end flag that `drainQueue` @0x40fd70 drops. Naming it decides
  the song-end rule the port now implements as "the walk's end plus the
  26-tick fade".
- **evidence**: 0x4249e0's read of slot 27; 0x40fd70; include/ezscreen.h:457.
- **status**: done (decomp a370c23) - the PLAY STATE `f7274` (renamed
  `playState`): 0 never started / the walk ran off the end (drainQueue) /
  reset, 1 playing, 2 stopped. The stage ends on 0, which is the port's
  "walk's end plus the 26-tick fade". The judge gates on `== 0` only, so a
  stopped player is still judged; the port never stops a player mid-stage,
  so nothing changes.

### Where `g_1b2efb4` drops again

- **why**: it is latched on a first-stage death (src/catchpanelgds.cpp:547)
  and the port mirrors that as `game_over_round = 1`; no clear site exists
  in `src/`, so the port never releases it within a session. If the
  original clears it somewhere unreconstructed, a second death in the same
  session is handled differently from what the port does.
- **evidence**: 0x1b2efb4's writers in `.text` (the byte-scan method above).
- **status**: done (decomp fb8e82e) - set on a death by the three panels,
  cleared ONLY by the TitleDirector ctor (0x44eb6d). The port's session rules
  are rebuilt per credit and every credit passes through `run_title`, so
  `game_over_round` already drops exactly where the original's latch does.

### Slots 0x1d / 0x1e - the physical control behind hold-to-repeat

- **why**: the mode select's and channel select's hold-to-repeat read
  input slots 0x1d and 0x1e, which are outside `bindButtons`' 26 entries.
  The port has no channel to bind them to (`SCREEN-ROADMAP.md` 15, 20).
- **evidence**: the slot readers in the mode select update @0x4491b0 and
  the channel select; whatever writes slots 0x1d/0x1e in the input layer.
- **status**: done (decomp 87b08bd) - **there is none.** bindButtons
  @0x418c90 is the only button map and fills 0x00..0x19; nothing writes
  0x1d/0x1e, so their state is always 0 and every long-hold arm reading them
  is dead - the mode select's, the channel select's AND the song wheel's
  repeat counters (f_c0e20 / f_c0e24, all thirteen handlers). The original's
  menus step on edges and turntable crossings only.

### Exit code 5 - the mid-session 2P replay

- **why**: raised by `EZ2DJSink1` when its fader reports state 4
  (src/ez2djsink.cpp:221, src/directors.cpp:1580). Which fade orders that,
  and whether it is a join, is not in matched code; the audit lists it as
  an unverified trigger and the port does not build it.
- **evidence**: the fader's state-4 writer.
- **status**: done (decomp 87b08bd) - unreachable. EZ2DJSink1::v0 raises
  it on run state 4 and the run state is only ever 0, 1 or 3. The port's
  own EZ2_GAME_RETRY (an unreadable chart) reuses the runner's code-5 arm,
  which the original has but never reaches.

### The title's lamp walk - its strobe period

- **why**: `SCREEN-ROADMAP.md` 17 left the title's `tickLamps` walk
  unbuilt because its period is unverified; `scene/lights.c` needs a number.
- **evidence**: the lamp tick in `TitleDirector::update` @0x44df60 and
  whatever counter it divides.
- **status**: done (decomp dbfae60) - TitleSong::step @0x44deb0 raises
  m_strobe every 405.4054 ms (60000/148). Built: `ez2_lamps_title`
  (ez2/lamps.c) and its beat clock in scene/lights.c.

### `ani_Version` / `Version_View` on the song select - where the value comes from

- **why**: the version badge is live (audit 3.14, phase machine on
  `f_bfdb4`) but the port's song record carries no version field, so the
  port cannot fill it (`SCREEN-ROADMAP.md` 14, 20).
- **evidence**: the ctor @0x435390 / update2 @0x446540 sites that pick the
  `Version_View` cell, and what they index it by.
- **status**: done (decomp 87b08bd) - byte +0x30 of the song's record in
  `system\<mode>\song.bin` (0..0x12, `Version_%02d.bmp`), the same byte as
  `g_1b2eba0`. The port already reads it (`ez2/songdb.c`, `e->kind`).

### PuzzleNote's trigger - which option words are `f4f4` / `f51c`?

- **why**: `GAMEPLAY-AUDIT.md` #26: the per-note texture swap at
  src/gamepanels.cpp:2086 is gated on `slot->f4f4 != 0 || slot->f51c != 0`,
  and both are option words in the slot's 0x474..0x5b4 block
  (src/stagesetup.cpp:11) whose player-facing option is unnamed. The port
  has the table read and cannot turn it on. (Moved here from
  `NEEDS-OWNER.md` item F: it is a question for the bytes, not the cabinet.)
- **evidence**: the writers of +0x4f4 and +0x51c in the option steppers
  (the forty-slot table) and in `m42f080` / `m42f1a0`.
- **status**: answered from the layout, 2026-09-15, no src change needed.
  The forty pairs start at +0x474, eight bytes each, so +0x4f4 is
  `opts[0x10].a` and +0x51c is `opts[0x15].a` - the rotate-once option's own
  word. `GAMEPLAY-AUDIT.md` finding 31 has the whole mechanism; what is
  still open is the port-side half (finding 6: which song-select item sets
  option 0x10).

### Confirm-only: `ResultDirector::f2c40` phases 2/3/5, and `g_1b2ef70`

- **why**: the port's reachability pass found no writer of `f2c40` to 2, 3
  or 5 and no raise of `g_1b2ef70` in `src/` or either Ghidra dump, and
  acted on it (the roll-up was deleted; `suppress_ranking` is not fed from
  the flag). A byte scan like the ones above would close both for good.
- **status**: done (decomp fb8e82e) - phases 2/3/5 are unreachable
  (update2 @0x451550 writes only 1, 4, 7) and `g_1b2ef70` is never raised
  (both writers store 0). The port's deletions stand.

### Who fires the title's coin-lamp strobe - the writer of `TitleDirector::m_strobe` (+0x1618)

- **why**: the title's lamp walk never moves. `tickLamps` @0x44e050
  (src/titledirector.cpp) advances `m_step` (+0x1658) only when
  `m_strobeLeft` (+0x161c) counts down to zero, and `m_strobeLeft` is
  loaded only under `if (m_strobe != 0)`; the only writers of `m_strobe`
  in `src/` are the ctor's zero (titlector.cpp:310) and tickLamps' own
  clear. So in reconstructed code the credit-less title holds its first
  step for ever - FX1..4 lit, the twelve key lamps dark, the START lamps
  by credit - which is exactly what the port's lamp model reproduces and
  what the cabinet shows: "attract mode's light show is stuck with only
  FX1/2/3/4 and P2 start lit up" (the owner, 2026-09-12). The original
  cabinet walks the pattern (steps 0 / 2 / 4 / 6 light the FX bank, the six
  keys, the six pedals/effects, then all), so something outside `src/`
  raises `m_strobe` - on a beat of the attract song, a timer, or the coin
  path. The port cannot animate the attract lights until that writer is
  known, and it should not invent a period.
- **evidence**: a byte scan for stores to `[reg+0x1618]` in the TitleDirector
  TUs (0x44d000..0x44f800) and in whatever the title's sound objects
  (`m_14e0` / `m_14e4`, the TitleLampDev views) call back into; tickLamps
  @0x44e050 is the reader.
- **status**: done (decomp dbfae60) - TitleSong::step @0x44deb0, through
  the song base at +0x14 (hence its +0x1604 store), once per 405.4054 ms
  from the moment the title is built. tickLamps lights the NEON (output 4)
  for eight frames a beat and advances the step as it goes out: two beats a
  picture, effectors / P1 row / P2 row / all. Built in the port.


---

## Filed 2026-09-28, from the port's fidelity review (`FIDELITY-REVIEW.md`)

Three places where the decomp's C says the opposite of the bytes it matches -
harmless to reccmp, a trap for anyone porting from the C. And one unit the
deltas leave unstated. No layout change is asked; comments and names are.

### `KEZPlayer::reseedLane` @0x40ffa0 - the midpoint picks the wrong neighbour in the C

- **why**: `src/kezplayerslots.cpp` writes `if (now <= (before.d0 + after.d0)
  / 2) r = after;` - the LATER record when the clock is before the midpoint.
  A port that follows it sounds the next note's sample for a press nearer
  the last one.
- **evidence**: 0x40fff6 keeps `findAfter`'s @0x411d90 result in `edi` and
  0x410025 `findPrev`'s @0x411e00 in `eax`; at 0x410086..0x410092 the sum is
  halved, `cmp [esp+0x14], ecx` compares the clock against it, and `ja`
  keeps `edi` (after) only when the clock is PAST the midpoint - otherwise
  `mov edi, eax` takes the earlier record. The port follows the bytes
  (`keysound_pick` in `tools/ez2play/play.c`).
- **status**: done (decomp 4c1c096, 2026-09-28) - rewritten to take the
  nearer record; the port already did.

### `judgePress` / `judgeRelease` are named the wrong way round (`src/judge.cpp`)

- **why**: the function at 0x426700 is named `judgeRelease` and the one at
  0x4268c0 `judgePress`; everything they do says otherwise, and the port's
  comments (J1, A3) had to translate every time.
- **evidence**: 0x426700 hands a press that graded nothing to `m4266c0`
  @0x4266c0, the wrong-key FAIL - a rule about PRESSES (FIDELITY-REVIEW.md
  J1) - and its result reaches `m42fd90` @0x42fd90 with flag 1, the arm
  that starts a hold from its head. 0x4268c0 grades against the hold's tail
  (`start + width - 1`) and feeds flag 0, the arm that closes it.
- **status**: done (decomp 4c1c096) - 0x426700 is `judgePress`, 0x4268c0
  `judgeRelease`; PORTING.md's 0x426500 is `Judge::grade`.

### `PlayerSlot::handleEvent` @0x430970 - kinds 1 and 2 are press/release swapped in the C

- **why**: the same swap one level up: `kind == 2` is written as the
  release and `kind == 1` as the press, while the code under each is the
  other (it follows the swapped judge names above).
- **evidence**: `kind == 2` calls 0x426700 and passes the result to
  `m42fd90(..., 1)` - the press arm (hold start, 0x42fe3a) - and `kind ==
  1` calls 0x4268c0 and `m42fd90(..., 0)`, the release arm. The GF twin
  `PlayerRecord::handleEvent` @0x466da0 has the same shape.
- **status**: done (decomp 4c1c096) - kind 2 = press, kind 1 = release, in
  both twins; SlotClock slots 32/33 are now `reseedLane` / `stopLane`.

### PORT-DELTAS 13 and 14 - say which tick

- **why**: the deltas quote "eight ticks" of slack and the trim's
  0x1e / 0x12 without a unit; the port took them as CHART ticks and every
  windowed shuffle, veto and trim came out four times too wide (C1,
  commit 36b01df).
- **evidence**: EzChart::rescale @0x411c10 multiplies every record's tick
  and hold length by four at load (the director's chart-load @0x423c18
  logs `m_nTPB = 192`), so `s`, `w`, `start`, the 8 and the 0x1e/0x12 are
  all GAME ticks, 192 a beat - except a tap's width, whose 0 or 6 is not
  scaled. The trim stores `length - 5` with a floor of 7. The port's
  statement of it is `ez2/noteorder.h`, above `ez2_order_hold_veto`.
- **status**: done (decomp 4c1c096) - PORT-DELTAS carries a units note
  above finding 13: game ticks, 192 a beat, a tap's width the one
  unscaled number.

## Filed 2026-10-03, from the port's EZ2Catch review (`CATCH-REVIEW.md`)

Six places where the C says something the bytes do not, found while reading
the whole catch block (0x46b060..0x4742ff) against the binary, plus the
comments that misled the review, and one question the port cannot answer
from the C. S1 put a real bug in the port (the paddle ran the wrong way).

### S1 - `CatchMainGameDirector::m46d360` @0x46d360 - the turntable arms are swapped (`src/catchpaddle.cpp:87-140`)

- **why**: the C gives `getState(0x10)` the `5 > v ? v*v*6 : v*30` curve
  (moves right) and `getState(0xf)` the `v > -5 ? v*v*-6 : v*30` one. The
  port copied it and its catcher went the opposite way to the cabinet
  (CATCH-REVIEW C3).
- **evidence**: 0x46d41b..0x46d429 reads `getState(ebx-1 = 0xf)` into `esi`
  and `getState(0x10)` into `eax`; 0x46d42e tests `esi` FIRST and jumps to
  0x46d577, whose tail 0x46d674..0x46d696 is `5.0 (0x487fa8) > v ?
  v*v*6.0 (0x487c14)`; the 0x10 arm ends at 0x46d550..0x46d572 with
  `v > -5.0 (0x487f64) ? v*v*-6.0 (0x49da9c)`. Both fall to `v*30.0`
  (0x49046c) at 0x46d698.
- **status**: open

### S2 - `m46d360` - the grace arm zeroes the wrong half-width (`src/catchpaddle.cpp:165-166`)

- **why**: the C zeroes a per-lane copy `h2`; the binary writes 0 into the
  function-wide half, which then persists for the later lanes, side 2 and
  the clamp. The path is dead (`g_1b2ebb4` is never written), so this is
  for correctness of the C only.
- **evidence**: 0x46d7ad stores 0 to `[esp+0x1c]`, the slot the clamp and
  every later lane read the half from (0x46d3cd seeds it).
- **status**: open

### S3 - `SongSelectDirector::update2` @0x446540 - the catch style name drops a `+ 1` (`src/songselectupdate2.cpp:441`)

- **why**: `sprintf(buf, "STYLE_ez2catch%d_%d", g_37dceac, g_37dceb0)`
  names `STYLE_ez2catch0_*`, which no tree ships; the files are 1..10.
- **evidence**: 0x447059 `mov eax, ds:0x37dceac`, 0x44705f `add eax, 0x1`,
  pushed before `g_37dceb0` and the 0x493bb4 format. The same block also
  has an arm the C does not show: 0x447087 tests `g_1b2ef40` and takes the
  `STYLE_%s%d_black_` format (0x493bc8) for the keys modes when it is 0.
- **status**: open

### S4 - `CatchPanel::m46fbb0` @0x46fbb0 - the hold's cap height (`src/catchhold.cpp:52`)

- **why**: `q3gate = capY;` - the binary stores half the sprite height
  there, and the recording's bottom cap is 32 px (half of 64).
- **evidence**: 0x46fd0f stores `xmm2`, which holds `vh * 0.5`, into the
  cap-height slot.
- **status**: open

### S5 - `CatchMainGameDirector::m46cf00` @0x46cf00 - "the count is ONE MORE than the number of lanes" (`src/catchdirector.cpp:189-194`)

- **why**: the comment explains `count - i - 2` by an off-by-one in the
  count that does not exist, and that hides the real behaviour: the mirror
  LEAVES THE LAST ENTRY ALONE. The port mirrored all 13 and put the
  scratch column on a lane the paddle cannot reach (CATCH-REVIEW C9).
- **evidence**: `m46c820` @0x46c820 stores the gds `NumberOfTrack` (13 in
  `System\ez2catch\ez2catch.gds`) at `s[1]` and the entries' SongTrack at
  `s[4 + 4i]`; 0x46cf36 walks `lo` from `ebp+0x10` (entry 0) and 0x46cf4e
  reads `hi` at `(count - i - 1) * 16` = entry `count - 2 - i`. Pairs
  0..11 swap; entry 12 (track 19) never moves. m46cfc0's `sub eax,1` is
  the same rule, not a correction for a +1 count.
- **status**: open

### S6 - `CatchBackGround::m46bc30` @0x46bc30 - the commonbg early return restores `g_d36cb0` (`src/bgscript.cpp:236`)

- **why**: the C restores the REVERSE flip on the `commonbg.scr` +
  video-loaded short-circuit; the binary does not, so after a video-only
  song the flip stays 0. The function's own comment admits the mismatch.
  Unreachable today (catch has no REVERSE row).
- **evidence**: 0x46bca8 jumps to 0x46bdf0, past the `mov ds:0xd36cb0,
  ebx` the other exits run.
- **status**: open

### Comments and names that misled the review (no code change)

- **why**: each of these sent a reviewer the wrong way for a while.
- **evidence / fix**:
  - `src/gamepanels.cpp:4643` - `g_catchOverlay` is not "the debug overlay
    flag the mode runners set": its writers are the song select's EZ2CATCH
    BGA stepper at 0x446f32 / 0x446fd3 (step 1, `EFFECTOR_BLACK`) and the
    title ctor's clear at 0x44ebe4. The quad it gates is the BLACK option.
    `tex` is CatchPanel's `p_opaque.bmp`.
  - `src/bgscript.cpp` header - `g_d36cb0` is the REVERSE vertical flip
    (a quoted block of the reconstruction is left out of this copy)
  - `src/catchpanelgds.cpp:35` - `g_1b2eb6c` is the CV2 flag (only
    runCV2Mix sets it), not "non-standard cabinets".
  - `src/resultctor.cpp:178/1020/1079` - `ResStage.songId` (+0x30) is the
    (a quoted block of the reconstruction is left out of this copy)
  - `src/catchupdate2.cpp` - `CatchNotify::close()` / `setLevel()` are
    KEZPlayer slot 10 `m410230` (teardown: stops both players and every
    entry) and slot 11 `setMasterVolume` (clamped 0..0x7f); the header's
    "the level is handed to the player's sink" is a stop and a mute.
  - `src/catchdirector.cpp:231ff, 300ff` - m46cfc0 / m46d0f0's `rec[2+4i]`
    is the gds KEY pair `m46c820` writes, not a "kind"; KEY mirrors keys
    10-14/18-22/6-9 and SP 15/16/17/23/24/25.
  - `include/players.h` - CatchTrackList +8/+0xc (`end`/`first`) are entry
    0's key pair.
  - `include/backgrounds.h` - `fa4` is the 1st-format flag (set by
    `m46b0e0`, cleared by `m46b9b0`), which also gates `update`'s draw path
    and `update2`'s walker, not only "the judgement notice gate".
  - `src/catchpaddle.cpp:16` - the judging hook does not fire "on each
    change": `setF0` runs every frame for every lane, non-invert arm only.
  - `src/judge.cpp:282` - "catch judge @0x46d790" is the lane loop inside
    m46d360, not a function.
- **status**: open

### Question - what makes EZ2CATCH scroll at 200%?

- **why**: on `playcatch_hits` the original's fruit fall at 0.3195 px/ms
  (48 x 1.6 x 2.00 px a beat at 125 BPM) and its effector readout says
  `x 2.00`; the 5K recording of the same song runs 250%. CatchPanel::update2
  @0x471590 takes `g_speedPercent * 0.01 * g_1b2e708` with no ladder when
  `g_1b2eb6c == 0`, and the only seed found is the keys director's
  `mov ds:0x1b2e890, 0xfa` @0x4241bd. The port now defaults catch to 200%
  from the measurement; the writer would let it cite the rule instead.
- **evidence**: wanted - the instruction that leaves `g_speedPercent`
  (0x1b2e890) at 200 for mode 10 (a watchpoint in the oracle DLL, or a
  scan of every write to 0x1b2e890 / the speed index it is built from).
- **status**: open

## Received 2026-10-09, from the decomp session (`ModeSelectDirector::update` @0x4491b0)

The decomp proved two behaviour bugs in its C against the bytes (decomp
944b16c, f91367b) and asked whether the port inherited them. One it had, one
it never drew; checking the second turned up a third in the same block.

### The cursor strip's target - `f38 * 62` on the first page, not `- 40`

- **why**: the C subtracted 40 on both pages; the bytes pick `k, b` in one
  branch (`xorps` = 0.0 when f9628 == 0, else 28 / 40.0), then one
  mulss/subss.
- **status**: done - **the port was already right, by drawing nothing.**
  The strip is invisible in the original: `f9438` is written by update and
  read by no function (the whole of `src/` and `include/`), and its chart
  `m_1e78` is only ever `seek(0)`'d - the ctor @0x44b8f0 attaches every
  other chart at those offsets and never this one. The port has no strip and
  needs none.

### Two players - the departing casual page draws ScratchMix ALONE, in another row

- **why**: the C drew catch at 161 only when `countListA() != 2` and scratch
  at 242 always. The original is an if/else: one player, catch 161 + scratch
  242; two players, scratch alone at 161 (the f9628 == 4 arm) or 131 (the
  return-to-basic arm) - it pushes 161.0 / 131.0 on the count == 2 path.
- **status**: done (port, this commit) - **the port was wrong**: it skipped
  catch for two players but drew the departing scratch at its own 242.
  `tools/ez2play/title.c` now draws it at 131 (a duo session has no special
  page, so casual always leaves for basic) or 161, offset by a theme's move
  of the plate. Verified with the screen oracle, port half
  (`casual2p-fix`): the entering scratch at y 242, the departing one at 131
  over its five-frame fade.

### Found on the way - casual leaving for special leaves at once

- **why**: the same f9628 == 4 arm eases the casual page out by
  `f9420[3] = f9420[2] * 1.6 + f9420[3]` - course's ease, parked at 512 by
  then - so in one-player play the casual plates are off-screen on the
  first frame. The port slid them out at x 2.6 like every other page.
- **evidence**: modeselectupdate.cpp's f9628 == 4 arm (the `* 1.6f +`
  line, matched); every other departure is the `* 2.6f`.
- **status**: done (port, this commit) - `ease[3] = ease[2] * 1.6 +
  ease[3]` when page 4 follows page 3. Oracle `casual1p-fix`: the casual
  plates' last draw is the frame before the special page is picked.
