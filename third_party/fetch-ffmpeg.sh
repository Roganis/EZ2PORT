#!/bin/sh
# A MINIMAL ffmpeg for the port's `.spv` movies and its bmson import, static.
#
#   fetch-ffmpeg.sh           cross-built for Windows, into ffmpeg-win/
#   fetch-ffmpeg.sh linux     for the machine it runs on, into ffmpeg-linux/
#   fetch-ffmpeg.sh xp        32-bit, for Windows XP, into ffmpeg-xp/
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
# WHY BUILD IT RATHER THAN FETCH ONE. The prebuilt Windows ffmpeg packages are
# around 70 MB of shared DLLs covering every format there is. The port needs
# ASF and three WMV decoders for the movies (media/video.h surveyed all 162
# shipped movies: wmv3 x112, wmv2 x30, wmv1 x30, every one 256x256), plus what
# the bmson importer (ez2/bmson.c) feeds through media/audio.c and
# media/image.c: the keysounds a bmson folder ships - OGG Vorbis nearly always,
# WAV/FLAC/MP3 by the importer's extension fallback - and the jacket, a PNG or
# JPEG (or a BMP, bmson tooling permitting). Everything else is turned off and
# the result is linked STATICALLY. That puts the whole game in one small
# executable instead of one with five codec DLLs beside it, which is the
# difference between a drop-in folder and an install.
#
# THE AUDIO AND IMAGE LIST IS NOT OPTIONAL. The first build of this script had
# only the movie codecs, and on the cabinet's Windows build a dropped-in bmson
# converted its charts and none of its samples: avformat_open_input fails on
# an .ogg with no ogg demuxer, the importer's own fallback reads plain PCM
# .wav only, and every keysound was logged "missing or undecodable" while the
# .ez/.ezi came out fine. The Linux build never showed it because it links the
# distribution's full ffmpeg.
#
# zlib: the PNG decoder needs it, mingw-w64 ships none, so a static one is
# cross-built into the same prefix first.
#
# LGPL, not GPL: no --enable-gpl, because none of these decoders need it.
# LGPL-2.1-or-later combines fine into this project's GPL-3.0-or-later.
#
# Needs a mingw-w64 cross compiler. Takes a couple of minutes.
set -eu
VER=7.1
ZVER=1.3.1
DIR=$(cd "$(dirname "$0")" && pwd)
cd "$DIR"

CROSS=x86_64-w64-mingw32
PREFIX="$DIR/ffmpeg-win"
ARCH=x86_64
CFL=
THREADS=
if [ "${1:-}" = linux ]; then
    CROSS=
    PREFIX="$DIR/ffmpeg-linux"
fi
# WINDOWS XP. ffmpeg's own Windows threads want Vista's condition variables and
# one-time starts, so this one uses mingw's POSIX threads, which do without. The
# C runtime is msvcrt.dll (XP has no UCRT), and the rest of the flags are
# cmake/mingw-xp.cmake's: keep the two alike.
if [ "${1:-}" = xp ]; then
    CROSS=i686-w64-mingw32
    PREFIX="$DIR/ffmpeg-xp"
    ARCH=x86_32
    CFL="-march=pentium4 -mfpmath=sse -mstackrealign -mcrtdll=msvcrt-os"
    THREADS="--cpu=pentium4 --disable-w32threads --enable-pthreads"
fi

# The movies: ASF/WMV for the game's own .spv, and for a bmson's BGA the
# containers and codecs the editors emit - MP4/MOV with H.264 or MPEG-4
# part 2, WebM/MKV with VP8/VP9. All LGPL native decoders. (Cat's rule's
# bga2.mp4 is 1280x960 H.264 and drew nothing on the cabinet, 2026-09-05.)
# AND WHAT BMS SONGS BRING: MPEG-1 and MPEG-2 (.mpg, .mpeg) and AVI with its old
# codecs. 19 of the 48 converted movies were a black screen on the cabinet for want
# of these (2026-12-26). Keep this list as wide as the importer's (ez2/bmson.c).
DEMUXERS=asf,mov,matroska,avi,flv,mpegps,mpegts,mpegvideo,m4v,h264,ogg,wav,flac,mp3,image_png_pipe,image_jpeg_pipe,image_bmp_pipe
DECODERS=wmv1,wmv2,wmv3,vc1,msmpeg4v1,msmpeg4v2,msmpeg4v3
DECODERS=$DECODERS,h264,hevc,mpeg4,vp8,vp9,mpeg1video,mpeg2video
DECODERS=$DECODERS,flv,h263,cinepak,indeo3,indeo4,indeo5,msvideo1,rawvideo
DECODERS=$DECODERS,vorbis,flac,mp3,mp3float
DECODERS=$DECODERS,pcm_u8,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le
DECODERS=$DECODERS,png,mjpeg,bmp
PARSERS=vc1,mpeg4video,mpegvideo,h264,hevc,h263,vp8,vp9,vorbis,flac,mpegaudio,png,mjpeg,bmp

# The component list IS the build: a rebuilt list with the old libraries
# beside it is exactly the bug described above, so the signature of the list
# decides whether the existing build is the wanted one.
SIG="ffmpeg-$VER zlib-$ZVER demuxers=$DEMUXERS decoders=$DECODERS parsers=$PARSERS"
if [ -f "$PREFIX/lib/libavcodec.a" ] && [ -f "$PREFIX/.components" ] &&
   [ "$(cat "$PREFIX/.components")" = "$SIG" ]; then
    # AND WHERE IT IS: the .pc files carry the folder it was built in, and a
    # tree that has moved since gives a fresh configure a path to nowhere
    # while this script said all was well. The libraries do not mind.
    for pc in "$PREFIX"/lib/pkgconfig/*.pc; do
        old=$(sed -n 's/^prefix=//p' "$pc")
        [ -z "$old" ] || [ "$old" = "$PREFIX" ] && continue
        awk -v old="$old" -v new="$PREFIX" '{
            out = ""
            while ((i = index($0, old)) > 0) {
                out = out substr($0, 1, i - 1) new
                $0 = substr($0, i + length(old))
            }
            print out $0 }' "$pc" > "$pc.tmp" && mv "$pc.tmp" "$pc"
        echo "moved: $(basename "$pc") now names $PREFIX"
    done
    echo "the minimal ffmpeg is already built"
    exit 0
fi
rm -rf "$PREFIX"

# A TARBALL SITTING HERE IS USED IN PLACE OF THE DOWNLOAD, and that is not a
# convenience: release.py puts `ffmpeg-$VER.tar.xz` in this folder when it
# packages a binary, because LGPL-2.1 wants the library's source ACCOMPANYING
# the executable and a relink that needs a live network is not that. Same rule
# for zlib. Delete the tarball to go back to fetching.
if [ ! -d "zlib-$ZVER" ]; then
    if [ -f "zlib-$ZVER.tar.gz" ]; then
        echo "unpacking zlib-$ZVER.tar.gz"
    else
        echo "fetching zlib-$ZVER"
        curl -fL -o "zlib-$ZVER.tar.gz" "https://github.com/madler/zlib/releases/download/v$ZVER/zlib-$ZVER.tar.gz"
    fi
    tar xf "zlib-$ZVER.tar.gz"
fi
( cd "zlib-$ZVER"
  # the other system's build: its Makefile.gcc has no distclean, and ELF objects in a
  # Windows libz.a link without a word into an exe that Windows will not start
  rm -f ./*.o ./libz.a
  if [ -n "$CROSS" ]; then
      make -f win32/Makefile.gcc PREFIX="$CROSS-" LOC="$CFL" libz.a
  else
      CFLAGS="-O3 -fPIC" ./configure --static >/dev/null
      make libz.a
  fi
  mkdir -p "$PREFIX/include" "$PREFIX/lib"
  cp zlib.h zconf.h "$PREFIX/include/"
  cp libz.a "$PREFIX/lib/" )

if [ ! -d "ffmpeg-$VER" ]; then
    if [ -f "ffmpeg-$VER.tar.xz" ]; then
        echo "unpacking ffmpeg-$VER.tar.xz"
    else
        echo "fetching ffmpeg-$VER"
        curl -fL -o "ffmpeg-$VER.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz"
    fi
    tar xf "ffmpeg-$VER.tar.xz"
fi

cd "ffmpeg-$VER"
make distclean >/dev/null 2>&1 || true      # the other system's build
# THE ASSEMBLY KERNELS WHEN nasm IS THERE. Without them a 256x256 frame thirty
# times a second is still easy, but an HD pack's movie decodes on the game
# thread (PERF-REVIEW.md P9) and the SIMD paths are several times quicker;
# no nasm keeps the old --disable-x86asm build.
ASM=--disable-x86asm
command -v nasm >/dev/null 2>&1 && ASM=
SYSTEM=
[ -n "$CROSS" ] &&
    SYSTEM="--target-os=mingw32 --cross-prefix=$CROSS- --enable-cross-compile"
./configure \
    --prefix="$PREFIX" \
    --arch=$ARCH $SYSTEM $THREADS \
    $ASM --disable-autodetect \
    --disable-everything \
    --enable-demuxer="$DEMUXERS" \
    --enable-decoder="$DECODERS" \
    --enable-parser="$PARSERS" \
    --enable-protocol=file \
    --enable-zlib \
    --extra-cflags="-I$PREFIX/include $CFL" --extra-ldflags="-L$PREFIX/lib $CFL" \
    --disable-programs --disable-doc \
    --disable-avdevice --disable-avfilter --disable-postproc \
    --disable-network --disable-encoders --disable-muxers --disable-devices \
    --enable-static --disable-shared

# bcrypt.dll is Vista's, for random seeds nothing here asks for: an exe that
# names it does not start on XP. configure has no switch for it.
if [ "${1:-}" = xp ]; then
    sed -i 's/^#define HAVE_BCRYPT 1/#define HAVE_BCRYPT 0/' config.h
fi

make -j"$(nproc)"
make install
echo "$SIG" > "$PREFIX/.components"
echo "the minimal ffmpeg is in $PREFIX"
[ -n "$CROSS" ] || exit 0
echo "if build-win already exists, clear its cached ffmpeg answer before rebuilding:"
echo "  cmake -U __pkg_config_checked_FFMPEG -U 'FFMPEG_*' -U 'pkgcfg_lib_FFMPEG_*' -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=\$PWD/cmake/mingw-w64.cmake"
