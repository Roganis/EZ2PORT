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
else
    echo "check.sh: no EZ2_ROOT / EZ2_EXE - the tests that need the game will SKIP"
fi

ctest --test-dir "$build" --output-on-failure "$@"
