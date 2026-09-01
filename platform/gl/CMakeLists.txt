# The OpenGL 3.3 core platform layer.
# SPDX-License-Identifier: GPL-3.0-or-later

if(NOT SDL3_FOUND)
  message(STATUS "ez2port: platform/gl needs SDL3 for its window and context")
  return()
endif()

add_library(ez2platform_gl STATIC
  gl_platform.c
  glfuncs.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezanchor.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezpath.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezlog.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezinput.c
  ${CMAKE_CURRENT_SOURCE_DIR}/../common/ezaudio.c
)
target_include_directories(ez2platform_gl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
# ez2core for the .abm decoder: textures load straight from the game's own
# format rather than through an intermediate conversion.
target_link_libraries(ez2platform_gl PUBLIC SDL3::SDL3 ez2core)
