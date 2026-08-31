# Latency, measured

Measured 2026-08-31 on the owner's machine, not estimated. Every number below
came from a run; where something is *not* measured it says so.

Machine as found: Wayland, PipeWire, an desktop GPU, a **240 Hz** display
(4.17 ms a refresh), output on the motherboard analog sink.

## The short answer

| path | the port's own share | the system's share | total |
| --- | --- | --- | --- |
| press -> **judgement** | ~0.65 ms mean, ~1.3 ms worst | keyboard + kernel, not measured | ~2-9 ms |
| press -> **picture** | ~1 ms | ~4-8 ms compositor + scanout | ~5-9 ms |
| press -> **keysound** | ~1 ms | ~11 ms audio chain | **~12-15 ms** |

**The audio chain is the long pole**, at roughly two to three times the video
path. That is the number to attack if any is attacked. For scale: a typical PC
rhythm game lands 20-40 ms; an arcade cabinet with dedicated hardware is under
5. The port sits well inside PC territory.

**Judgement accuracy is a separate question and is not affected.**
`ezAudioTimeMs` counts frames the device has actually consumed and subtracts
what is still queued, so the game's "now" is what the player HEARS. A constant
output latency shifts what you feel, never what you are graded against.

## Input: ~0.65 ms mean, and the structure guarantees it

`ezPlatformPump` drains SDL at the top of `ezBeginFrame` (tools/ez2play.c:6766)
and `ezInputEvents` is read 45 lines later, before any drawing - so an event is
judged in the same frame it arrives. The events carry **SDL's own timestamp**
(`e.key.timestamp`, platform/gl/gl_platform.c:463), not the time the port got
round to looking, so the figure is honest.

The worst case is an event landing just after a pump: it waits one loop period.
Interactive the loop is 0.315 ms of render plus an `ezSleepMs(1)`, so **~1.3 ms**,
mean half that. A previous instrumented run measured **0.6 ms mean, 2 ms worst**
over 370 edges, which agrees.

NOT included: the keyboard's own polling (1 ms on a 1000 Hz device, up to 8 on a
cheap one), libinput, and the compositor's delivery. Those are the port's
biggest input unknown and they are outside it.

## Graphics: not the problem

* render **0.315 ms/frame** - 3000 frames of 5KeyMix with the BGA in 0.95 s,
  3173 fps, offscreen on the real GPU;
* **swap does not block**: no `SDL_GL_SetSwapInterval` call anywhere, and the
  default here is **0**. Measured with a real visible window: 400 swaps in
  37.3 ms, **0.093 ms a swap**, 10,723 fps. The compositor does not throttle
  the loop;
* the display then shows it within one refresh, **4.17 ms** at 240 Hz, plus the
  compositor's own pipeline (typically another frame).

So the port renders roughly 770 fps interactively (render + the 1 ms sleep) and
the picture is at most a few ms stale. There is no gain available here worth
chasing.

## Audio: 11 ms of software, and where it goes

From `pw-top` with the game running:

    node             QUANT  RATE   BUSY     ERR
    ez2play            256  44100  10.9us     0     the port's mixer
    alsa_output..analog 256  48000   9.3us     5     the sink

* the port's stream buffer is **256 frames at 44.1 kHz = 5.80 ms**, and
  PipeWire grants the request exactly (`SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES`);
* the sink runs **256 frames at 48 kHz = 5.33 ms**;
* between them PipeWire **resamples 44.1 -> 48** (pw-top marks the node `=`);
* the mix callback costs **10.9 us** and logged **zero xruns**.

So ~11.1 ms of software, plus the ALSA hardware buffer and the analog stage.

### The one change worth considering

**256 -> 128 frames would save 2.9 ms**, and PipeWire grants it: asking for 128
returns 128 (2.90 ms) and even 64 returns 64 (1.45 ms). Zero xruns at 256 says
there is headroom. It is one constant in `platform/common/ezaudio.c` and trivial
to put back if anything crackles - which is exactly what that file's own comment
already says to do in reverse.

Not changed unilaterally: it trades glitch margin for latency on the owner's
hardware, and only they can say whether it holds up over a long session.

### And one that is NOT worth it

Running the mixer at 48 kHz would drop PipeWire's resampler and save 0.47 ms of
buffer. **Don't.** The port's own resampler is nearest-neighbour
(`platform/common/ezaudio.c:119`) and **167,909 of the 179,542 shipped samples
are 44.1 kHz** - so matching the graph would push 93% of the library through the
crude path to save half a millisecond. Keeping 44.1 kHz puts the library on the
fast path and lets PipeWire's proper resampler do the conversion. The current
choice is right.

Writing a real resampler would change this, and would be worth it for the 7% of
off-rate samples on its own merits.

## What is not measured here

* the keyboard's hardware and driver path;
* the compositor's internal pipeline depth;
* the ALSA hardware buffer and the analog output stage.

All three are outside the port. An end-to-end figure would want a high-speed
camera or a loopback rig, which is the only way to settle them.
