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
- **status**: open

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
- **status**: open. The port has NOT changed its audio layer on this - the
  behavioural difference (a retriggered keysound ringing on instead of being
  cut) wants confirming against the real game first.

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
- **status**: open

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

- **status**: open. The port draws the holder at its twin's origin
  (833 - f_20c6c0, 317) rather than the ctor's pinned (322, 316), because
  the twin's is rewritten every frame and a stacked pair almost certainly
  shares one - that is a guess and the real arm would settle it.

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
- **status**: open, and **the title's scanline is now CONFIRMED REAL** -
  the project owner checked the cabinet 2026-08-30 and its title screen
  has a scanline. That is the SECOND of these confirmed after m_c07c4, so
  the pattern is not a coincidence and the remaining six should be treated
  as missing ticks rather than dead art until someone says otherwise. The
  port draws the title's scanline now (over the background chart, under
  the logo - the position is by analogy with the mode select's own, since
  the tick is the missing part); it draws none of the other six.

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
- **status**: open.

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
- **status**: open, informational.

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
- **status**: open.
