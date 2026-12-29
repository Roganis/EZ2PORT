# The OpenGL 3.3 core platform layer.
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT SDL3_FOUND)
  message(STATUS "ez2port: platform/gl needs SDL3 for its window and context")
  return()
endif()

add_library(ez2platform_gl STATIC
  gl_platform.c
  glfuncs.c
  gl21.c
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
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezoracle.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezinspect.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezperf.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezupdate.c
  # the screen oracle's input script, ONE interpreter shared with the
  # injected 2EZ.dll (third_party/2EZConfig-V2/src/2ez-dll/oracle_screen.cpp)
  ${CMAKE_CURRENT_SOURCE_DIR}/../../ez2/oscript.c
)
target_include_directories(ez2platform_gl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# ez2core for the .abm decoder: textures load straight from the game's own
# format rather than through an intermediate conversion.
target_link_libraries(ez2platform_gl PUBLIC SDL3::SDL3 ez2core)

# ez2media (ffmpeg) so ezTextureLoad can also decode PNG/JPG - the DJMAX BGA
# frame format (scene/bga.c drives .vcq/.vce natively; its textures are not
# .abm). Guarded, so a no-ffmpeg build simply cannot show those frames.
if(FFMPEG_FOUND)
  target_link_libraries(ez2platform_gl PUBLIC ez2media)
  target_compile_definitions(ez2platform_gl PRIVATE EZ2_HAVE_VIDEO=1)
endif()

# The updater (../common/ezupdate.c) is a release's: tools/release.py says so.
option(EZ2_UPDATES "this build is a release and looks for newer ones" OFF)
if(EZ2_UPDATES)
  target_compile_definitions(ez2platform_gl PRIVATE EZ2_UPDATES=1)
endif()

# WASAPI EXCLUSIVE (../common/ezwasapi.c) is straight COM, so it needs the COM
# libraries by name: ole32 for CoCreateInstance, oleaut32 for the PROPVARIANT
# the endpoint's friendly name arrives in, and avrt for the "Pro Audio" MMCSS
# thread class - without which a 3 ms period glitches the moment anything else
# wants the core - and ksuser for KSDATAFORMAT_SUBTYPE_PCM and _IEEE_FLOAT,
# which the WAVEFORMATEXTENSIBLE names and which live in no other import lib.
if(WIN32)
  target_link_libraries(ez2platform_gl PUBLIC ole32 oleaut32 avrt ksuser winhttp)
  # THE ASIO SDK HEADERS ARE ALREADY IN THIS TREE, vendored inside 2EZConfig,
  # so ../common/ezasio.c includes them from there rather than a second copy
  # being taken. Steinberg dual-licensed the SDK under GPLv3 in October 2025,
  # which is what makes that usable here; ../../ATTRIBUTION.md records it.
  # Headers only - no library, since an ASIO driver is loaded by CLSID at run
  # time and there is nothing to link against.
  target_include_directories(ez2platform_gl PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/2EZConfig-V2/src/libs/hypersonik/asio)
endif()
