#!/bin/sh
# Configure, build and test the port FROM SCRATCH.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See LICENSE.
#
# WHY THIS EXISTS, rather than the three commands in README.md: an incremental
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
#   ./port/check.sh                 # core + whatever optional deps are present
#   EZ2_ROOT=... EZ2_EXE=... ./port/check.sh    # also the tests that need the game
#
# Any extra arguments go to ctest, e.g. `./port/check.sh -R session`.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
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

ctest --test-dir "$build" --output-on-failure "$@"
