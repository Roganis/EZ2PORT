#!/bin/bash
# The sample theme ("Fit"): every element of the classic skin redrawn as a
# panel of new art in its own place and size, on every screen and the play
# field (SKIN-EDITOR-NEXT.md J3) - how a skin fits the game's layout.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See LICENSE.
#
#   EZ2_ROOT=/path/to/game EZ2_EXE=/path/to/EZ2AC_Unpacked.exe tools/mksample.sh [OUT.zip]
#
# The classic screens are written out (ez2play --export-skin, the game's
# data needed only here), EZ2SKIN's sample_theme example redraws them -
# nothing of the game's goes in, only the places and sizes - checks every
# element against the classic's rectangle, and the theme is zipped for
# EZ2SKIN's EZ2PORT window ("Import zip") or the release bundle. OUT
# defaults to ../ez2skin/assets/ez2/fit-theme.zip.
set -eu

here=$(cd "$(dirname "$0")/.." && pwd)
skin=${EZ2SKIN:-$here/../ez2skin}
root=${EZ2_ROOT:?set EZ2_ROOT to the game folder}
exe=${EZ2_EXE:-$root/EZ2AC_Unpacked.exe}
mode=${EZ2_MODE:-5KeyMix}
out=${1:-$skin/assets/ez2/fit-theme.zip}
play=${EZ2PLAY:-$here/build/ez2play}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/cfg" "$work/exports"

# theme screen key -> the export's SCREEN (ranking.ini is the name entry's)
for key in warning title mode modeintro select play result interlude gameover ending name \
           warningshort tutorial play2p totalresult; do
    case $key in
        name) screen=ranking ;;
        *) screen=$key ;;
    esac
    m=$mode
    # the ranking board is a Radio mode's
    [ "$key" = name ] && m=5RadioMix
    # so is the total result
    [ "$key" = totalresult ] && m=5RadioMix
    (cd "$(dirname "$play")" && XDG_CONFIG_HOME=$work/cfg "$play" --exe "$exe" --root "$root" \
        --windowed --mode "$m" --export-skin "$screen" --out "$work/exports/$key" \
        2>&1 | grep -E 'layers|no screens' || true)
done

(cd "$skin" && cargo run --release -q -p ez_game --example sample_theme -- \
    "$work/exports" "$work/fit" --check)

python3 - "$work/fit" "$out" <<'EOF'
import os, sys, zipfile
src, out = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for d, _, files in os.walk(src):
        for f in sorted(files):
            p = os.path.join(d, f)
            z.write(p, os.path.join("fit", os.path.relpath(p, src)))
print(f"wrote {out}")
EOF
