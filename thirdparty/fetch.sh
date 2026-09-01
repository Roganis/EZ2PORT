#!/bin/sh
# Fetch the SDL3 mingw development package the Windows cross build links
# against. It is somebody else's binary, so it is gitignored rather than
# committed - this script is the reproducible way to get it back.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
set -eu
VER=3.4.14
DIR=$(dirname "$0")
cd "$DIR"

if [ -d "SDL3-$VER" ]; then
    echo "SDL3-$VER is already here"
    exit 0
fi

URL=https://github.com/libsdl-org/SDL/releases/download/release-$VER/SDL3-devel-$VER-mingw.tar.gz
echo "fetching $URL"
curl -fL -o SDL3-mingw.tar.gz "$URL"
tar xzf SDL3-mingw.tar.gz
rm -f SDL3-mingw.tar.gz
echo "SDL3-$VER unpacked"
echo
echo "For the .spv video backgrounds, also run ./fetch-ffmpeg.sh - the build"
echo "works without it and simply has no video."

