#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# sim.sh [OUTDIR [film]]: builds and runs the interface on this PC; pictures of the screens go to OUTDIR (.ppm).
# With `film`, every picture too, in film.rgb (240x320 at 60 a second: over 1 GB)
set -e; cd "$(dirname "$0")/../.."; o=${1:-$(mktemp -d)}; mkdir -p "$o"
gcc -O2 -c main/gameopts.c -o "$o/gameopts.o"
g++ -std=c++20 -O2 -Wall -fsanitize=address,undefined art/sim/sim.cpp main/gfx.cpp main/ui.cpp main/qr.cpp "$o/gameopts.o" -o "$o/sim"
"$o/sim" . "$o" $2; echo "in $o"
