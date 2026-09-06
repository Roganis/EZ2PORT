# The SDL3 platform layer.
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT SDL3_FOUND)
  message(STATUS "ez2port: platform/sdl needs SDL3 - skipping "
                 "(SDL2 was found but this layer targets SDL3's render API)")
  return()
endif()

add_library(ez2platform_sdl STATIC
  sdl_platform.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezanchor.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezpath.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezlog.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezplugin.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezinput.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezaudio.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezwasapi.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezasio.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezlight.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezpad.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezlate.c
)
target_include_directories(ez2platform_sdl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# ez2core for the .abm decoder - the game's textures are .abm, not .bmp.
target_link_libraries(ez2platform_sdl PUBLIC SDL3::SDL3 ez2core)

# WASAPI EXCLUSIVE (../common/ezwasapi.c) is straight COM, so it needs the COM
# libraries by name: ole32 for CoCreateInstance, oleaut32 for the PROPVARIANT
# the endpoint's friendly name arrives in, and avrt for the "Pro Audio" MMCSS
# thread class - without which a 3 ms period glitches the moment anything else
# wants the core - and ksuser for KSDATAFORMAT_SUBTYPE_PCM and _IEEE_FLOAT,
# which the WAVEFORMATEXTENSIBLE names and which live in no other import lib.
if(WIN32)
  target_link_libraries(ez2platform_sdl PUBLIC ole32 oleaut32 avrt ksuser)
  # THE ASIO SDK HEADERS ARE ALREADY IN THIS TREE, vendored inside 2EZConfig,
  # so ../common/ezasio.c includes them from there rather than a second copy
  # being taken. Steinberg dual-licensed the SDK under GPLv3 in October 2025,
  # which is what makes that usable here; ../../ATTRIBUTION.md records it.
  # Headers only - no library, since an ASIO driver is loaded by CLSID at run
  # time and there is nothing to link against.
  target_include_directories(ez2platform_sdl PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../2EZConfig-V2-master/src/libs/hypersonik/asio)
endif()

# A window that exercises exactly what the seam claims to cover. Run it with
# the game's asset directory to see real textures:
#   ez2gfxdemo "/path/to/Final EX"
# The demo and its smoke test live with whichever backend is selected; GL is
# the default and the project's chosen target (docs/PORTING.md 4e). The
# SDL_Renderer layer stays buildable as a fallback and as a second opinion when
# a frame looks wrong.
if(EZ2_RENDERER STREQUAL "sdlrenderer")
  add_executable(ez2gfxdemo ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/ez2gfxdemo.c)
  target_link_libraries(ez2gfxdemo PRIVATE ez2platform_sdl SDL3::SDL3)
  add_test(NAME gfx_smoke
           COMMAND ez2gfxdemo --frames 2 --shot ${CMAKE_CURRENT_BINARY_DIR}/smoke.bmp)
  set_tests_properties(gfx_smoke PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy"
    PASS_REGULAR_EXPRESSION "screenshot: written"
    FAIL_REGULAR_EXPRESSION "FAILED|blank frame")
endif()
