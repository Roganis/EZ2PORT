# The Windows build

The goal is one folder you copy onto a cabinet or a desktop and run: the exe,
the DLLs it needs, and nothing to install. This is where that stands and what
was decided along the way.

## Building it

    port/thirdparty/fetch.sh          # SDL3's Windows package
    port/thirdparty/fetch-ffmpeg.sh   # optional: the .spv video backgrounds
    cmake -S port -B port/build-win -DCMAKE_TOOLCHAIN_FILE="$PWD/port/cmake/mingw-w64.cmake"
    cmake --build port/build-win -j8
    ctest --test-dir port/build-win
    cmake --build port/build-win --target dropin

and `./port/check.sh` does all of that on its own - 266 s from nothing to both
suites green, of which 245 s is wine - it builds and runs the
suite natively and then again as Windows binaries, whenever the cross toolchain
and SDL3's Windows package are there. That is the thing that keeps this from
decaying: nothing in a Linux build fails when somebody adds a POSIX call to
`ez2core`, and the three defects at the top of this file are exactly what that
looks like when nobody is checking.

`build-win/` is then the shippable folder - the build copies `SDL3.dll` in
beside the executables, because there is no system-wide SDL on the machine this
is going to.

**mingw-w64, not MSVC.** The port is C99 and uses `dirent.h` in two places that
matter - `ez2/vfs.c`'s case-insensitive resolver and eight of the tests - and
MSVC has never shipped one. mingw does, and its `dirent` works correctly
against a Windows filesystem, so one resolver serves both platforms instead of
a second one existing only to go untested. MSVC stays possible; it costs a
`FindFirstFile` rewrite of `vfs.c` and, on the evidence of the cross build,
nothing else.

## Where it stands

Everything compiles and links; 49 of the port's tests run as Windows binaries
under wine and all 49 pass, including decoding a real `.spv` movie. The native
build is unchanged: 49 of 49.

The three things the port did that Windows could not do, and what happened to
each:

* **`mkdir(dir, 0777)`** - the only actual compile error in the tree, and it
  was the same twelve-line `mkdir -p` helper copy-pasted into `ez2play`,
  `ez2input` and `ez2lights`. mingw's `mkdir` takes one argument. Now one
  `ez2_vfs_makedirs` in `ez2/vfs.c`, three copies gone.
* **`ez2/vfs.c`'s `_WIN32` branch** - it short-circuited to the literal path on
  the reasoning that a Windows filesystem matches case itself. True, but
  `ez2_vfs_child` then returned *success for a child that is not there*, which
  is the opposite of what `vfs.h` promises, and `ez2_vfs_child_ext` could not
  answer "the one `.gds` in this folder" without reading the directory. The
  branch had never been run. It is gone; the real resolver runs on both.
* **`test_vfs`'s spelling assertions** - it checked that a resolved path came
  back with the *disk's* spelling, which only a case-sensitive filesystem can
  deliver. What every caller actually needs is that the path **opens**, so that
  is what it asserts now, with the spelling checked additionally where case
  matters. Which of the two applies is *probed at runtime*, not `#ifdef`'d:
  `_WIN32` is not the question, since a Windows build on a case-sensitive share
  and a Linux build on an exFAT stick both exist.

## Dropping it in a folder

`ez2play.exe` copied into a data folder and started with no arguments at all
now finds everything itself. Verified on Windows, run from an unrelated working
directory against a real 36-entry `Final EX` folder:

    root: Z:/.../Final EX (the folder this executable is in)
    exe:  Z:/.../Final EX/EZ2AC.exe (found in the folder)
    cfg:  Z:/.../Final EX/ez2port

Three separate defaults, and each one is a probe rather than an assumption:

* **The asset root** is the executable's own directory - but only if a `sound`
  and a `system` are sitting beside it, either spelling (`ezAssetRootHere`).
  The port's own build tree has neither, so a developer running
  `build/ez2play` is unaffected and `--root` still wins.
* **The game executable** the cipher key tables come out of is found by TRYING
  each `.exe` in the folder, not by guessing a name. It cannot be guessed: this
  folder holds six, the shipped `EZ2AC.exe` is packed, and the unpacked copy a
  person makes gets whatever name they felt like. The key tables coming out
  cleanly is the test - `2EZConfig.exe` is correctly rejected. When several
  exes are present and none works, it says so, which is a fixable message where
  the old "cannot read CHART.ez as a chart" was not.
* **The settings** go in `ez2port/` inside that same folder, so the folder a
  cabinet operator copies arrives with its key bindings, lamp wiring and screen
  mode intact. The precedent is the game's own: `EZ2AC.ini` lives in the data
  folder, because a cabinet is one machine with one player and the folder is
  the unit people copy.

`ez2input.exe` and `ez2lights.exe` follow the same rule, and that is not
cosmetic - they *write* the files `ez2play` reads, so a disagreement about
where those live would make a binding appear to work and then be ignored.
End to end on Windows:

    wine ez2input.exe --bind KEY1 D
    Key1 -> D
    wrote Z:/.../Final EX/ez2port/keys.ini
    wine ez2input.exe --show   ->   Key1 = D

Behind all four settings files is one resolver, `ez2/cfgdir.c`: an override
first, then `$XDG_CONFIG_HOME/ez2port`, then `~/.config/ez2port`, then
`%APPDATA%\ez2port`. It replaced **four hand-written copies** of the same eight
lines - `portcfg.c`, `lampcfg.c`, `ez2play.c` and `ez2input.c` each had one -
and all four returned "nowhere" on Windows, since neither `HOME` nor
`XDG_CONFIG_HOME` is set there. `tests/test_cfgdir.c` pins every branch by
moving the environment out from under it, so the Windows order is checked on
Linux and the Linux orders on Windows.

Not handled, and stated rather than hidden: a data folder on read-only media
gives a path that cannot be written. The save fails and says so. Nothing
silently falls back, because a setting that saved somewhere other than where it
was read from is worse than one that did not save.

## The folder you actually copy

    cmake --build port/build-win --target dropin

stages `port/build-win/dropin/` - 12 MB, of which 5.2 MB is SDL and 5.5 MB is
the game with a video decoder, a PNG/JPEG decoder and four audio decoders
statically inside it:

    ez2play.exe  ez2lights.exe  ez2input.exe  SDL3.dll  README.txt  fonts/  text/

    5.5 MB       76 KB         164 KB        5.2 MB    8 KB        844 KB  224 KB

The build directory is not that folder: it holds 31 test executables beside
the three tools, and "copy these four and ignore the other forty" is an
instruction people get wrong. `README.txt` is the whole setup story in one
page - copy the files in, put an unpacked EZ2AC executable beside them, run
`ez2play.exe`.

(`ez2play.exe` was 2.4 MB when this was first written and only decoded WMV.
The bmson importer's codec list - OGG/FLAC/MP3/WAV keysounds, PNG/JPEG/BMP
jackets, and the H.264/VP8/VP9 a bmson's own BGA arrives as - is the rest of
it. Still one file, still nothing to install.)

## The bundle you hand somebody

    ./port/release.sh

does the whole thing: fetches SDL3 and cross-builds the minimal ffmpeg if they
are not there, configures, builds, stages the drop-in folder, and writes
`port/dist/ez2port-b<build>-win64/` plus a zip of it. The build number in the
name is the one the title screen shows (`cmake/version.cmake`), so a person
reporting a bug from the title bar names a folder that exists.
`--no-build` packages whatever `build-win/` already holds.

**The zip has two folders and they are not alternatives.** `dropin/` is what
gets copied onto the cabinet; `source/` is the tree it was built from, plus
`thirdparty/ffmpeg-7.1.tar.xz`. That is not tidiness - `ez2play.exe` links a
static ffmpeg under LGPL-2.1, which wants the library's source *accompanying*
the binary and the executable relinkable, and the port itself is GPL-3, which
wants its own. Two separate downloads is how the second one goes missing.
`THIRD-PARTY.txt` at the top of the zip is the notice page for everything
inside the binaries: SDL3, ffmpeg, zlib, the two fonts, stb_truetype, the
vendored 2EZConfig, and the Steinberg ASIO headers the Windows ASIO backend
compiles against.

The source half is `git ls-files`, not `git archive HEAD`: the binaries beside
it were built from the working tree, and a source folder that does not rebuild
them is worse than none. It also means nothing gitignored can reach the zip -
no build tree, no fetched third-party binary, no keytable dump, nothing
decrypted out of the game. Two things are left out on purpose: the decomp half
of the repository, which the port does not link and does not need to build, and
`docs/DISTRIBUTION.md`, which is the owner's internal assessment of the
project's legal exposure rather than part of the corresponding source.

## A log, because nobody watches a console on a cabinet

Everything worth reading when something is wrong goes past in a window that is
gone by the time anybody asks. So when `ez2play` is running from a data folder
- the cabinet case - it also writes `ez2port/ez2play.log`:

    ---- 2026-09-01 02:20:56 -----------------------------------
    root: C:/Games/Final EX (the folder this executable is in)
    exe:  C:/Games/Final EX/EZ2AC_Unpacked.exe (found in the folder)
    cfg:  C:/Games/Final EX/ez2port
    ezPlatformInit: CreateWindow: Couldn't create window: File not found.
    ez2play: platform init failed

It is a **tee, not a redirect**: `platform/common/ezlog.c` hooks `SDL_Log` and
forwards to whatever function was installed before it, so someone running from
a terminal to debug something still sees everything. Two sources have to be
caught, because the platform layer speaks through `SDL_Log` and the tools
through `printf` - hence `ezLogf`/`ezLogErrf` beside the hook. It **appends**
rather than truncating, since a crash you restart from is exactly when you want
the previous run, and truncates past a megabyte so a cabinet left running for a
month does not fill its disk. Flushed line by line, because the run worth
reading is the one that did not exit cleanly.

A developer's run out of a build tree writes nothing it was not asked to
write; `--log FILE` is how you ask.

## Two things this turned up

**`fopen` was already clean.** Text-mode reads are the classic Windows-only
data-corruption bug, so every `fopen` in the port was audited: 25 `"rb"` and 16
`"wb"`, no text mode anywhere. Nothing to fix, which is worth recording so
nobody audits it twice.

**A wrong `--exe` blamed the wrong thing.** `load_keys` has always checked the
cipher key tables and always said the right thing about them - but it was
called after the song table had been opened, and the song table is encrypted
with those same tables. So pointing `--exe` at the wrong executable failed as

    ez2play: no song table for mode 'StreetMix' under <folder>

which blames the mode, the folder, or the game's data - anything but the one
thing that was wrong. The check now runs where the executable is settled,
before the first thing that depends on it, and the message names the
executable. Found by pointing `--exe` at `2EZConfig.exe`; the drop-in path
never picks a wrong one, but a person naming it can.

## Video: a 2.4 MB executable with a WMV decoder in it

The `.spv` backgrounds are ASF carrying WMV1/2/3, which is why they need
libavcodec at all - there is no small standalone WMV decoder worth having.
The prebuilt Windows ffmpeg packages are around **70 MB of shared DLLs**
covering every format there is, and five codec DLLs beside the exe is the
difference between a drop-in folder and an install.

So `thirdparty/fetch-ffmpeg.sh` cross-builds a minimal one instead:
`--disable-everything`, then the ASF demuxer and the WMV decoders back on, no
x86 assembly, static. It takes a couple of minutes. LGPL, not GPL - none of
its decoders need `--enable-gpl`, and LGPL-2.1-or-later combines fine into
this project's GPL-3.0-or-later.

The same ffmpeg is what the bmson importer decodes with (`media/audio.c`,
`media/image.c`), so the minimal build also carries the keysound formats a
bmson folder ships - OGG Vorbis, WAV, FLAC, MP3 - and the jacket formats,
PNG (with a cross-built static zlib, since mingw-w64 has none), JPEG and
BMP. The first cut of the script had only the movie codecs, and on the
cabinet a dropped-in bmson converted its charts and none of its samples:
the importer logged every keysound "missing or undecodable" while the
`.ez`/`.ezi` came out fine, and the Linux build never showed it because it
links the distribution's full ffmpeg. The script writes the component list
it built into `ffmpeg-win/.components` and rebuilds when the list changes.
After pulling a change to it, re-run the script, then clear CMake's cached
pkg-config answer before rebuilding - the cache remembers the OLD library
list (it had no `-lz`, and the link failed on `inflate`):

    sh thirdparty/fetch-ffmpeg.sh
    cmake -U '__pkg_config_checked_FFMPEG' -U 'FFMPEG_*' -U 'pkgcfg_lib_FFMPEG_*' \
          -S . -B build-win -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/mingw-w64.cmake"
    cmake --build build-win -j"$(nproc)"

    ez2play.exe   1.8 MB   no video
                 14.5 MB   + static ffmpeg, unstripped
                  2.4 MB   + static ffmpeg, stripped   <- what ships

The staging target strips, because that folder is what people copy and the
symbols stay in the build tree where a backtrace can still find them. The whole
game with a video decoder in it is smaller than the build directory's copy
without one.

**Verified decoding on Windows**, which needed a new test to be possible at
all. `bga_video` renders a frame through the platform layer and so needs a
display - it skips on any headless box, and under wine SDL cannot reach a video
driver at all, so nothing checked the decoder there. `tests/test_video.c` needs
no window: open, decode forward, look at the pixels. Against the shipped
library, as a Windows binary under wine:

    Z:/.../Final EX/video/10anti/10anti.spv
    256x256 wmv3, 30.00 fps, 141.20 s
    ok:   the frame is a picture, not a zeroed buffer - more than 1% of its
          pixels are non-black
    ok:   asking for a time already covered holds the frame rather than
          seeking backwards
    PASSED

It runs on Linux too, and pins two behaviours the header promises that nothing
was checking: that a repeated clock read does not seek backwards, and that
rewind works, which is what a looping screen background needs.

One trap worth writing down, because the error message points at the wrong
thing: `CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY` stops `find_library` looking
outside the listed roots, so a directory on `PKG_CONFIG_LIBDIR` but *not* on
`CMAKE_FIND_ROOT_PATH` gets its `.pc` file read and then fails to link with

    ld: cannot find -lavformat
    ld: have you installed the static version of the avformat library ?

which reads as a missing library rather than a missing search path. Both lists
need the directory.

## What is left, and it is all the same thing

Two items, and both are the same missing ingredient - a Windows machine, or at
least a display:

* **The game has never drawn a frame on Windows.**
* **Exclusive audio has never opened**, because wine does not implement it.
  Everything else about the backend is verified.

Neither is a known defect; they are the parts that cannot be reached from here.

**Why the frame cannot be drawn.** Everything up to the window works - root,
exe and config discovery, the key tables, a decoded `.spv`, 49 tests - and then
`CreateWindow` fails, because wine's `windows` video driver needs an X or
Wayland display and this is a headless build box.

SDL's own drivers cannot be steered around it either: **wine deliberately does
not propagate `SDL_VIDEODRIVER` or `SDL_AUDIODRIVER`** into the Windows process
- it strips exactly those two, so that a game shipping its own SDL is not
broken by the host's settings. Every other variable in the test suite reaches
the exe; those two do not. So `offscreen` is unreachable, the GL tests skip
honestly (`EZ2_SKIP_IF_ABSENT` -> 77) rather than failing, and the first real
frame has to be drawn by somebody with a display.

To close it: build the drop-in folder, copy it into a data folder beside an
unpacked EZ2AC executable, and run `ez2play.exe`. Whatever it says will be in
`ez2port/ez2play.log` next to it.

## The audio switch: shared, exclusive, ASIO

`settings.ini`'s `Audio` key, the TEST MENU's AUDIO row and
`--audio-backend shared|exclusive|asio` are the same three-way switch, and
`--audio-device` (or `AudioDevice`) says which device within the chosen path.

| | what it is | what it costs |
| --- | --- | --- |
| `shared` | the system mixer, like any other program | the default; always works |
| `exclusive` | the endpoint outright, via WASAPI | holds the device |
| `asio` | an ASIO driver, by CLSID | holds it, and needs one installed |

**Every one of them falls back to shared rather than refusing to start**, and
says why. That is what makes the switch safe to leave on a cabinet: the folder
is copied to a machine with no ASIO driver and the game still runs.

**A device id means different things under different backends**, and that is
the one real trap. Endpoint `0` and ASIO driver `0` are both "0" and are not
the same device, so stepping the AUDIO row rebuilds the AUDIO DEVICE row under
it and resets it to AUTO - keeping the old number would point at whatever
happened to be first in the other backend's list, which is the kind of setting
that looks applied and is not. `--audio-devices` prints both lists for the same
reason: someone running it is deciding *which* backend, so showing only the
one already selected answers the wrong question.

    playback devices:
      0          Speakers (DSD TECH USB Audio Device Digital Stereo (IEC958))
      1          Speakers (Starship/Matisse HD Audio Controller Analog Stereo)
      2          Speakers (PulseAudio Output)

    ASIO drivers:
      0          WineASIO Driver

`ez2/portcfg.h` holds the enum and `platform.h` mirrors it; `tests/test_layout.c`
checks the two agree, the same way it already checked the anchor enums. A
silent disagreement there would put the game on a different backend from the
one the operator chose, with nothing about the sound to say so.

### The ASIO backend

`platform/common/ezasio.c`. Four things in it are worth knowing:

* **Drivers are enumerated from the registry, not by loading them.** Every
  driver registers under `HKLM\SOFTWARE\ASIO\<name>` with a CLSID, so the
  list can be shown without instantiating anything that might grab the
  hardware or open a dialog. `--audio-devices` stays safe on a live cabinet.
* **The COM apartment has to be STA**, and this is not a preference. ASIO
  drivers register `ThreadingModel = Apartment`; create one from an MTA thread
  and COM correctly marshals it through a proxy, which ASIO drivers do not
  implement. WineASIO refused to instantiate at all under `COINIT_MULTITHREADED`,
  which is how this was found. It is also why `ezAudioInit` tries ASIO *before*
  WASAPI: whichever runs first sets the thread's apartment.
* **The IID is the CLSID.** ASIO has no separate interface id - the class *is*
  the interface - so `CoCreateInstance` is passed the same GUID twice. Every
  ASIO host does this and nothing else works.
* **ASIO hands out one buffer per channel**, not an interleaved one, so the
  conversion deinterleaves as well. Getting that wrong does not fail loudly: it
  plays, at half speed, with the channels smeared.

It is C with a hand-declared vtable, like the rest of the platform layer -
which is safe here **only because this is x86-64**. On 32-bit Windows an ASIO
driver's own methods are `__thiscall` while its IUnknown three are `__stdcall`,
and that mismatch is the classic reason hand-rolled 32-bit ASIO bindings crash.
On x64 there is one calling convention.

Sample formats handled: int16, int24, int32 and float32, all little-endian. A
driver wanting anything else is refused at open time rather than started and
fed noise. The buffer size is the driver's **preferred** size, not its minimum:
the minimum is often a number the hardware cannot sustain, an ASIO underrun is
an audible click with nothing underneath to hide it, and lowering it belongs in
the driver's own control panel.

**What was verified, and what was not.** Enumeration, selection by index and by
name, the settings round-trip, the failure path and the fallback all run under
wine against the real WineASIO registration. **No ASIO stream has ever opened
here**: WineASIO's `CoCreateInstance` returns `E_ACCESSDENIED` (0x80070005) on
this box even under `pw-jack`, and the cause looks like the install rather than
the port - `wineasio64.dll` has been copied into the prefix's `system32` *and*
`syswow64`, and a wine builtin is a PE stub that is only meaningful paired with
its `.so` in `/usr/lib/wine/x86_64-unix/`. A stray stub in the prefix shadows
the properly-paired builtin. Deleting those two copies is the thing to try; it
is somebody's wine prefix, so this port has not touched it.

## Why WASAPI exclusive is still the default, not ASIO

The Linux build has `--audio-exclusive`, which takes an ALSA device outright
and is worth 2-3 ms (LATENCY.md). Windows needs the counterpart, and there were
two candidates.

ASIO is now implemented and selectable. It is not the DEFAULT, for three
reasons - and a fourth that turned out to be wrong, recorded here because it
was the one that felt decisive at the time.

> **The licence argument is void, and it was the strongest one.** This
> originally read "ASIO cannot be shipped": the SDK is Steinberg's, the
> vendored header says `(c) 1997 - 2019, Steinberg Media Technologies GmbH`,
> and its licence required a signed agreement and barred redistribution - which
> a GPL-3 binary cannot satisfy in either direction. **That stopped being true
> in October 2025**, when Steinberg dual-licensed the ASIO SDK under GPLv3
> alongside the proprietary agreement (VST3 went to MIT at the same time). The
> published SDK is **2.3**, which is the version of the header in this tree.
> So ASIO *can* go in a GPL-3 binary now, provided GPLv3 is complied with -
> source disclosure and notices - and the ASIO name and logo remain trademarks
> whose use is optional under the GPLv3 route.
>
> The three reasons below stood on their own and still do, so the decision has
> not changed. But it now rests on the practical arguments rather than on a
> hard legal bar, and **ASIO is a legitimate option for later** rather than a
> closed door - see the note at the end of this section.

1. **"Drop it in and run" rules ASIO out anyway.** WASAPI has been in every
   Windows since Vista. ASIO needs a vendor driver, and hardware without one
   needs ASIO4ALL - which is an install step, on a machine you were promised
   not to have to set up, and which is itself a WDM/KS wrapper offering nothing
   WASAPI exclusive does not already give.
2. **It is the same shape as the path that already exists.** `ezAudioExclusive-
   Device`, the device enumeration behind `--audio-devices`, the fallback to
   shared when the card is busy, the `AudioDevice` key in `settings.ini` - all
   of it is written and tested. WASAPI exclusive slots into that seam; ASIO
   would need its own device vocabulary.
3. **Hypersonik agrees.** 2EZConfig's own audio library has both, and its
   `asio-out.cpp` opens by describing itself as a translation of the WASAPI
   backend - "WASAPI-exclusive -> ASIO translation approach ported from
   spice2x". WASAPI exclusive is the reference implementation there too.

### Where ASIO wins, and why it is still not the default

A cabinet with a real interface and its vendor driver already installed - which
is a lot of them, since 2EZConfig ships an ASIO output and people use it. That
is why the switch exists. It is a *third* backend behind the same seam, never a
replacement: a folder copied onto a machine with no ASIO driver has to keep
working, and only `shared` is guaranteed to.

### What it turned out to be: a whole second output path

The Linux exclusive path is four lines - point SDL's ALSA backend at a raw
`hw:` device and SDL still owns the stream, the callback and the clock.
**SDL's WASAPI backend has no exclusive mode at all**, and no hint changes
that, so Windows needed its own `IAudioClient`, its own render thread and its
own clock: `platform/common/ezwasapi.c`, 586 lines of COM.

The mixer is *not* duplicated. It was lifted out of the SDL callback into
`mix_into`, which both output paths call, because this codebase has already
paid for having two mixers: `ez2render`'s offline one and this one disagreed
about where a sample ends, and every 22.05 kHz sample - 8% of the library, 48%
of one song - was cut in half until the rule moved into `ez2/ssf.h`.

Four things in it are load-bearing and each was chosen rather than defaulted:

* **`WAVEFORMATEXTENSIBLE`, not `WAVEFORMATEX`.** Exclusive mode negotiates the
  hardware's own format, and a fair number of drivers reject the plain struct
  for anything but 16-bit - only the extensible form can state a channel mask
  and a valid-bits count. Formats are tried 16-bit integer first: every
  endpoint supports it in exclusive mode, and the game's samples are 16-bit
  anyway, so anything wider would only add a conversion.
* **The `AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED` retry.** When the requested period
  does not divide the device's buffer alignment, the documented recovery is to
  ask what size the client settled on, compute the period *that* implies, throw
  the client away - it cannot be re-`Initialize`d - and start again. Skipping it
  makes the backend fail on a large fraction of real hardware.
* **MMCSS "Pro Audio" on the render thread.** At a 3 ms period a
  normal-priority thread misses its deadline the moment anything else wants the
  core, and in exclusive mode there is no mixer underneath to paper over it.
* **`IAudioClock` for the clock**, not a counter of frames we handed over.
  Judgement reads `ezAudioTimeMs`, so it has to be what the device has actually
  rendered. It is a better clock than the shared path's, which has to infer the
  same number by subtracting what is still queued.

**Naming a device.** WASAPI identifies an endpoint by a GUID no one can type,
so `--audio-exclusive` takes an *index* (`1`) or a case-insensitive *substring
of the friendly name* (`Analog`), and `--audio-devices` prints both. Bare
`--audio-exclusive` means `default` - the endpoint Windows itself is already
using, which unlike Linux's `hw:0,0` is not a guess. It cannot be the empty
string: empty means "stay shared" to `ezAudioExclusiveDevice`, so a bare flag
would have silently done nothing.

**What was verified here, and what was not.** Enumeration, device selection by
index and by name, every failure path and the fallback all run under wine
against this machine's three real endpoints:

    ezAudioInit: exclusive 9 unavailable (device 9: there are only 3 render
                 endpoints) - falling back to the shared device
    ezAudioInit: exclusive nosuchcard unavailable (no render endpoint's name
                 contains "nosuchcard") - falling back to the shared device
    ezAudioInit:   [0] Speakers (DSD TECH USB Audio Device Digital Stereo)
    ezAudioInit:   [1] Speakers (Starship/Matisse HD Audio Controller Analog)
    ezAudioInit:   [2] Speakers (PulseAudio Output)

and the shared path plays with a clock that advances correctly (121 ms after a
120 ms sleep). **Exclusive mode itself has never succeeded here**, because
wine's WASAPI answers `AUDCLNT_E_UNSUPPORTED_FORMAT` to every exclusive format
on every endpoint - its PulseAudio backend does not implement exclusive at all.
So the negotiation, the realign retry and the render thread are written against
the documented contract and compile and link, but the first real exclusive
stream will open on a Windows machine, not here.

That is also the honest answer to a 48 kHz-only card: 44.1 kHz exclusive fails,
and it falls back to **shared** rather than resampling into an exclusive stream
- resampling is exactly what exclusive mode exists to avoid, and the system
mixer does it better than we would.


## Reading a cabinet from its log (2026-09-05)

Two switches, both environment variables, both writing to `ez2port/ez2play.log`
beside the data folder (`set EZ2_TRACE_FRAMES=1` in the same cmd window, then
`ez2play.exe`):

* `EZ2_TRACE_FRAMES=1` - every two seconds: frames, fps, the mean and worst
  frame time, and the mean split into `swap` (the vsync wait and the GPU) and
  `rest` (the game's own work). A 30 fps cabinet with `swap` near 30 ms is
  GPU-bound or held to every second refresh; with `rest` near 30 ms it is
  CPU-bound. On the development machine the play loop's `rest` is 0.1-0.4 ms
  and the paced screens sit at 16.7 ms, which is the pacer's sleep.
* `EZ2_TRACE_TT=1` - every turntable axis reading and every synthesised
  scratch edge, with the time. A wrapping POSITION axis runs 32767 to -32768
  and back as the wheel turns; a VELOCITY axis climbs with speed and returns
  to 0 at rest. The second kind needs `:vel` on its binding in keys.ini
  (ez2/keyconf.h), or every slowdown reads as a reversal - a double scratch.

`EZ2_VSYNC=0` turns the swap interval off (1 forces it on); the driver's
default otherwise. With it off the frame trace shows the machine's own rate
rather than a multiple of the refresh. `--wide 0` draws at 640x480, a quarter
of the fill of the 1440x1080 canvas: if the rate jumps, the machine is
fill-bound.

**Since 2026-10-02 (PERF-REVIEW.md)** the play loop draws only on the pass
that presents, so in a song the trace's frames are presented frames (60 a
second on the CRT), `skipped` counts the passes in between that only pumped,
judged and sounded, and `missed` is the number that matters - a refresh with
no new frame. Things to try on the cabinet, one at a time, reading `missed`
and the worst frame:

* `Fullscreen = exclusive` in settings.ini (or the test menu's PORT SETTINGS):
  a display mode of the window's size - 640x480 at the CRT's own rate -
  instead of SDL3's borderless desktop fullscreen, which DWM composites.
  **The default for a data-folder launch since 2026-10-03**: with hard sync
  it "solved the framerate completely" on the cabinet. A settings.ini that
  already says `Fullscreen = on` keeps it - change that line by hand.
* `HardSync = on` in settings.ini (**on by default since 2026-10-03**;
  `EZ2_GL_HARD_SYNC=0|1` overrides it): a `glFinish` after each presented
  swap, so a driver whose swap only queues (the cabinet's AMD GL returns in
  0.2 ms) still puts the late present's timeline on the frame's real finish
  every refresh.
* `EZ2_REFRESH_HZ=59.94` (or whatever the CRT really scans at): the pacer's
  refresh, when the mode reports a rounded one. The rate now comes from the
  mode's numerator/denominator, so this is for a driver that lies.
* `EZ2_PRESENT_MARGIN_MS` as before; a miss widens it for the rest of the song
  only, and every song starts from the setting again.
* `EZ2_PRIORITY=normal` undoes the above-normal process and thread priority
  the data-folder launch now takes.

`EZ2_TRACE_TEXTURES=1` lists every texture load with its cost (to the
console, not the log - run it from a cmd window with `2> tex.txt`): during a
song there should be none at all. The data-folder launch lets go of a
console window that is its alone, so a run from Explorer has no window to
click into; from a cmd window the output stays.
