# Instant Keysound

Fires a lane's keysound from the input poll thread the moment the button edge is
seen, instead of waiting for the game's next frame to notice the press.

## Why

The game samples input once per frame and triggers the keysound in the same pass,
so the sound is quantised to the frame boundary: **0–16.7 ms of delay, ~8 ms on
average**, on top of the output path. That is a large share of the total
press-to-sound latency on a modern PC, and unlike output latency it is not fixed by
ASIO/WASAPI — it is in the game loop itself.

The DLL's I/O poll thread already sees every edge within ~1 ms (it is what emulates
the I/O board), so it can play the sound immediately.

| Path | press → sound |
|------|---------------|
| Stock DirectSound on Windows 10/11 | ~40–80 ms |
| + Hypersonik ASIO/WASAPI output | ~15–30 ms |
| + Instant Keysound | **~6–12 ms** |

Judgement, scoring, visuals and frame pacing are **not** affected — only when the
sound starts.

## Enabling

Per game, in the game's settings (`instant_keysound`):

```json
{ "instant_keysound": true }
```

Requires a supported game build; currently **EZ2AC FINAL EX** (`ez2ac_fn_ex`).
Other builds need their offsets added to `kBuilds` in
`src/2ez-dll/ez2dj-io/instant_keysound.cpp` — see "Porting to another build".

Best paired with `hypersonik` + `hypersonik_asio`, which cut the *output* half of
the latency the same way this cuts the *input* half.

## How it works

The engine's sound object (`KEZPlayer` — the player the main-game director owns)
exposes one self-contained trigger as **vtable slot 32**:

```
__thiscall playLaneKeysound(int lane)
```

It resolves the lane's nearest chart record to the current song clock, binds that
record's sample to one of the lane's two round-robin DirectSound voices, applies the
record's volume and pan, and plays it. Crucially it **never consults the judge** — a
press always sounds the lane's keysound whether it hits, misses, or is a stray. So
calling it ~8 ms early is behaviourally identical, just sooner.

Nothing is reimplemented: the poll thread calls the game's own function. The DLL
patches that one vtable slot so it can

1. learn the live player pointer,
2. learn which lane each button maps to, and
3. swallow the game's duplicate trigger a frame later.

### Button → lane calibration

Lane indices differ per mode (5-key, 7-key, Club, Space…), so instead of shipping a
table per mode the DLL learns the mapping at runtime: a button edge is left pending,
and when the game's own trigger arrives a frame later carrying a lane number, the
pending button is bound to it. **One press per button per mode**; every press after
that is instant. Ambiguous cases (two edges inside the same window, or a lane already
claimed) are skipped rather than guessed, so a chord never mislearns.

This means the first press of each button in a new mode is stock-latency. There is no
configuration or per-mode maintenance.

### Thread safety

The engine already drives this exact code path from two threads: its own sound pump
thread plays auto/BGM keysounds through the same bind/volume/pan/play helpers while
the main thread handles presses. The pump holds the player's lock (a Win32
auto-reset event on the player object) while doing so, and the DLL takes the same
lock — with a **4 ms timeout**, so a busy engine can never stall the poll thread; a
press that cannot get the lock simply takes the stock path.

A hook on the player's destructor clears the cached pointer, so the DLL never calls
into a freed object when a song ends or the screen changes.

### Dedupe

After the poll thread plays a lane, the game's own trigger for that lane within
**30 ms** is swallowed. The flag is set *before* playing, so if the game's frame
lands between the two, the result is a swallowed duplicate rather than a doubled
sound. 30 ms covers a dropped frame while remaining far below any real retrigger
interval (a 30 ms repeat would be 2000 BPM sixteenths).

## Known limitations

- **First press per button per mode** is stock latency (calibration).
- The early call reads the song clock ~8 ms sooner, so a press landing within ~8 ms
  of the exact midpoint between two notes in the same lane can pick the neighbouring
  record's sample. Rare, and the "wrong" pick is the same one the game itself would
  have made had the press arrived a frame later.
- Keys modes only in v1. Turntable/scratch keysounds still take the stock path
  (the same trigger is used, so extending it is mostly a calibration question).
- If the game is not playing a chart (`playing` flag clear), nothing fires.

## Porting to another build

Add a row to `kBuilds` with, for that executable:

| Field | Meaning | FINAL EX |
|-------|---------|----------|
| `vtableRva` | KEZPlayer vtable | `0x887D0` (VA `0x4887D0`) |
| `triggerSlot` | slot index of `playLaneKeysound` | `32` (vtable + `0x80`) |
| `dtorRva` | `~KEZPlayer` | `0x10390` (VA `0x410390`) |
| `lockOffset` | player + N → lock event HANDLE | `0x7250` |
| `playingOffset` | player + N → nonzero while playing | `0x7274` |

To find them in another build: locate the in-game press handler's virtual call
`mov ecx,[screen+X]; mov eax,[ecx]; call [eax+0x80]` — the target is the trigger,
and the object's vtable is the KEZPlayer vtable. The lock and playing flag are the
`WaitForSingleObject`/`SetEvent` handle and the idempotence flag in the player's
`play()` method.

Analysis and full disassembly-level notes:
`EZ2DECOMP/docs/judge-timing.md` (§ "Tier-2 RE: the complete on-hit keysound chain").
