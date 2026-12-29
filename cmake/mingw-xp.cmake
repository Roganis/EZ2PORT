# Cross-compiling the port to a 32-bit executable for Windows XP: the game's
# original machines, a Pentium 4 with a GeForce 7600 GS.
#
# SPDX-License-Identifier: GPL-3.0-or-later
# Part of the EZ2DECOMP port. See ../LICENSE.
#
#   third_party/fetch.sh && third_party/fetch-ffmpeg.sh xp
#   cmake -S port -B port/build-xp -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_TOOLCHAIN_FILE="$PWD/port/cmake/mingw-xp.cmake"
#   cmake --build port/build-xp --target dropin
#
# mingw-w64.cmake says why the path is absolute, and why the search paths and
# pkg-config are set as they are. What is different here:
#
#   msvcrt.dll      the compiler's default C runtime is the UCRT, which XP has
#                   not got. msvcrt.dll's own printf knows no %zu, so mingw's.
#   pentium4, sse   the slowest of those machines has SSE2 and nothing newer.
#   mstackrealign   32-bit Windows calls us (a thread's start, a window
#                   procedure, a driver) with a stack aligned to 4, and SSE
#                   wants 16.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86)

set(TOOLCHAIN_PREFIX i686-w64-mingw32)
set(CMAKE_C_COMPILER   ${TOOLCHAIN_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${TOOLCHAIN_PREFIX}-g++)
set(CMAKE_RC_COMPILER  ${TOOLCHAIN_PREFIX}-windres)
set(CMAKE_C_EXTENSIONS ON)

# keep in step with third_party/fetch-ffmpeg.sh
set(_xp "-march=pentium4 -mfpmath=sse -mstackrealign -mcrtdll=msvcrt-os")
set(_xp "${_xp} -D_WIN32_WINNT=0x0501 -DWINVER=0x0501 -D__USE_MINGW_ANSI_STDIO=1")
set(CMAKE_C_FLAGS_INIT   "${_xp}")
set(CMAKE_CXX_FLAGS_INIT "${_xp}")
# -u: msvcrt-os's snprintf wants a function of mingwex, which the linker has
# already been through by then unless something asked for it first
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-static-libgcc -static -Wl,-u,___ms_vsnprintf -Wl,--major-subsystem-version,5,--minor-subsystem-version,1")

set(CMAKE_FIND_ROOT_PATH
    /usr/${TOOLCHAIN_PREFIX}
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/SDL3-3.4.14/${TOOLCHAIN_PREFIX}
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/ffmpeg-xp)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(ENV{PKG_CONFIG_LIBDIR} "${CMAKE_CURRENT_LIST_DIR}/../third_party/ffmpeg-xp/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")

find_program(WINE_EXECUTABLE NAMES wine)
if(WINE_EXECUTABLE)
  set(CMAKE_CROSSCOMPILING_EMULATOR ${WINE_EXECUTABLE})
endif()
