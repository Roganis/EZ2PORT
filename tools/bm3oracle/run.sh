#!/bin/sh
# Boot beatmania III THE FINAL in MAME and read its background engine.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../../LICENSE.
#
#   tools/bm3oracle/run.sh window     # a window, to play it by hand
#   tools/bm3oracle/run.sh probe      # read the engine's object table
#   tools/bm3oracle/run.sh capture    # photograph the screen
#   FORCE_SCENE=KANBAN tools/bm3oracle/run.sh forcescene
#                                     # the first song plays only that pool scene
#
# `window` is the one a person runs. Everything else is headless and starts from
# the beginning, which is why it has never got past song select: the option
# panel eats the Start button and only a human knows what to press next. Play
# once, SAVE A STATE the moment a song is under way, and every later headless
# run can begin from there instead of from the boot screen.
#
# Everything is set up on first use: the working directory, the ROM paths and
# the two disk images, which take a few minutes to convert and are then reused.
#
#   BM3_CD    the program CD as a .cue (default: $BM3_EXTRACT/cd.cue)
#   BM3_HDD   the hard disk image     (default: $BM3_EXTRACT/hdd.img)
#   BM3_BIOS  the MAME romset zip for bm3final
#   BM3_WORK  where to keep it all    (default: ~/bm3mame)
#   SECONDS_TO_RUN, SHOT_FROM, SHOT_EVERY, STOP_AT, COIN_AT
set -eu

here=$(cd "$(dirname "$0")" && pwd)
script=${1:-probe}
W=${BM3_WORK:-$HOME/bm3mame}
EXTRACT=${BM3_EXTRACT:-/path/to/BM3-extract}
CD=${BM3_CD:-$EXTRACT/cd.cue}
HDD=${BM3_HDD:-$EXTRACT/hdd.img}
BIOS=${BM3_BIOS:-$HOME/Downloads/bm3final.zip}

# The flatpak gets its own environment, so anything the Lua reads has to be
# handed across explicitly.
OUT=${PROBE_OUT:-$W/probe.txt}
MAME="flatpak run --filesystem=$W --filesystem=$here \
      --env=PROBE_OUT=$OUT \
      --env=SHOT_FROM=${SHOT_FROM:-1800} --env=SHOT_EVERY=${SHOT_EVERY:-300} \
      --env=STOP_AT=${STOP_AT:-60000} --env=COIN_AT=${COIN_AT:-2400} \
      --env=FORCE_SCENE=${FORCE_SCENE:-} \
      org.mamedev.MAME"
CHDMAN="flatpak run --filesystem=$W --filesystem=$(dirname "$CD") --command=chdman org.mamedev.MAME"

if ! flatpak info org.mamedev.MAME >/dev/null 2>&1; then
    echo "MAME is not installed. It needs no root:"
    echo "    flatpak install --user -y flathub org.mamedev.MAME"
    exit 1
fi

mkdir -p "$W/roms/bm3final" "$W/snap" "$W/cfg"
[ -f "$W/roms/$(basename "$BIOS")" ] || cp "$BIOS" "$W/roms/"

# THE MACHINE IS bm3final, NOT bm3. This disc is GCC01-JC-A, beatmania III THE
# FINAL; booting it as the first mix (GQ972) stops at the startup screen with
# E801 SECURITY ERROR, which looks like a dongle fault and is the wrong driver.
if [ ! -f "$W/roms/bm3final/gcc01jca01.chd" ]; then
    echo "converting the program CD (a few minutes, once)..."
    $CHDMAN createcd -i "$CD" -o "$W/roms/bm3final/gcc01jca01.chd"
fi
if [ ! -f "$W/roms/bm3final/gcc01jca02.chd" ]; then
    echo "converting the hard disk (twenty gigabytes, once)..."
    $CHDMAN createhd -i "$HDD" -o "$W/roms/bm3final/gcc01jca02.chd"
fi

# A checksum warning on the CD is expected from a re-rip and does not stop it.
# `-video none` still takes snapshots and runs at several times real speed, so
# nothing opens a window.
mkdir -p "$W/sta"

if [ "$script" = "window" ]; then
    # A WINDOW, SOUND, AND THE KEYBOARD. MAME's defaults on this cabinet:
    #   5          insert a coin
    #   1          1 Player Start
    #   Z X C V B  the five keys
    #   Left/Right the turntable
    #   Shift+F7   save a state, then press 1 for slot 1
    #   Tab        MAME's own menu, if a key needs remapping
    echo "play it, and when a song is running press Shift+F7 then 1"
    echo "the state lands in $W/sta/bm3final/1.sta"
    exec flatpak run --filesystem="$W" org.mamedev.MAME \
        -rompath "$W/roms" -homepath "$W" -cfg_directory "$W/cfg" \
        -snapshot_directory "$W/snap" -state_directory "$W/sta" \
        bm3final -window -nomaximize -skip_gameinfo
fi

# -state 1 resumes from the saved state instead of booting, when there is one.
resume=""
[ -f "$W/sta/bm3final/1.sta" ] && resume="-state 1"
echo "reading into $OUT ; snapshots in $W/snap ${resume:+; resuming from slot 1}"
exec $MAME \
    -rompath "$W/roms" -homepath "$W" -cfg_directory "$W/cfg" \
    -snapshot_directory "$W/snap" -state_directory "$W/sta" $resume \
    bm3final -video none -sound none -skip_gameinfo -nothrottle \
    -seconds_to_run "${SECONDS_TO_RUN:-400}" \
    -autoboot_script "$here/$script.lua"
