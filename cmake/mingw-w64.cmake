# Cross-compiling the port to a 64-bit Windows executable with mingw-w64.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
#   cmake -S port -B port/build-win \
#         -DCMAKE_TOOLCHAIN_FILE="$PWD/port/cmake/mingw-w64.cmake"
#
# THE PATH HAS TO BE ABSOLUTE. CMake resolves a relative CMAKE_TOOLCHAIN_FILE
# against the BUILD tree, not the working directory, so the obvious
# `-DCMAKE_TOOLCHAIN_FILE=port/cmake/mingw-w64.cmake` fails with "Could not
# find toolchain file" on a fresh build directory - and then, having no
# compiler, with three more errors that say nothing about the cause. check.sh
# and release.py both pass an absolute path, which is why nothing caught it.
#   cmake --build port/build-win
#
# WHY MINGW AND NOT MSVC. The port is C99 and leans on `dirent.h` in two
# places that matter - ez2/vfs.c's case-insensitive resolver and eight of the
# tests - and MSVC has never shipped one. mingw-w64 does, and its `dirent`
# works correctly against a Windows filesystem (verified under wine), so the
# same resolver runs on both platforms rather than a second one existing only
# to be untested. MSVC remains possible; it costs a FindFirstFile rewrite of
# vfs.c, and nothing else the cross build has turned up.
#
# SDL3 comes from the official mingw development package, unpacked under
# `port/third_party/` (gitignored - it is somebody else's binary). Fetch it with
# `port/third_party/fetch.sh`.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(TOOLCHAIN_PREFIX x86_64-w64-mingw32)
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PREFIX}-g++)
set(CMAKE_RC_COMPILER  ${TOOLCHAIN_PREFIX}-windres)

# `strcasecmp` and `nanosleep` are POSIX names mingw declares only outside
# strict ANSI mode, and the port uses both. gnu99, not c99.
set(CMAKE_C_EXTENSIONS ON)

# Look for headers and libraries in the mingw sysroot and in third_party/,
# never in the host's /usr/include - glibc's headers collide with mingw's.
# ffmpeg-win is on this list as well as on PKG_CONFIG_LIBDIR below, and it
# needs to be on BOTH: pkg-config finds the .pc files by the second, but
# CMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY then stops find_library looking
# anywhere but here, so `-lavformat` resolves to nothing and the link fails
# with "have you installed the static version of the avformat library?" - which
# points at the library rather than at the search path.
set(CMAKE_FIND_ROOT_PATH
    /usr/${TOOLCHAIN_PREFIX}
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/SDL3-3.4.14/${TOOLCHAIN_PREFIX}
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/ffmpeg-win)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# The drop-in requirement: the folder a person copies onto a cabinet must not
# also need a mingw runtime installed. Everything but the OS DLLs goes in.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libgcc -static")

# pkg-config does NOT honour CMAKE_FIND_ROOT_PATH. Without this it answers with
# the HOST's ffmpeg, and the build then feeds /usr/include to a mingw compile -
# which fails on glibc's `time_t` and `ssize_t` colliding with mingw's, three
# headers deep and nowhere near the cause. Point it at the mingw sysroot only:
# no Windows ffmpeg installed means video is simply off, which is what the
# CMakeLists already degrades to.
#
# third_party/ffmpeg-win IS on the list, and it is ours: a MINIMAL static
# ffmpeg cross-built by third_party/fetch-ffmpeg.sh with everything off except
# the ASF demuxer and the three WMV decoders the `.spv` movies actually use.
# The prebuilt Windows ffmpeg packages are ~70 MB of shared DLLs covering every
# format there is; this is 22 MB of static archives of which only the reachable
# objects reach the executable, and it leaves the drop-in folder a single
# self-contained exe rather than one with five codec DLLs beside it.
set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_CURRENT_LIST_DIR}/../third_party/ffmpeg-win/lib/pkgconfig:/usr/${TOOLCHAIN_PREFIX}/lib/pkgconfig:/usr/${TOOLCHAIN_PREFIX}/share/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

# ctest runs the Windows binaries through wine when one is installed, so the
# cross build is testable on the machine that produced it rather than only on
# a cabinet. Without wine the tests are still built - they just do not run.
find_program(WINE_EXECUTABLE NAMES wine)
if(WINE_EXECUTABLE)
  set(CMAKE_CROSSCOMPILING_EMULATOR ${WINE_EXECUTABLE})
endif()
