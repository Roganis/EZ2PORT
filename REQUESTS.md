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

*(no requests yet)*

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
  pump, released → tick. Worth a look if 0x41fb20 is ever reconstructed.
- **One correction to the reading of the commit @0x42fd90:** the
  below-threshold press branch at **0x42ff5a never clears `pay`** — only the
  above-threshold branch does (0x42fe73, restored at 0x42ff4d). The recon's
  `pay = 0;` at the top of that `else` is not in the binary; a hold head under
  `Panel+0x38` commits like a tap. And the release average is confirmed dead:
  `pay` cleared at 0x4300f1, gate at 0x43014e, no `flag = 0` commit in 778
  live events across both traces.
