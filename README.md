# port/ — the recompilation

A native, portable build of EZ2AC from the reconstructed sources in `../src`,
using modern APIs instead of DirectDraw7 / DirectSound / DirectInput.

**Start here:** `../docs/PORTING.md` (the analysis and the seams), then
`OWNERSHIP.md` (the rules for working alongside the decomp session), then
`../docs/PORT-WORKQUEUE.md` (what is missing, ordered by what actually runs).

## Status

Two things work end to end.

* **The file cipher.** `ez2/crypt.c` decrypts the game's `.ini`, `.ez` and
  `.ezi`, ported from `../wip/crypt.cpp`. Validated against the real game: the
  actual `EZ2AC.ini` comes back as readable INI whose keys are exactly the ones
  the decomp's *matched* readers ask for, and re-encrypting reproduces the file
  byte for byte.
* **The graphics seam.** `platform/sdl/` opens a window and implements the
  frame loop, both fill primitives, textured quads, blending, texture loading
  and path resolution. Audio, input, the cabinet and the 3D camera are stubs
  marked TODO with the address each owes.

Reading `KGraphics` against the seam changed it materially - `platform.h` is at
revision 2 and `../docs/PORTING.md` section 7 records what was wrong and why.
Short version: the boundary was in the right place, but the seam described a 2D
sprite blitter and `KGraphics` is a fixed-function multitexture D3D7 device.

## Build

    cmake -S port -B port/build
    cmake --build port/build
    ctest --test-dir port/build

SDL3 is optional - without it the core and the crypt tools still build, which
is what keeps the cipher testable on a machine with no graphics.

The `oracle_ini` test skips itself unless you point it at the real game:

    EZ2_EXE=original/EZ2AC_Unpacked.exe \
    EZ2_INI="/path/to/Final EX/EZ2AC.ini" ./port/build/test_oracle

## Layout

    ez2/crypt.[ch]        the file cipher (from ../wip/crypt.cpp)
    ez2/keytable.[ch]     key tables, loaded at runtime from the game exe
    tools/ez2crypt.c      decrypt/encrypt CLI
    tools/ez2gfxdemo.c    drives the platform seam; also the headless smoke test
    tests/                golden-file (self-contained) and oracle (skippable)
    platform/platform.h   the seam - everything the game needs from the machine
    platform/sdl/         the portable implementation (SDL3)
    platform/win32/       DDraw7/DSound/DInput reference implementation (todo)
    shims/                COM-shaped adapters so reconstructed code compiles
                          unchanged against the seam (todo)
    OWNERSHIP.md          who may edit what, and why
    REQUESTS.md           changes the port needs in src/ or include/

## The key tables are not here, and must never be

The cipher needs 512 bytes of the original executable's `.rdata`. Those are the
game's data: `ez2/keytable.c` extracts them at run time from a copy you already
own, and the repo carries only their addresses and a digest. Same rule as
`original/` - no bytes, ever.

## Principle

One codebase, two targets. The port builds from the **same** `../src` and
`../include` as the decomp, with the platform layer swapped:

    PLATFORM_WIN32_ORIGINAL   the original behaviour, kept for diffing
    PLATFORM_PORTABLE         SDL + a modern renderer

Do not fork the sources. The moment there are two trees, the decomp stops
feeding the port and both rot.

## Two things that will save you a week

1. **Read `../wip/` first.** 27 functions there are fully decoded and merely
   un-*matched* — stalled on register allocation, which a port does not care
   about. For this project they are finished code. Several are on the critical
   path.
2. **You have an oracle, and it is not in this repo.** The full runnable game,
   its data, and an open-source launcher WITH SOURCE are at
   `/path/to/Final EX/`. See docs/PORTING.md section 5 for how it
   boots (GE-Proton + pwasio + DXVK) and what is there. Never commit anything
   from it.

   Cheapest first validation: `EZ2AC.ini` there is encrypted with the game's own
   cipher, and the decomp already has that cipher in `../wip/crypt.cpp`. Decrypt
   the real file and check you get readable INI - no window, no audio, no
   graphics needed.
