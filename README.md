# port/ — the recompilation

A native, portable build of EZ2AC from the reconstructed sources in `../src`,
using modern APIs instead of DirectDraw7 / DirectSound / DirectInput.

**Start here:** `../docs/PORTING.md` (the analysis and the seams), then
`OWNERSHIP.md` (the rules for working alongside the decomp session), then
`../docs/PORT-WORKQUEUE.md` (what is missing, ordered by what actually runs).

## Status

Groundwork only. `platform/platform.h` defines the seam; nothing is implemented.

## Layout

    platform/platform.h   the seam - everything the game needs from the machine
    platform/win32/       DDraw7/DSound/DInput reference implementation (todo)
    platform/sdl/         the portable implementation (todo)
    shims/                COM-shaped adapters so reconstructed code compiles
                          unchanged against the seam (todo)
    OWNERSHIP.md          who may edit what, and why
    REQUESTS.md           changes the port needs in src/ or include/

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
