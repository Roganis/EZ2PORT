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
# OUT defaults to ../ez2skin/assets/ez2/recordings.zip. Each run records with
# EZ2_SCENE_RECORD (no scene library needed) under a throwaway config, so the
# player's own theme and settings stay out of it. A run goes round until
# the timeout; it is cut where its first screen comes back (3 s or more in) -
# one round of a screen, one stage of a --select session with its result and
# name entry; the Radio session is kept whole (the board comes at its end).
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
root=${EZ2_ROOT:?set EZ2_ROOT to the game folder}
exe=${EZ2_EXE:-$root/EZ2AC_Unpacked.exe}
out=${1:-$here/../ez2skin/assets/ez2/recordings.zip}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/cfg" "$work/recs"

run() { # NAME SECONDS ARGS...
    local n=$1 s=$2
    shift 2
    XDG_CONFIG_HOME=$work/cfg EZ2_SCENE_RECORD=$work/recs/$n.ez2rec \
        timeout "$s" "$here/build/ez2play" --exe "$exe" --root "$root" --windowed --wide 0 \
        "$@" > "$work/recs/$n.log" 2>&1 || true
    echo "$n: $(wc -c < "$work/recs/$n.ez2rec") bytes"
}

for s in title mode modeintro warning warningshort interlude gameover ending name tutorial; do
    run "$s" 20 --mode 5KeyMix --start "$s"
done
run play-5k 400 --mode 5KeyMix --select --auto
run play-7street 400 --mode 7StreetMix --select --auto
run play-2p 400 --mode 5KeyMix --select --auto --players 2
run ranking 400 --mode 5RadioMix --select --auto

python3 - "$work/recs" "$out" <<'EOF'
import json, os, sys, zipfile
recs, out = sys.argv[1], sys.argv[2]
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
EOF
echo "wrote $out"
