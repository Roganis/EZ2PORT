# 2EZ.dll
# Modified 2026-08-10 by the EZ2DECOMP project (GPL-3.0-or-later): adds the
# oracle-trace capture feature to the target. See port/ATTRIBUTION.md.
add_library(2EZ SHARED
    dll.cpp
    crash_log.cpp
    screen_trace.cpp
    oracle_trace.cpp
    oracle_screen.cpp
    # EZ2DECOMP addition (2026-09-08): the screen oracle's input script, one
    # interpreter shared with the port (port/ez2/oscript.c).
    ${CMAKE_SOURCE_DIR}/../../ez2/oscript.c
    # EZ2DECOMP addition: the oracle-trace wire format, shared VERBATIM with
    # the replay tool (port/tools/ez2trace) so the two cannot drift. This
    # vendored tree lives inside port/, so the relative path is stable.
    ${CMAKE_SOURCE_DIR}/../../ez2/trace.c
    ez2dj-io/ez2dj_io_hooks.cpp
    ez2dj-io/ez2dj_io_input.cpp
    ez2dj-io/ez2dj_io_output.cpp
    ez2dj-io/instant_keysound.cpp
    ez2dj-io/frame_pacing.cpp
    ez2dancer-io/ez2dancer_io_hooks.cpp
    ez2dancer-io/ez2dancer_io_input.cpp
    ez2dancer-io/ez2dancer_io_output.cpp
    sabin-io/sabin_io_hooks.cpp
    sabin-io/sabin_io_input.cpp
    sabin-io/sabin_io_output.cpp
    ddraw/ddraw4_fix.cpp
    ddraw/ddraw7_fix.cpp
    ddraw/ddraw_vertex_utils.cpp
    audio-eq/audio_eq.cpp
    audio-eq/mixer_hook.cpp
    audio-eq/biquad.c
    audio-eq/eq_processor.c
    audio-eq/hypersonik_hook.cpp
    $<$<CONFIG:Debug>:dll_hardlock_debug.cpp>
)
set_target_properties(2EZ PROPERTIES PREFIX "" OUTPUT_NAME "2EZ")

target_include_directories(2EZ PRIVATE
    ${CMAKE_SOURCE_DIR}/../../ez2       # EZ2DECOMP addition: trace.h
    ${CMAKE_SOURCE_DIR}/src/common/include
    ${CMAKE_CURRENT_SOURCE_DIR}/ez2dj-io
    ${CMAKE_CURRENT_SOURCE_DIR}/ez2dancer-io
    ${CMAKE_CURRENT_SOURCE_DIR}/sabin-io
    ${CMAKE_CURRENT_SOURCE_DIR}/ddraw
    ${CMAKE_CURRENT_SOURCE_DIR}/audio-eq
)

target_link_libraries(2EZ PRIVATE
    hardlock
    hooks
    -Wl,--whole-archive hypersonik -Wl,--no-whole-archive
    bindings
    patches
    logger
    utilities
    kernel32
    user32
    winmm
    dsound
    ole32
    shell32
)
