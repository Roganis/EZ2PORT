# Performance review - a lighter port, 2026-10-02

The owner, from the cabinet: small lag spikes during gameplay with the
classic skin (no theme, no scenes) at 480p, and a request for a thorough
review of what would make the whole process lighter. Five areas were read
side by side - the play loop, audio, the background and video, the platform
(GL, pacing, input, lamps), and the process as a whole (build, memory,
menus, OS) - and the strongest claims were then checked by running the port
or reading the code again. Every item says how sure it is:

- **MEASURED** - seen in a run here;
- **CONFIRMED** - the code does it on that path, read twice; the cost is
  estimated;
- **LIKELY** - the mechanism is real, how often it bites is not known.

File and line references are from the review pass; read the code again
before editing.

## Done - 2026-10-02, the same day

Every item below was worked through; what each came to, and what it measured
here. **Nothing has run on the cabinet yet** - the numbers are this machine's,
and the cabinet's trace (the recipe at the end) is the next step.

| # | Commit | What it came to |
|---|---|---|
| P1, P4 | 69b95da | **Texture loads from disk during a song: 2143 in 40 s -> 0.** Combo digits and judgement plates lent from the skin's own loads; every skin and play clip loaded whole before the stage. |
| P2 | 565e695 | A data-folder launch watches files only while the F12 overlay is up (no texture/sound registry); a developer's run sweeps 8 files a 60th of a second, never a burst. |
| P3 | 90335f2 | Lamp reports written by a thread; the game hands over the newest state. |
| P5 | 5a30b22 | The pass that draws is chosen before it starts. **60 Hz emulated: CPU 200 % -> 49 %, 60 presented/s, 0 missed, worst 17.6 ms.** Exact refresh (numerator/denominator), margin per song; `Fullscreen = exclusive`, `EZ2_GL_HARD_SYNC=1`, `EZ2_REFRESH_HZ` to try on the cabinet (WINDOWS.md). |
| P6 | 6fbef35 | Both halves of the shared clock read under the stream's lock. |
| P7, S5, S6, M5 | cddb7f1 | Active-voice list, a 16-bit/44.1 kHz direct mix (same samples as before up to float summation order, 6e-8), one-lock `ezSoundTrigger`, channels made at load, O(1) sound free, paths off the voice struct. |
| P8, P13 | da0f6aa | **A scene's pictures once each: 5fellhound3 load 1804 -> 313 ms, VRAM 1.89 GB -> 189 MB**, picture identical; no frees mid-song; a failed clip asked for once. |
| P9 | 14ccf6d | A movie converts only the frame it shows, uploads only a new one, skips unreferenced frames while behind; fetch-ffmpeg.sh uses the assembly when nasm is there. |
| P10 | cd333d1 | beatmania III pages decode on a thread; a due change is finished on its frame. Mean work per frame across a change 2.5 -> 0.4 ms, picture identical. |
| P11 | 635a617 | The audio clock runs on the wall clock after a second without a device position (silent, no freeze); `ezAudioRecover` reopens the output at the next stage. |
| P12 | 181ec98 | Hot-plug opens/closes only the device named; lamps reopen when the board comes back. |
| S1 | 365031f | Quads stream through one unsynchronized-mapped buffer; textures, array, blend and combiner uniforms set only when they change. **Mesa: 89 -> 62 us a drawn frame**, seven screens and the lune select pixel-identical. |
| S2, S5 | e131520 | Expiry and judge scans start at the first unjudged note; trace getenvs read once. |
| S4 + log | ea37f0b | The data-folder launch frees a console window that is its alone; the log restarts past 2 MB while running. |
| S8 | 748c922 | Data-folder launch: above-normal process and game-thread priority (`EZ2_PRIORITY=normal` to undo). |
| M1, M2 | 048fc87 | A missed lookup on Windows is one stat; song.ini parsed once until it changes; **the 512 user-song folder cap is 8192.** |
| M3, M4 | 4523314 | The manifest watcher follows the inspector's level; native text plates rasterised once a session (48 MB cache). |
| M4, more | 2026-12-23 | The song list's titles and small discs are read and rendered on a thread of their own, ahead of the cursor (`platform.h`, `ezTexturePrefetch`; `select.c`, `select_prefetch`), and every ready row is uploaded at once. A category switch filled in 250 ms at one row a frame; it is up at once now, on a single core too, at 60 fps. `EZ2_PREFETCH=0` is the old way; `EZ2_TRACE_SCREENS=1` prints how long each list took. |
| text index | 558cca6 | The text manifest looked up by hash. |

Not done, on purpose:

- **S3** (two pumps a pass): after P5 only the 60 drawing passes a second pump
  twice, and swapping the second pump for the sticky quit flag would change
  when a quit is heard. Not worth the risk.
- **S7** (the exclusive/ASIO clock read every pass): reading it every pass is
  the point of the late present - judgement uses it - and it is a cheap call.
- **Full draw batching** (merging quads into one draw): S1 took the per-draw
  driver work out; merging would need every state change in the renderer to
  flush, for a frame that is now drawn once a refresh.

## The shape of it

**The spikes are almost certainly the main thread touching the disk and the
USB bus while a song plays.** Nothing in the steady per-frame work is heavy
(1.1 ms a pass here, 4 ms on the cabinet's last measurement), but four
things reach outside the process mid-song, on the frames that matter most,
and each costs milliseconds on Windows (stat/fopen through Defender's filter
driver, a HID write waiting for its USB transfer):

1. every hit reloads the combo digits and the judgement plate from disk (P1);
2. the F12 inspector's file watcher runs on the cabinet, stat'ing up to ~220
   files in one pass, several times a second (P2);
3. every lamp change writes the HID report synchronously (P3);
4. the skin's clips load their pictures on first use, mid-song (P4).

**Then the pacer amplifies them.** The late present redraws the whole frame
on every pass and only presents on the pass that crosses "3 ms before the
vblank" - with 4-5 ms passes on the cabinet, any pass that runs long lands
past the refresh, and the frame repeats (P5).

**This machine hides all of it.** Here a pass is 1.1 ms and the worst of a
2-second window 2-5 ms; the same code on the cabinet's CPU, disk stack and
GL driver is several times slower per item. Confirm on the cabinet with the
recipe at the end.

## Measured here

Classic skin, no themes, 640x480 window, `envy` HD on auto, offscreen:

| | |
|---|---|
| work per loop pass | 1.1 ms mean, worst 2-5 ms per 2 s window (first window 18 ms: the stage's start) |
| loop rate | ~880 passes a second (unpaced offscreen) |
| CPU | ~20 % of one core |
| memory | 186 MB resident, flat across the song |
| threads | 14 (GL driver 5, SDL audio 2, libusb 2, ...) |
| **texture loads from disk during play** | **2143 in ~40 s of play - 276 ms total, worst 1.65 ms** (`EZ2_TRACE_TEXTURES=1`): `Decision_KOOL.abm` and `combo_0..9.abm` on every hit |
| BGA preload | 29 clips / 291 textures in 150 ms (before READY) |

## Gameplay spikes, most likely first

| # | What | Sure | Fix | Size |
|---|---|---|---|---|
| P1 | **Combo digits and the judgement plate reloaded from disk on every hit.** `ez2_skin_on_combo` (scene/skin.c ~1630-1663) runs `resolve()` + `ez2_bga_clip_set_texture` -> `ezTextureLoad` per digit: path resolve (an absolute path scans the asset root, ezpath.c ~106), fopen, .abm decode, HD-pack probes, `glTexImage2D`, an inspector stat - and frees the last one (`glDeleteTextures` + a linear inspector scan). `ez2_skin_on_judge` (~1608-1623) does the same for `[JudgmentTex]` skins, twice per hold instalment. `[CoolCombo]` is on in 713 of 714 shipped .pvi. | **MEASURED** | The skin already preloads `combo_font[]` under the same names (skin.c ~299): set them with `ez2_bga_clip_set_texture_ref` (the lent path the FX panel uses); preload the judgement plates the same way; skip a digit that did not change. | small |
| P2 | **The inspector's file watcher runs on the cabinet.** main.c:627 `ezInspectEnable(1)` on every non-faithful run; `ezBeginFrame` -> `ezInspectFrame` -> `poll_files` (ezinspect.c:222) every 30 *loop passes* (not refreshes): stat every watched clip (64), sound (64 - the keysounds), manifest (32) and a 64-texture slice in ONE pass. Also a stat per texture/sound load and an O(n) scan per texture free. | **CONFIRMED** | Register without stat'ing; poll only while the overlay is up or `EZ2_INSPECT` is set, never while a stage plays. O(1) close (keep the slot in `EzTexture`). | small |
| P3 | **Lamp output writes the HID report on the game thread.** `ezLightsFlush` (platform/common/ezlight.c:275) -> `SDL_hid_write` for every report slot whenever a lamp changed; key lamps follow the buttons every pass, the neon flips twice a beat. Windows hidapi waits for the overlapped write (a USB interval, more for SET_REPORT on EP0) - on the press frames, and *before* the input pump in the pass. | **CONFIRMED** path, stall estimated 1-3 ms | A lamp writer thread: the game stores the lamp word and signals; the thread writes the latest state (changes coalesce). 2EZConfig's model. | small-medium |
| P4 | **Skin clips load their pictures on first use, mid-song.** Judgement clips (KOOL..MISS), combo units, catcher, ruby (skin.c ~160-346), bt_obj, wait2 and the gauge-over clip (play.c ~2099/2102/2284/4698) open with no textures (bga.c ~1474, "O8"); each draw loads the frame's cells plus one more. First GOOD, first MISS, first 2/3/4-digit combo, the stage-2/3 death - each pays the disk, every stage (the skin is reloaded per stage). | **CONFIRMED** | `ez2_bga_clip_load_all` on every skin/play clip at stage load (an `ez2_skin_warm`). Optionally keep the skin across a credit's stages. | small |
| P5 | **The late present redraws everything every pass, and its timing floats.** (a) The whole frame is drawn, then `ezPresent` decides (gl_platform.c ~954) - 2 of 3 drawn frames are thrown away on the cabinet, which is why its passes are ~4-5 ms, longer than the 3 ms margin: the presenting pass can finish past the vblank. (b) The timeline only re-bases on a swap that blocked >= 2 ms (ezlate.c ~83-152); a driver whose swap returns at once leaves it free-running on SDL's `refresh_rate` - 60.00 against a 59.94 Hz CRT mode drifts into a periodic repeat. (c) `SDL_WINDOW_FULLSCREEN` without `SDL_SetWindowFullscreenMode` is SDL3's **borderless desktop** fullscreen - DWM composited unless the driver promotes it. (d) The margin only grows (+0.5 ms per miss to 8 ms) and is never reset. | **CONFIRMED** design; which case the cabinet is in is unknown | Decide at the top of the pass (`ezPresentDue(lead)`): every pass pumps, judges, plays keysounds and lamps; only the due pass draws and presents. Exclusive mode: `SDL_GetClosestFullscreenDisplayMode(640,480,hz)` + `SDL_SetWindowFullscreenMode`. Period from `refresh_rate_numerator/denominator`. Anchor the phase (a `glFinish` after the gated swap, RetroArch's hard sync, or vblank timestamps). Reset/decay the margin per song. Log the swap-duration spread under `EZ2_TRACE_FRAMES` first. | medium |
| P6 | **The shared-mode audio clock can be read torn.** `audio_time_raw_ms` (ezaudio.c ~599) reads `g_frames_mixed` under `g_lock`, releases it, then `SDL_GetAudioStreamQueued` under SDL's stream lock - which `feed` holds while mixing. A read in between sees the old `mixed` and the new `queued`: raw one chunk (~10 ms) low, the interpolated clock pins at `last_out`, then jumps. A field that stalls a frame and leaps. `Audio = shared` (the default) only. | **CONFIRMED** race, frequency unknown | `SDL_LockAudioStream` around both reads, or publish `mixed - queued` from inside `feed`; ignore a raw that does not advance when updating `step`. | small |
| P7 | **Game thread and mixer serialise on one lock.** `mix_into` (ezaudio.c ~171-213) holds `g_lock` while walking *every registered sound* (all the chart's samples, ~2 channels each); each keysound takes the lock 4-5 times (Volume, Pan, Stop, Play, stop old - play.c ~291-314); the clock read takes it every pass. First hit on a voice creates its channel (calloc + `realloc` of the registry under the lock, play.c ~273-287). Priority inversion with the MMCSS/ASIO thread. | **CONFIRMED**, ~0.1-0.4 ms per wait | An active-voice list for the mixer; one locked `ezSoundTrigger(v, gl, gr)`; channels created and registry reserved at load; later a single-producer command ring. | medium |
| P8 | **The BGA keeps a separate texture copy per .scr record and frees sections mid-play.** `ez2_bga_preload` (bga.c ~1209) opens a section per record and `ezTextureLoad` has no path cache: `5fellhound3` loads 4499 textures for 132 unique (~1.1 GB of RGBA8 against ~35 MB); a 25-song sample, 7394 loads for 2040. Each record switch then `glDeleteTextures` a whole section (bga.c ~1111-1133) plus the inspector scan, ~3 times a second on dense scenes - and Windows drivers page evicted textures back on first draw. | **CONFIRMED**; counts from `ez2bga` over the shipped bg/ | A scene-level texture table keyed by resolved path, owned by `ez2_bga`, freed at close; sections take textures as `lent` (the flag exists). Fixes load time, memory and the mid-play frees together. | medium |
| P9 | **Video decodes on the main thread, and catch-up converts every frame.** media/video.c ~268-284 inside `ez2_bga_draw`; after a hitch up to 4 frames are decoded and *each* goes through `sws_scale`/`to_rgba` (~226); the texture is re-uploaded on every draw even without a new frame (bga.c ~1075-1088, ~1920-1928). | **CONFIRMED** | Convert only the last decoded frame; upload only when a frame was decoded; `skip_frame = AVDISCARD_NONREF` while behind. Later a decode thread with a 2-3 frame ring. ffmpeg is built `--disable-x86asm` (fetch-ffmpeg.sh ~105): building with nasm is a cheap decode win. | small (first part) |
| P10 | **beatmania III songs only: sprite pages inflate on the main thread**, one ~4 MB page a frame after each scheduled change (bm3bga.c ~87-124); straddling cells re-decode pages on first draw (~141-232). | **CONFIRMED** | Inflate on a worker, upload on the main thread; or preload the scheduled scenes at stage load. | medium |
| P11 | **Audio device loss freezes the stage** (not a hitch): exclusive WASAPI `continue`s on errors and its clock returns 0 (ezwasapi.c ~328-352, ~556); ASIO's reset request is ignored (ezasio.c ~335-343). Worth holding against the open "freezes" question (cabinet 2026-09-12). | **CONFIRMED** | Fall back to the wall clock and reopen the device on `AUDCLNT_E_DEVICE_INVALIDATED` / reset request / clock failure. | medium |
| P12 | **One joystick hot-plug event closes and reopens every joystick** (ezpad.c ~606-614) - 10-100+ ms if the Arduino re-enumerates mid-song, and the lamp handle is never reopened (lamps dark until restart). | **CONFIRMED**, rare | Open/close only the device the event names; reopen the lamp handle. | small |
| P13 | A clip that failed to load is retried every frame in its window (bga.c ~1145, ~1154-1163). None in the shipped data; themes and user packages could hit it. | **CONFIRMED**, 0 shipped cases | Mark failed events and skip them. | small |

## Steady cost - a lighter frame

| # | What | Fix | Size |
|---|---|---|---|
| S1 | **One draw call per quad, no state caching** (gl_platform.c ~2391-2485): every quad re-binds its stages (5 calls), VAO/VBO, `glBufferData` of 160 bytes, `glDrawArrays`; `ezSetBlend` re-issues `glEnable` + `glBlendFuncSeparate`, `ezSetCombiner` re-uploads 7 uniforms. AMD's Windows GL is slow per call - plausibly most of the cabinet's pass. | Cache bound texture/blend/combiner; stream quads into one ring VBO; merge runs of same-state quads into one draw. | medium |
| S2 | **O(chart) loops every pass**: the expiry scan and `draw_playfield` walk every note from index 0 (play.c ~4016, ~1416) - the draw runs `ez2_scroll_y` + 3 skin lookups for every unjudged note, even far above the screen; the press paths (`keysound_pick`, release, judge scans) also start at 0. | A first-live-note cursor (per lane for presses); break the draw once notes pass the top. | small |
| S3 | Two event pumps per pass (`ezBeginFrame` and play.c ~3224); `ez2_pad_frame` runs twice. | Drop the second; use `ezPlatformQuitRequested()`. | small |
| S4 | **The exe is a console program and every log line is flushed** (Subsystem 3 in `build-win/dropin/ez2play.exe`; ezlog.c ~51-131). Console writes are synchronous into conhost, and a click on the console (QuickEdit) blocks the game outright. ~30-40 `printf` lines per stage load. | `WIN32_EXECUTABLE` for the drop-in (or `FreeConsole()` when run from a data folder); buffer the log, flush at screen changes and exit. | small |
| S5 | Uncached `getenv` on event paths: `EZ2_TRACE_VOICES` per keysound and release (play.c ~303, ~3685), `EZ2_TRACE_SCREENS` (~3368), `EZ2_TRACE_TEXTURES` per load. msvcrt's takes the environment lock. | Statics. | small |
| S6 | Mixer inner loop: per voice-frame, cross-file calls to `ez2_ssf_src_frame` / `ez2_ssf_sample` (an integer divide and a switch) (ssf.c ~80-172); no LTO across the `ez2core` static library. | A specialised inline 16-bit mono/stereo loop with a 32.32 fixed-point step; optionally `INTERPROCEDURAL_OPTIMIZATION`. | small-medium |
| S7 | Exclusive/ASIO clock read every pass (`IAudioClock_GetPosition`, `getSamplePosition`) - ~800 kernel/driver calls a second. | Once per present, extrapolated with GetPosition's QPC stamp. | small |
| S8 | No process or main-thread priority (only the WASAPI render thread has MMCSS). | Optional setting: `ABOVE_NORMAL_PRIORITY_CLASS` + MMCSS "Games" or `SDL_THREAD_PRIORITY_HIGH` on the main thread. | small |

## Menus and between screens

| # | What | Fix | Size |
|---|---|---|---|
| M1 | **A missed lookup reads the whole directory, on Windows too** (ez2/vfs.c ~49-63) - NTFS is already case-insensitive, so it never finds anything. `ez2_usersongs_asset` misses for every *shipped* song and enumerates every user-song folder (472 here): each song-select row, each cursor move, the eyecatch, preview and result. | `#ifdef _WIN32` a stat miss is "absent"; a key -> folder map built when the songs are merged. | small |
| M2 | **User songs are merged again on every credit** (main.c ~1294 -> songdb.c ~311 -> usersongs.c ~301-367): stats and `song.ini` parse for ~472 packages, a `realloc` per entry, a linear find each - an estimated 50-300 ms between mode select and song select. **And `MAX_PKG = 512` silently drops folders past 512 - the owner is at 472.** | Merge once per session (or when the folder's mtime moves); grow geometrically; lift the cap. | small |
| M3 | The menu manifest watcher (screens.c ~450-466) re-opens and hashes watched manifests every 30 frames. | Behind the same dev switch as P2. | small |
| M4 | Native text plates rasterised at 2x always (gl_platform.c ~1697), no cache across screens/rows. | Scale to the output; a session LRU keyed by path, scale, language. | small |
| M5 | Stage teardown frees ~6000 sounds, each a linear scan under the lock (play.c ~1646, ezaudio.c ~793-809) - tens of ms between songs. | Free in bulk, or an index per sound. | small |

## Footprint

- `EzSound` carries `tpath[512]` + `file[1024]` inline: ~1.6 KB per sample and channel, ~10 MB on a big chart, and the mixer walks across all of it (ezaudio.c ~80-96). Paths in a side table.
- Inspector watch entries ~1.2 KB each, thousands with a preloaded BGA - gone with P2.
- The text manifest: ~1000 entries of ~2.6 KB, `find_entry` a linear `strcmp` up to 3 times per texture load (textspec.c ~18-99). A hash.
- BGA duplicate textures (P8) are the big one: up to ~1 GB of GPU memory on the heaviest scenes.
- The log is truncated only at startup (ezlog.c ~66-77): a cabinet left on grows it without limit. Rotate on size.

## Build

- The release build is right: `release.sh` passes `Release` -> `-O3 -DNDEBUG`, stripped, generic x86-64 (safe on an old CPU).
- `check.sh`'s Windows build has no build type and lands on `RelWithDebInfo` (`-O2 -g`): never ship from `build-check-win`.
- ffmpeg without assembly (see P9); no LTO (S6).

## Checked and fine

Keysounds all decoded before READY (nothing loads at trigger time); no
allocation or logging in any audio callback; the exclusive WASAPI thread has
MMCSS "Pro Audio"; the .scr BGA preload covers every record; missing clip
cells are asked for once; the oracle, scene trace and draw list cost nothing
when off; no `glFinish`/`glGetError`/`glReadPixels` on the play path;
`ezTextureUpdate` uses `glTexSubImage2D`; the plugin pipe writes once per
stage; tempo lookups are cursor-based; SDL3 sets 1 ms timer resolution and
`SDL_Delay` uses the high-resolution waitable timer on Windows 10 1803+
(**on an older Windows, `Sleep(1)` is 15.6 ms - check the cabinet's build**).

## Order

1. **The spikes, all small**: P1, P2, P4, P6, then P3 (a thread). One cabinet
   run after these says how much of the complaint is left.
2. **The pacer**: P5 with a cabinet trace before and after (swap-duration
   spread, missed count), and exclusive fullscreen.
3. **Lighter frames**: S1, S2, S3, S4, S5.
4. **The background**: P8 (memory and load time too), P9, P10.
5. **Between screens**: M1, M2 (and the 512 cap now), M4, M5.
6. **Robustness**: P11, P12, P13.

## Measuring on the cabinet

A batch file beside `ez2play.exe`:

    set EZ2_TRACE_FRAMES=1
    ez2play.exe

`ez2port\ez2play.log` then carries a line every 2 s: passes, mean and worst
pass, swap time, presented / skipped / **missed**. A missed count above 0
during a song is a visible hitch; the worst pass says how long. Before and
after P1-P4 is the comparison that matters. `EZ2_TRACE_TEXTURES=1` lists
every texture load with its cost - but it prints to the console, not the
log; run from a console window (`ez2play.exe 2> tex.txt`) to keep it.
