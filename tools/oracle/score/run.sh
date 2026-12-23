#!/usr/bin/env bash
# The differential oracle: the ORIGINAL's own scoring code against the port's.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
# `../../src/scorerank.cpp` is verified byte-identical to the original at
# 0x472b40, so compiling and RUNNING it is not a description of the game's
# behaviour - it is the behaviour. This script builds it with the decomp's own
# VC7.1 toolchain under Wine, builds the port's equivalent with the host
# compiler, runs the same sweep through both and diffs.
#
# It needs no game data, no window and no cabinet, which is what makes it
# runnable in CI. What it does need is the decomp toolchain in tools/; without
# it the script skips rather than fails.
#
#   port/tools/oracle/score/run.sh [-v]
set -u

# ROOT is the decomp checkout (src/, include/, wip/, tools/msvc71). The port
# left the EZ2DECOMP repo on 2026-09-28 and sits at EZ2-projects/port,
# so the decomp is two folders above this checkout unless $EZ2DECOMP says otherwise.
ROOT="${EZ2DECOMP:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../../../EZ2DECOMP" && pwd)}"
# PORT is this checkout. It used to be $ROOT/port; since the split it is
# wherever this script sits, and the decomp paths must never be used for it.
PORT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
OUT="${TMPDIR:-/tmp}/ez2oracle.$$"
VERBOSE=0
[ "${1:-}" = "-v" ] && VERBOSE=1
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT

CL="$ROOT/tools/msvc71/bin/cl.exe"
LINK="$ROOT/tools/msvc71/bin/link.exe"
if [ ! -f "$CL" ]; then
    echo "SKIP: no VC7.1 toolchain at tools/msvc71 - the oracle needs the"
    echo "      decomp side to build the original's code."
    exit 77
fi

export WINEPREFIX="$ROOT/tools/wineprefix"
export WINEDEBUG="${WINEDEBUG:--all}"
towin() { printf 'Z:%s' "$(printf '%s' "$1" | tr '/' '\\')"; }
export INCLUDE="$(towin "$ROOT/include");$(towin "$ROOT/wip");$(towin "$ROOT/tools/msvc71/include");$(towin "$ROOT/tools/platformsdk/Include")"
export LIB="$(towin "$ROOT/tools/msvc71/lib");$(towin "$ROOT/tools/platformsdk/Lib")"

# ---- 1. the counts to test ------------------------------------------------
# Real charts run a few hundred to a couple of thousand notes; 1..3 are in
# there because the logarithm's first steps are where truncation shows.
COUNTS="1 2 3 4 7 10 33 100 137 343 500 999 1364 2000"

# ---- 2. build the port side and ask it for its maxima ---------------------
cc -O2 -o "$OUT/oracle_port" \
   "$PORT/tools/oracle/score/oracle_port.c" "$PORT/ez2/score.c" \
   "$PORT/ez2/songini.c" "$PORT/ez2/rng.c" "$PORT/ez2/mixparam.c" -I"$PORT" -lm || exit 1

# "count max" pairs - the score grid the oracle side generates its cases from.
PAIRS=$("$OUT/oracle_port" --maxes $COUNTS | tr '\n' ' ')

# ---- 3. build the oracle side with the decomp toolchain -------------------
cd "$OUT" || exit 1
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fooracle_vc.obj "$(towin "$PORT/tools/oracle/score/oracle_vc.cpp")" \
     > cl.log 2>&1 || { echo "FAIL: could not compile the oracle side"; cat cl.log; exit 1; }
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Foscorerank.obj "$(towin "$ROOT/src/scorerank.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/scorerank.cpp"; cat cl.log; exit 1; }
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fosound.obj "$(towin "$ROOT/src/sound.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/sound.cpp"; cat cl.log; exit 1; }
# src/sound.cpp gained KEZPlayer::m40fbf0 @0x40fbf0 (decomp commit e84d584),
# which calls the sample lookup m40f650 @0x40f650 - and that one deliberately
# lives in its OWN TU (the rebind reuses the incoming ecx across the call), so
# the oracle has to link it too. Nothing here CALLS the rebind; without this
# object the whole arm fails to link, which is how it was found.
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fokezplayertable.obj "$(towin "$ROOT/src/kezplayertable.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/kezplayertable.cpp"; cat cl.log; exit 1; }
# The judge arm's function is NOT matched - see the caveat in oracle_vc.cpp.
# It was integrated from wip/judge-grade.cpp into src/judgegrade.cpp at 84.11%
# (this script followed it there 2026-08-29, the same silent-break the sink arm
# had), and the register wall is documented as not closeable - so this arm
# checks the port against the decomp's reading rather than against the
# original. Said out loud here because a reader of this script would otherwise
# assume every object below is byte-verified, and two are not.
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fojudge.obj "$(towin "$ROOT/src/judgegrade.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/judgegrade.cpp"; cat cl.log; exit 1; }
# The sink, and unlike the judge arm above it this one is AUTHORITATIVE:
# PlayerSlot::commit @0x42e620 is matched at 100%, so src/sink.cpp is the
# original's behaviour rather than a reading of it. It lived in wip/ until
# 2cbd88e and this script followed it there; when it matched and moved to src/
# the arm stopped building, silently, because the whole run skips itself where
# the toolchain is absent. Repointed 2026-08-10.
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fosink.obj "$(towin "$ROOT/src/sink.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/sink.cpp"; cat cl.log; exit 1; }
# The grade ladder the stage teardown calls. NOT matched - integrated from
# wip/keysrank.cpp into src/keysrank.cpp at 72.15%, a cross-jump coin flip -
# so anything the sweep checks through it carries the judge arm's caveat, not
# the sink's. Linked rather than stubbed because a stub returning 0 would look
# exactly like a passing test.
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fokeysrank.obj "$(towin "$ROOT/src/keysrank.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile src/keysrank.cpp"; cat cl.log; exit 1; }
wine "$CL" /nologo /c /O2 /MT /GS /EHsc /I"$(towin "$ROOT/include")" \
     /Fooracle_sink.obj \
     "$(towin "$PORT/tools/oracle/score/oracle_sink.cpp")" \
     >> cl.log 2>&1 || { echo "FAIL: could not compile the sink arm"; cat cl.log; exit 1; }
wine "$LINK" /nologo /out:oracle_vc.exe /incremental:no \
     oracle_vc.obj scorerank.obj sound.obj kezplayertable.obj judge.obj sink.obj keysrank.obj \
     oracle_sink.obj libcmt.lib \
     >> cl.log 2>&1 || { echo "FAIL: could not link the oracle"; cat cl.log; exit 1; }

# ---- 4. run both and diff -------------------------------------------------
{ wine ./oracle_vc.exe --rng; wine ./oracle_vc.exe --mix
  wine ./oracle_vc.exe --judge; wine ./oracle_vc.exe --sink
  wine ./oracle_vc.exe --breaks
  wine ./oracle_vc.exe $PAIRS; } 2>/dev/null | tr -d '\r' > oracle.txt
{ "$OUT/oracle_port" --rng; "$OUT/oracle_port" --mix
  "$OUT/oracle_port" --judge; "$OUT/oracle_port" --sink
  "$OUT/oracle_port" --breaks
  "$OUT/oracle_port" $PAIRS; } > port.txt

n=$(wc -l < oracle.txt)
if [ "$n" -eq 0 ]; then
    echo "FAIL: the oracle produced no cases"
    exit 1
fi

if diff -q oracle.txt port.txt > /dev/null; then
    echo "PASS: $n cases, the port agrees with the original's own code"
    echo "      rank @0x472b40   - both grade ladders and the logarithmic"
    echo "                         score maximum, on every ladder step"
    echo "      rand @0x47928f   - the CRT's own generator, 8 seeds x 64 draws"
    echo "                         plus the implicit seed-1 start"
    echo "      setVolume/setPan - @0x40f4a0 / @0x40f550, every note volume"
    echo "                         0..127 across 5 mixes and 5 pan positions"
    echo "      Judge::grade     - @0x426500, dt -40..40 through the shipped"
    echo "                         windows. 84.11% matched: nine instructions"
    echo "                         of fifty differ, all register choice or"
    echo "                         scheduling, enumerated in the wip file."
    echo "      PlayerSlot::commit - @0x42e620, scripted plays through the"
    echo "                         score, combo, gauge and tallies, on all"
    echo "                         THREE scoring states - keys, CV2, and the"
    echo "                         hard option's alternate table (g_1b2ea20 +"
    echo "                         mode 6, EZ2_SCORE_KEYS_ALT). MATCHED at"
    echo "                         100%, so this arm is authoritative."
    echo "      ...and its count/flag - batch commits (the combo moves by"
    echo "                         count while the tally and score move by one),"
    echo "                         a zero flag (scores and drains without"
    echo "                         touching the combo), a non-positive count,"
    echo "                         and CV2's latch under a batch."
    echo "      ...and its BREAK RUN - g_1b5f19c after every commit, the"
    echo "                         gauge-over's counter (>= 50 ends a dead"
    echo "                         stage, 0x429322): keys, CV2, the alt table"
    echo "                         and RubyMix's wait for the latch."
    echo "      ...and TWO PLAYERS - checkBothPlayers @0x42e83e via a real"
    echo "                         second slot: each clamped independently,"
    echo "                         one death sets a sticky down flag with NO"
    echo "                         game over, the raise fires only when both"
    echo "                         are down, and a dead player keeps scoring."
    exit 0
fi

echo "MISMATCH: the port disagrees with the original's own code."
echo "  format: <ladder> <count> <score> <kool> <cool> -> <grade>"
echo
diff oracle.txt port.txt | head -40
[ "$VERBOSE" = 1 ] && { echo; echo "full diff:"; diff oracle.txt port.txt; }
echo
echo "  differing cases: $(diff --unchanged-line-format= --old-line-format='%L' \
    --new-line-format= oracle.txt port.txt | wc -l) of $n"
exit 1
