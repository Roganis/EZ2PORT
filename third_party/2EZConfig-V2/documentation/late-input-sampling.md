# Late Input Sampling

Moves the frame's idle time from the end to the beginning, so the game reads input
as late as possible before rendering. Cuts input-to-photon latency by roughly
10-12 ms at 60 Hz **without changing the frame rate or skipping anything**.

## Why

The engine's frame is `sample input -> update -> draw -> present`, and the present
blocks until vblank. Because the game is very light, that means:

```
vblank ─┬─ sample input (immediately)
        ├─ render ~2-3 ms
        └─ idle ~14 ms inside the present ─── scan out
```

The frame you see was built from input read at the *start* of a 16.7 ms window, so
it is already a full refresh stale — and the machine spent almost all of that
window doing nothing. Raising the frame rate hides this (it is why the game feels
sharper at 240 fps), but the arcade panel is 60 Hz and much of the game's animation
is frame-tied.

Late input sampling reorders the same frame:

```
vblank ─┬─ idle ~11 ms
        ├─ sample input (now only ~3 ms before it is shown)
        ├─ render ~2-3 ms
        └─ present ── scan out
```

Same vblank, same frame rate, same everything on screen — the input in it is just
much fresher.

## Enabling

```json
{
  "late_input_sampling": true,
  "late_input_margin_ms": 3.0,
  "late_input_budget_ms": 16.67
}
```

`late_input_budget_ms` is optional (0/absent = auto-detect), but pinning it to your
actual refresh period is the most reliable configuration.

Measured on a 60 Hz setup (Wine + DXVK, 1 ms QPC resolution): **~12.8 ms average
sleep, 4 misses in the warmup and none afterwards** — i.e. input→photon cut from
~17 ms to ~4 ms, at an unchanged 60 fps.

Supported build: **EZ2AC FINAL EX** (`ez2ac_fn_ex`). Requires vsync to be active
(the present must block) — with `d3d9.presentInterval = 1` in `dxvk.conf`, or the
equivalent in your ddraw wrapper.

`late_input_margin_ms` is the safety headroom (0.5–12, default 2.0). Lower saves
more latency; raise it if the log reports misses.

## How it decides how long to sleep

It never guesses. On every frame it measures:

- **work time** — how long the game took from frame start to the end of drawing
- **period** — vblank to vblank, i.e. the real refresh interval

Then `sleep = period − worst_recent_work − margin − penalty`, where

- **worst recent work** is the slowest of the last 16 frames, not the average — the
  sleep has to leave room for a bad frame, or every hitch becomes a missed vblank;
- **period** is the **20th percentile** of the last 32 intervals. The minimum looks
  correct in theory (a missed vblank is a multiple of the refresh, so the smallest
  sample should be the refresh) but is far too fragile: one short interval from a
  screen transition or swapchain rebuild drags the estimate down for 32 frames.
  The percentile keeps the conservative bias — underestimating costs a little
  latency, overestimating costs dropped frames — while tolerating a fifth of the
  window being garbage;
- **penalty** rises 1 ms on every missed deadline (cap 6 ms) and bleeds off slowly
  as frames come in clean.

If you know your refresh rate, **pin it** with `late_input_budget_ms` (e.g. `16.67`
for 60 Hz). The estimator then has nothing to infer, which removes an entire class
of failure. This is the recommended setup for a fixed cabinet display.

It watches for 60 frames before pacing at all, so both estimates are real before it
acts, and it skips the next sleep entirely right after any miss.

**Missing a vblank costs a whole refresh of latency — worse than not pacing at
all** — so the whole design is biased toward giving ground quickly and reclaiming
it slowly.

The final approach uses a high-resolution waitable timer where available
(Windows 10 1803+), falling back to `Sleep` (the DLL already sets a 1 ms timer
period), then spins the last ~0.6 ms since no timer is exact.

## Reading the log

With `logging_enabled`, every ~30 s:

```
[FramePacing] 1800 frames, avg sleep 11.20 ms, worst work 3.10 ms, budget 16.67 ms, misses 0
```

- **budget** should match your refresh (16.67 ms at 60 Hz). If not, vsync is not
  active and the feature has nothing to pace against.
- **avg sleep** is roughly how much latency you are saving.
- **misses** should be 0, or a handful over a long session. If it climbs steadily,
  raise `late_input_margin_ms` (try 4) — the penalty system will already have
  backed off on its own, so you will see avg sleep drop too.
- **worst work** tells you how much of the frame the game actually needs. If it is
  close to the budget, there is little to reclaim and the machine is the limit.

**A note on timer resolution.** The startup line reports the performance-counter
frequency. If it says COARSE (1 ms, as under some Wine configurations), every
measurement is quantised to a whole millisecond and the margin should be at least
3 ms — a 2 ms margin is only two ticks of headroom and will cost you misses.

**If `timing changed` lines repeat.** They are rate-limited to one per 2 s, so a
steady stream means the present really is unstable (a wrapper or compositor
issue, not the game). Pin `late_input_budget_ms` and the feature will stop
reacting to it. Note that logging is synchronous file I/O on the frame thread:
anything that logs per-frame will itself cause the missed frames it reports.

## Interaction with other features

- **Instant Keysound** is independent and complementary: that one removes input
  latency from the *audio* path (~8 ms), this one from the *visual* path (~11 ms).
- **VSync Frame Pacing patch** — recommended together. That patch makes every mode
  pace on the present, which is exactly what this needs.
- Frame-rate limiters in the wrapper are fine; this measures whatever period it
  actually observes.

## Limitations

- Needs a blocking present. With vsync off there is no deadline to aim at.
- On a machine where the game's work time approaches the refresh period there is
  nothing to reclaim.
- The sleep is applied at every `endFrame`, including menus and loading screens —
  harmless, and bounded by the same budget.
