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
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezinput.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezaudio.c
)
target_include_directories(ez2platform_sdl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# ez2core for the .abm decoder - the game's textures are .abm, not .bmp.
target_link_libraries(ez2platform_sdl PUBLIC SDL3::SDL3 ez2core)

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
