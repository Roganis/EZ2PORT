#!/bin/sh
# Configure, build and test the port FROM SCRATCH.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See LICENSE.
#
# WHY THIS EXISTS, rather than cmake and ctest by hand: an incremental
# `cmake --build` can FAIL TO RECONFIGURE and leave the previous binaries in
# place, so `ctest` then passes against a build of code that no longer
# compiles. That happened twice here - once with a duplicate `add_test` name,
# which makes CMakeLists.txt fail outright while every stale test binary still
# runs and reports green.
#
# So this uses a throwaway build directory and never reuses one. It is slower
# than an incremental build and that is the entire point: it is what you run
# BEFORE saying the suite passes, not what you run while iterating.
#
#   ./port/tools/check.sh                 # core + whatever optional deps are present
#   EZ2_ROOT=... EZ2_EXE=... ./port/tools/check.sh    # also the tests that need the game
#
# It runs the suite TWICE when the mingw-w64 cross toolchain and SDL3's Windows
# package are present: once natively and once as Windows binaries through wine,
# because nothing in a Linux build fails when somebody adds a POSIX call to
# ez2core. EZ2_CHECK_WINDOWS=no turns that half off.
#
# Any extra arguments go to ctest, e.g. `./port/tools/check.sh -R session`.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
build=${EZ2_CHECK_BUILD:-$here/build-check}

rm -rf "$build"

# A configure failure must stop everything - it is the exact case this script
# exists to catch, and `set -e` only helps if the steps are separate.
cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" -j"$(nproc 2>/dev/null || echo 4)"

# The game-dependent tests skip themselves (ctest exit code 77) when EZ2_ROOT
# and EZ2_EXE are unset, so this is meaningful either way - but say which run
# it was, because "30/30" means different things.
if [ -n "${EZ2_ROOT:-}" ] && [ -n "${EZ2_EXE:-}" ]; then
    echo "check.sh: with the game data - the tests that need it will RUN"

    # SIX TESTS WANT MORE THAN THE ROOT, and until now nothing gave it to
    # them - they skipped on every run, including the runs that said "with the
    # game data". Each takes its OWN variable on purpose, so that a test
    # cannot pass by rendering whatever another test named; the cost is that
    # each has to be named here.
    #
    # play_autoplay is the one worth caring about: it asserts AUTOPLAY
    # PERFECT, every note KOOL at exactly the theoretical maximum, which is
    # the only end-to-end check the suite has on the scroll and the grader
    # together. It had never run.
    #
    # The picks are the same kind of choice the CMakeLists already makes when
    # it names 10asterios and babydance - a property of the library, not of
    # the run. Anything the tree does not have leaves that test skipping,
    # which is the old behaviour, so this can only add coverage.
    # 10prm because play_bga asserts "bga: scene" and so needs a song whose
    # background is a .str SCENE rather than a movie - 11stargazer has a
    # movie, and picking it made that one test fail while the other five
    # passed. The video path is still covered, by bga_video through EZ2_SPV
    # and by play_bga_video naming 10asterios itself.
    : "${EZ2_CHART:=$EZ2_ROOT/sound/10prm/5keymix1p-10prm.ez}"
    : "${EZ2_SSF:=$EZ2_ROOT/sound/11stargazer/07-Synmelo-07.ssf}"
    : "${EZ2_SCR:=$EZ2_ROOT/bg/Complex/Complex.scr}"
    : "${EZ2_STR:=$EZ2_ROOT/bg/Complex/b3.str}"
    : "${EZ2_SPV:=$EZ2_ROOT/video/11alegend/11alegend.spv}"
    # And the two ORACLE tests, which check the port against the original's
    # own behaviour rather than against itself. oracle_ini decrypts the
    # operator ini the game actually ships; oracle_trace replays a captured
    # cabinet trace, and port/traces/ holds the ones taken so far - newest
    # first, so a fresh capture is picked up without editing this.
    : "${EZ2_INI:=$EZ2_ROOT/EZ2AC.ini}"
    if [ -z "${EZ2_TRACE:-}" ]; then
        EZ2_TRACE=$(ls -1t "$here"/traces/*.trace 2>/dev/null | head -1)
    fi
    export EZ2_CHART EZ2_SSF EZ2_SCR EZ2_STR EZ2_SPV EZ2_INI
    [ -n "${EZ2_TRACE:-}" ] && export EZ2_TRACE
    for v in EZ2_CHART EZ2_SSF EZ2_SCR EZ2_STR EZ2_SPV EZ2_INI EZ2_TRACE; do
        eval "p=\$$v"
        [ -f "$p" ] || echo "check.sh: $v -> $p is MISSING; that test will skip"
    done
else
    echo "check.sh: no EZ2_ROOT / EZ2_EXE - the tests that need the game will SKIP"
fi

# PARALLEL, and the Windows half needs it far more than this one. Measured,
# with the game data, on this machine:
#
#     native            8 s
#     windows, serial 556 s
#     windows, -j     245 s
#
# `wine` costs about five seconds to start and pays it once per test, which is
# most of that 556 but not all of it: `gds_slots` and `pvi_skin` take 31 s
# each because they sweep the whole shipped library through wine's file layer,
# and those two do not get faster. The tests are independent - each writes only
# files it names - and `$@` comes after, so a `-j` you pass yourself wins.
jobs=$(nproc 2>/dev/null || echo 4)

rc=0
ctest --test-dir "$build" -j"$jobs" --output-on-failure "$@" || rc=1

# ---- and the same thing as a WINDOWS binary --------------------------------
#
# THE WINDOWS BUILD DECAYS SILENTLY OTHERWISE. Nothing in a Linux build fails
# when someone adds a POSIX call to ez2core, or a fourth copy of a path
# builder, or a `mkdir(dir, 0777)` - the cross build is where those turn up,
# and it only turns up if somebody runs it. So it runs here, in the script
# whose whole job is to be run before saying the suite passes.
#
# Automatic when the toolchain is there and silent-but-explicit when it is
# not, which is how this script already treats the game data. It needs
# third_party/fetch.sh to have been run; port/WINDOWS.md has the whole story.
#
# The tests go through wine, and:
#
#   - DISPLAY and WAYLAND_DISPLAY are emptied. This is a BUILD script and it
#     must never put a window on somebody's desktop.
#   - a plain Unix path in EZ2_ROOT works as-is - wine maps it through the Z:
#     drive - so nothing has to be translated.
#   - the GL tests skip, and cannot be made to do otherwise: wine deliberately
#     does not pass SDL_VIDEODRIVER or SDL_AUDIODRIVER into a Windows process,
#     so `offscreen` is unreachable. What runs is everything else, which is 49
#     tests including the .spv decoder.
#   - it is SLOW without -j. wine's startup is about five seconds and it is
#     paid once per test.
winbuild=${EZ2_CHECK_WIN_BUILD:-$here/build-check-win}
toolchain=$here/cmake/mingw-w64.cmake

if [ "${EZ2_CHECK_WINDOWS:-auto}" = "no" ]; then
    echo "check.sh: EZ2_CHECK_WINDOWS=no - skipping the Windows cross build"
elif ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    echo "check.sh: no mingw-w64 cross compiler - skipping the Windows build"
elif [ ! -d "$here/third_party/SDL3-3.4.14/x86_64-w64-mingw32" ]; then
    echo "check.sh: no SDL3 for Windows - run third_party/fetch.sh to include"
    echo "          the Windows cross build in this check"
else
    echo
    echo "check.sh: and the same suite as WINDOWS binaries, through wine"
    rm -rf "$winbuild"
    cmake -S "$here" -B "$winbuild" -DCMAKE_TOOLCHAIN_FILE="$toolchain"
    cmake --build "$winbuild" -j"$jobs"
    # The shippable folder is part of the deliverable and can break on its
    # own - a renamed target, a strip that is not there - so it is built too.
    cmake --build "$winbuild" --target dropin

    if command -v wine >/dev/null 2>&1; then
        DISPLAY= WAYLAND_DISPLAY= WINEDEBUG=${WINEDEBUG:--all} \
            ctest --test-dir "$winbuild" -j"$jobs" --output-on-failure "$@" \
            || rc=1
    else
        echo "check.sh: no wine - the Windows binaries were BUILT but not run"
    fi
fi

exit $rc
