#!/bin/bash
# The recorded runs EZ2SKIN ships (its crates/ez_game/src/samples.rs): every
# screen once, and a stage of play, so a skin is tried against what the game
# tells it without running the game (SKIN-EDITOR-NEXT.md F3).
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See LICENSE.
#
#   EZ2_ROOT=/path/to/game EZ2_EXE=/path/to/EZ2AC_Unpacked.exe tools/mkrecs.sh [OUT.zip]
#
# MKRECS_ONLY="warningshort title" records only those runs and replaces
# their entries in OUT, keeping every other one.
#
# OUT defaults to ../ez2skin/assets/ez2/recordings.zip. Each run records with
# EZ2_SCENE_RECORD (no scene library needed) under a throwaway config, so the
# player's own theme and settings stay out of it. A run goes round until
# the timeout (and is killed outright 15 s later: a run can hang on its way
# out in the audio layer); it is cut where its first screen comes back (3 s or more in) -
# one round of a screen, one stage of a --select session with its result and
# name entry; the Radio session is kept whole (the board comes at its end).
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
root=${EZ2_ROOT:?set EZ2_ROOT to the game folder}
exe=${EZ2_EXE:-$root/EZ2AC_Unpacked.exe}
out=${1:-$here/../ez2skin/assets/ez2/recordings.zip}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
only=${MKRECS_ONLY:-}
mkdir -p "$work/cfg" "$work/recs" "$work/coin/ez2port"
# Warning (short) is the attract screen of a machine waiting for a coin: it
# ends AT ONCE when a credit is there (WarningShortDirector), and free play
# starts with its latch closed (one credit), so under free play every
# --start round of it is a single frame. It is recorded at a price.
printf '[Port]\nCreditCoins = 1\n' > "$work/coin/ez2port/settings.ini"

run() { # NAME SECONDS ARGS...   (CFG=dir: another config folder)
    local n=$1 s=$2
    shift 2
    if [ -n "$only" ] && [[ " $only " != *" $n "* ]]; then
        return
    fi
    XDG_CONFIG_HOME=${CFG:-$work/cfg} EZ2_SCENE_RECORD=$work/recs/$n.ez2rec \
        timeout -k 15 "$s" "$here/build/ez2play" --exe "$exe" --root "$root" --windowed --wide 0 \
        "$@" > "$work/recs/$n.log" 2>&1 || true
    echo "$n: $(wc -c < "$work/recs/$n.ez2rec") bytes"
}

for s in title mode modeintro warning interlude gameover ending name tutorial; do
    run "$s" 20 --mode 5KeyMix --start "$s"
done
CFG=$work/coin run warningshort 20 --mode 5KeyMix --start warningshort
run play-5k 400 --mode 5KeyMix --select --auto
run play-7street 400 --mode 7StreetMix --select --auto
run play-2p 400 --mode 5KeyMix --select --auto --players 2
run ranking 600 --mode 5RadioMix --select --auto
# the Radio modes' channel select (its eyecatch page: pin Menu page to 2)
run channel 10 --mode 5RadioMix --select
# a Radio course's total result (four made-up stages of the first course)
run totalresult 20 --mode 5RadioMix --start totalresult

python3 - "$work/recs" "$out" "$only" <<'EOF'
import json, os, sys, zipfile
recs, out, only = sys.argv[1], sys.argv[2], sys.argv[3]
# with MKRECS_ONLY, the zip's other entries are kept as they are
kept = {}
if only and os.path.exists(out):
    with zipfile.ZipFile(out) as old:
        made = set(os.listdir(recs))
        kept = {n: old.read(n) for n in old.namelist() if n not in made}
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for f in sorted(os.listdir(recs)):
        if not f.endswith(".ez2rec"):
            continue
        lines, first, t0 = [], None, None
        # the Radio session is kept whole: its point is the board at the end
        whole = f.startswith("ranking")
        for line in open(os.path.join(recs, f), encoding="utf-8"):
            try:
                d = json.loads(line)
            except ValueError:
                break                      # the line the timeout cut short
            if "t" in d:
                t0 = d["t"] if t0 is None else t0
                # the first screen again, 3 s on: a round (a stage) is enough
                if first and not whole and d.get("new") == first and d["t"] - t0 >= 3000:
                    break
                first = first or d.get("new")
            lines.append(line)
        z.writestr(f, "".join(lines))
        print(f"{f}: {len(lines)} lines")
    for n, data in sorted(kept.items()):
        z.writestr(n, data)
EOF
echo "wrote $out"
