#!/bin/sh
# A MINIMAL ffmpeg for the port's `.spv` movies, cross-built for Windows.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
# WHY BUILD IT RATHER THAN FETCH ONE. The prebuilt Windows ffmpeg packages are
# around 70 MB of shared DLLs covering every format there is. The port needs
# ASF and three WMV decoders and nothing else (media/video.h surveyed all 162
# shipped movies: wmv3 x112, wmv2 x30, wmv1 x30, every one 256x256), so
# everything else is turned off and the result is linked STATICALLY. That puts
# the whole game in one 2.4 MB executable instead of one with five codec DLLs
# beside it, which is the difference between a drop-in folder and an install.
#
# LGPL, not GPL: no --enable-gpl, because the WMV decoders do not need it.
# LGPL-2.1-or-later combines fine into this project's GPL-3.0-or-later.
#
# Needs a mingw-w64 cross compiler. Takes a couple of minutes.
set -eu
VER=7.1
DIR=$(cd "$(dirname "$0")" && pwd)
cd "$DIR"

if [ -f "ffmpeg-win/lib/libavcodec.a" ]; then
    echo "the minimal ffmpeg is already built"
    exit 0
fi

if [ ! -d "ffmpeg-$VER" ]; then
    echo "fetching ffmpeg-$VER"
    curl -fL -o ffmpeg.tar.xz "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz"
    tar xf ffmpeg.tar.xz
    rm -f ffmpeg.tar.xz
fi

cd "ffmpeg-$VER"
# --disable-x86asm: no nasm is needed, and a 256x256 frame thirty times a
# second is not work the assembly kernels are required for.
./configure \
    --prefix="$DIR/ffmpeg-win" \
    --arch=x86_64 --target-os=mingw32 \
    --cross-prefix=x86_64-w64-mingw32- --enable-cross-compile \
    --disable-x86asm --disable-autodetect \
    --disable-everything \
    --enable-demuxer=asf \
    --enable-decoder=wmv1,wmv2,wmv3,vc1,msmpeg4v1,msmpeg4v2,msmpeg4v3 \
    --enable-parser=vc1,mpeg4video \
    --enable-protocol=file \
    --disable-programs --disable-doc \
    --disable-avdevice --disable-avfilter --disable-postproc \
    --disable-network --disable-encoders --disable-muxers --disable-devices \
    --enable-static --disable-shared

make -j"$(nproc)"
make install
echo "the minimal ffmpeg is in $DIR/ffmpeg-win"
