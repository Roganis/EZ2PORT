# The SDL3 platform layer.
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT SDL3_FOUND)
  message(STATUS "ez2port: platform/sdl needs SDL3 - skipping "
                 "(SDL2 was found but this layer targets SDL3's render API)")
  return()
endif()

add_library(ez2platform_sdl STATIC sdl_platform.c)
target_include_directories(ez2platform_sdl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(ez2platform_sdl PUBLIC SDL3::SDL3)

# A window that exercises exactly what the seam claims to cover. Run it with
# the game's asset directory to see real textures:
#   ez2gfxdemo "/path/to/Final EX"
add_executable(ez2gfxdemo ${CMAKE_CURRENT_SOURCE_DIR}/../../tools/ez2gfxdemo.c)
target_link_libraries(ez2gfxdemo PRIVATE ez2platform_sdl SDL3::SDL3)

# Headless smoke test: init, draw, read the frame back, shut down - with no
# display. It asserts the frame is not blank, which is the difference between
# "the layer runs" and "the layer draws". (A silently-rejected blend mode once
# made every frame solid black while every call still reported success.)
add_test(NAME gfx_smoke
         COMMAND ez2gfxdemo --frames 2 --shot ${CMAKE_CURRENT_BINARY_DIR}/smoke.bmp)
set_tests_properties(gfx_smoke PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy"
  PASS_REGULAR_EXPRESSION "screenshot: written"
  FAIL_REGULAR_EXPRESSION "FAILED|blank frame")
