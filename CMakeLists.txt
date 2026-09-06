# The EZ2AC port - a native, portable build.
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This builds ONLY the port. It does not use ../match.sh, the VC7.1 toolchain
# or Wine - those belong to the decomp side. See OWNERSHIP.md.
#
#   cmake -S port -B port/build && cmake --build port/build && ctest --test-dir port/build

cmake_minimum_required(VERSION 3.16)
project(ez2port C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 11)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# --- ez2core: portable engine pieces with no platform dependency ------------
add_library(ez2core STATIC
  ez2/crypt.c
  ez2/keytable.c
  ez2/abm.c
  ez2/dds.c
  ez2/str.c
  ez2/strplay.c
  ez2/scr.c
  ez2/chart.c
  ez2/ssf.c
  ez2/ezi.c
  ez2/opini.c
  ez2/songini.c
  ez2/testmenu.c
  ez2/score.c
  ez2/scroll.c
  ez2/mode.c
  ez2/rng.c
  ez2/gds.c
  ez2/pvi.c
  ez2/layout.c
  ez2/portcfg.c
  ez2/mixparam.c
  ez2/songdb.c
  ez2/usersongs.c
  ez2/json.c
  ez2/bmson.c
  ez2/ttf.c
  ez2/textspec.c
  ez2/vfs.c
  ez2/cfgdir.c
  ez2/pluginmsg.c
  ez2/playeropts.c
  ez2/file.c
  ez2/noteorder.c
  ez2/selectwheel.c
  ez2/session.c
  ez2/ranking.c
  ez2/font.c
  ez2/keyconf.c
  ez2/stageini.c
  ez2/speed.c
  ez2/credit.c
  ez2/trace.c
  ez2/lamps.c
  ez2/bindspec.c
  ez2/alsadev.c
  ez2/lampcfg.c
  ez2/hidout.c
)
target_include_directories(ez2core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ez2core PUBLIC m)

# --- ez2media: decoding that needs a real codec library ----------------------
#
# ez2core deliberately has NO dependencies - that is what keeps the cipher, the
# chart parser and the scoring testable on a machine with no graphics and no
# libraries. Video cannot be written that way: `.spv` is ASF carrying WMV1/2/3
# (docs/PORTING.md section 17), and there is no small standalone decoder for
# that. So it is a separate target, and only the tools that show video link it.
#
# ffmpeg is LGPL-2.1-or-later, or GPL-2.0-or-later when built --enable-gpl.
# port/ is GPL-3.0-or-later, which is compatible with either.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET
                    libavformat libavcodec libswscale libswresample libavutil)
endif()

if(FFMPEG_FOUND)
  add_library(ez2media STATIC media/video.c media/audio.c media/image.c)
  target_include_directories(ez2media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(ez2media PUBLIC PkgConfig::FFMPEG)
  message(STATUS "ez2port: ffmpeg found - video enabled")
else()
  message(STATUS "ez2port: no ffmpeg - building without video")
endif()

# --- ez2scene: the BGA renderer ---------------------------------------------
#
# It draws, so it cannot live in ez2core; both ez2bga and ez2play want it, so
# it should not live in either. The platform symbols it calls are resolved by
# whichever backend the linking tool pulls in.
add_library(ez2scene STATIC scene/bga.c scene/skin.c scene/lights.c)
target_include_directories(ez2scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ez2scene PUBLIC ez2core)
if(FFMPEG_FOUND)
  target_link_libraries(ez2scene PUBLIC ez2media)
  target_compile_definitions(ez2scene PUBLIC EZ2_HAVE_VIDEO=1)
endif()

# --- tools ------------------------------------------------------------------
add_executable(ez2crypt tools/ez2crypt.c)
target_link_libraries(ez2crypt PRIVATE ez2core)

add_executable(ez2asset tools/ez2asset.c)
target_link_libraries(ez2asset PRIVATE ez2core)

add_executable(ez2render tools/ez2render.c)
target_link_libraries(ez2render PRIVATE ez2core m)

add_executable(ez2judge tools/ez2judge.c)
target_link_libraries(ez2judge PRIVATE ez2core m)

add_executable(ez2lanes tools/ez2lanes.c)
target_link_libraries(ez2lanes PRIVATE ez2core)

add_executable(ez2trace tools/ez2trace.c)
target_link_libraries(ez2trace PRIVATE ez2core m)

enable_testing()

# --- platform layer ---------------------------------------------------------
# SDL3 preferred, SDL2 accepted. Absent = the core and tools still build, which
# is what keeps the crypt pipeline testable on a machine with no graphics.
find_package(SDL3 QUIET)
if(NOT SDL3_FOUND)
  find_package(SDL2 QUIET)
endif()

# A WINDOWS BUILD IS A FOLDER, NOT AN EXECUTABLE. The point of the Windows
# target is that it can be copied into an arcade data folder and double
# clicked, so SDL3.dll has to sit beside the exe - there is no system-wide SDL
# on the machine it is going to. Copying it at build time means build-win/ is
# already the shippable folder.
if(WIN32 AND SDL3_FOUND)
  add_custom_target(ez2_runtime_dll ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL3::SDL3> ${CMAKE_CURRENT_BINARY_DIR}
    COMMENT "SDL3.dll -> the output folder")
endif()

set(EZ2_RENDERER "gl" CACHE STRING "Platform backend: gl | sdlrenderer")

# THE PORT'S OWN FONT. An imported song's title plate, version badge and
# category label are rendered in the game's style from Roboto Bold
# (third_party/fonts, Apache-2.0), which the build copies beside the
# executable so ez2/ttf.c finds it without a system font.
add_custom_target(ez2_fonts ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Roboto-Bold.ttf
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/FiraSans-Light.ttf
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-Apache-2.0.txt
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-OFL-FiraSans.txt
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NOTICE.txt
          ${CMAKE_CURRENT_BINARY_DIR}/fonts
  COMMENT "fonts/Roboto-Bold.ttf -> the output folder")

# THE NATIVE TEXT MANIFEST (TEXT.md, ez2/textspec.h): the plain-text plates
# the port renders itself, and their strings, copied beside the executable
# as text/ so the loader finds them without a flag.
add_custom_target(ez2_text ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/text
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.songs.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.lift.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.en.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.fr.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.es.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.pt.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.de.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.zh-cn.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.zh-tw.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.ja.ini
          ${CMAKE_CURRENT_BINARY_DIR}/text
  COMMENT "text/manifest.ini -> the output folder")

# THE BUILD NUMBER (cmake/version.cmake): gen/ez2_version.h, rewritten each
# build from git's commit count - the title's version digits show it.
set(EZ2_VERSION_H ${CMAKE_CURRENT_BINARY_DIR}/gen/ez2_version.h)
add_custom_target(ez2_version ALL
  COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DOUT=${EZ2_VERSION_H}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake
  BYPRODUCTS ${EZ2_VERSION_H}
  COMMENT "gen/ez2_version.h <- git rev-list --count")

# --- the shippable folder ---------------------------------------------------
#
# `cmake --build <dir> --target dropin` stages exactly what a person copies
# into their data folder, and nothing else. The build directory itself is not
# that: it holds 31 test executables and a static library, and "copy these four
# and ignore the other forty" is an instruction people get wrong.
#
# Defined here rather than in platform/, because which TOOLS ship is a property
# of the release and not of a rendering backend. The target only appears once
# the executables it stages exist.
function(ez2_dropin_target)
  set(stage ${CMAKE_CURRENT_BINARY_DIR}/dropin)
  set(copies)
  foreach(t ez2play ez2lights ez2input)
    if(TARGET ${t})
      list(APPEND copies
           COMMAND ${CMAKE_COMMAND} -E copy_if_different
                   $<TARGET_FILE:${t}> ${stage})
      # STRIPPED, because this is the folder people copy and the debug symbols
      # stay in the build tree where a backtrace can still find them. It is not
      # a rounding error: the static ffmpeg takes ez2play.exe from 1.8 MB to
      # 14.5 MB unstripped, and to 2.4 MB stripped - the whole game with a WMV
      # decoder in it, smaller than the build directory's copy without one.
      if(CMAKE_STRIP)
        list(APPEND copies
             COMMAND ${CMAKE_STRIP} ${stage}/$<TARGET_FILE_NAME:${t}>)
      endif()
    endif()
  endforeach()
  if(NOT copies)
    return()
  endif()
  if(TARGET SDL3::SDL3 AND WIN32)
    list(APPEND copies
         COMMAND ${CMAKE_COMMAND} -E copy_if_different
                 $<TARGET_FILE:SDL3::SDL3> ${stage})
  endif()
  list(APPEND copies
       COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}/fonts
       COMMAND ${CMAKE_COMMAND} -E copy_if_different
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Roboto-Bold.ttf
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/FiraSans-Light.ttf
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-Apache-2.0.txt
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-OFL-FiraSans.txt
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NOTICE.txt
               ${stage}/fonts)
  list(APPEND copies
       COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}/text
       COMMAND ${CMAKE_COMMAND} -E copy_if_different
               ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.songs.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/text/manifest.lift.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.en.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.fr.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.es.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.pt.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.de.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.zh-cn.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.zh-tw.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/text/strings.ja.ini
               ${stage}/text)
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/dropin-README.txt.in
                 ${stage}/README.txt COPYONLY)
  add_custom_target(dropin
    COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}
    ${copies}
    COMMENT "staging the drop-in folder in ${stage}")
endfunction()


set_property(CACHE EZ2_RENDERER PROPERTY STRINGS gl sdlrenderer)

if(SDL3_FOUND OR SDL2_FOUND)
  add_subdirectory(platform/sdl)
  if(SDL3_FOUND)
    add_subdirectory(platform/gl)
  endif()
  # THE FALLBACK BACKEND IS ONLY A SECOND OPINION IF SOMETHING RUNS ON IT.
  # ez2bga needs no input, so it builds against either - which makes it the
  # cross-backend check: the same scene, drawn twice, compared as pixels.
  if(EZ2_RENDERER STREQUAL "sdlrenderer")
    add_executable(ez2bga tools/ez2bga.c)
    target_link_libraries(ez2bga PRIVATE ez2scene ez2platform_sdl ez2core m)

    # And the player itself, now that the fallback has an input path.
    add_executable(ez2play tools/ez2play.c)
    add_dependencies(ez2play ez2_version)
    target_include_directories(ez2play PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen)
    target_link_libraries(ez2play PRIVATE ez2scene ez2platform_sdl ez2core m)

    add_executable(ez2lights tools/ez2lights.c)
    target_link_libraries(ez2lights PRIVATE ez2platform_sdl ez2core)

    add_executable(ez2input tools/ez2input.c)
    target_link_libraries(ez2input PRIVATE ez2platform_sdl ez2core)

    # The same invariant the GL build checks, on the other backend. If the two
    # ever disagree the shared core is not the shared core.
    add_test(NAME play_autoplay_sdl
             COMMAND ez2play --auto --fast --frames 20000)
    set_tests_properties(play_autoplay_sdl PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "AUTOPLAY PERFECT")
    if(FFMPEG_FOUND)
      target_link_libraries(ez2bga PRIVATE ez2media)
      target_compile_definitions(ez2bga PRIVATE EZ2_HAVE_VIDEO=1)
    endif()
  endif()

  if(EZ2_RENDERER STREQUAL "gl" AND SDL3_FOUND)
    add_executable(ez2gfxdemo tools/ez2gfxdemo.c)
    target_link_libraries(ez2gfxdemo PRIVATE ez2platform_gl)

    # RUNNING A PLUGIN - the spawn, the pipe, and the three ways it goes
    # wrong. Self-spawning, so it needs no interpreter and runs identically as
    # a Windows binary under wine.
    add_executable(test_plugin tests/test_plugin.c)
    target_link_libraries(test_plugin PRIVATE ez2platform_gl)
    add_test(NAME plugin_process COMMAND test_plugin)
    set_tests_properties(plugin_process PROPERTIES
      PASS_REGULAR_EXPRESSION "PASSED"
      FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

    # THE CHANNEL RESOLVER, which is backend code and cannot live in ez2core:
    # a channel is the OR of its bindings, and an event carries the time it
    # arrived. Needs no window and no device.
    add_executable(test_inputchannel tests/test_inputchannel.c)
    target_link_libraries(test_inputchannel PRIVATE ez2platform_gl)
    add_test(NAME input_channel COMMAND test_inputchannel)
    set_tests_properties(input_channel PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy"
      PASS_REGULAR_EXPRESSION "PASSED|SKIP"
      FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

    # A voice is a LANE, not a sample - see the test's own header.
    add_executable(test_audiochannel tests/test_audiochannel.c)
    target_link_libraries(test_audiochannel PRIVATE ez2platform_gl)
    add_test(NAME audio_channel COMMAND test_audiochannel)
    set_tests_properties(audio_channel PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_AUDIODRIVER=dummy;SDL_VIDEODRIVER=offscreen"
      PASS_REGULAR_EXPRESSION "PASSED|SKIP"
      FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

    # The background animation: .str clips and the .scr that sequences them.
    add_executable(ez2bga tools/ez2bga.c)
    target_link_libraries(ez2bga PRIVATE ez2scene ez2platform_gl ez2core m)
    if(FFMPEG_FOUND)
      target_link_libraries(ez2bga PRIVATE ez2media)
      target_compile_definitions(ez2bga PRIVATE EZ2_HAVE_VIDEO=1)
    endif()

    # A clip has to actually put pixels on the screen. Needs the game, so it
    # skips itself when EZ2_STR is unset.
    add_test(NAME bga_render
             COMMAND ez2bga --frame 17
                     --shot ${CMAKE_CURRENT_BINARY_DIR}/bga.bmp)
    if(FFMPEG_FOUND)
      # The .spv movie decoded and on the screen. Skips without the game.
      add_test(NAME bga_video
               COMMAND ez2bga --video --at 20 --frames 3
                       --shot ${CMAKE_CURRENT_BINARY_DIR}/bgavideo.bmp)
      set_tests_properties(bga_video PROPERTIES
        SKIP_RETURN_CODE 77
        ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
        # "held frame at" only comes from the video path, so this test cannot
        # pass by rendering something else.
        PASS_REGULAR_EXPRESSION "held frame at")
    endif()

    # A whole SCENE: ten sections against one clock, composited. Its own env
    # var, so it cannot pass by rendering what another test named.
    add_test(NAME bga_scene
             COMMAND ez2bga --scene --at 20
                     --shot ${CMAKE_CURRENT_BINARY_DIR}/bgascene.bmp)
    set_tests_properties(bga_scene PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "clips drawn"
      FAIL_REGULAR_EXPRESSION "0 clips drawn|MISSING")

    set_tests_properties(bga_render PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "screenshot: written"
      FAIL_REGULAR_EXPRESSION "textures: 0 of")

    # The first thing in the port that is a game rather than a tool.
    add_executable(ez2play tools/ez2play.c)
    add_dependencies(ez2play ez2_version)
    target_include_directories(ez2play PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen)
    # ez2scene BEFORE the platform library: scene/lights.c calls the seam's
    # ezLights*, and a static archive listed first cannot be revisited for a
    # symbol a later archive turns out to need.
    target_link_libraries(ez2play PRIVATE ez2scene ez2platform_gl ez2core m)

    # The lamp binding helper - 2EZConfig's light page as a command line. It
    # needs the HID half of the platform layer and nothing else; it opens no
    # window, so it runs on a cabinet over ssh.
    add_executable(ez2lights tools/ez2lights.c)
    target_link_libraries(ez2lights PRIVATE ez2platform_gl ez2core)

    # The input side of the same job: find a controller's button numbers, and
    # bind them. --watch needs the event pump, so it links the whole backend.
    add_executable(ez2input tools/ez2input.c)
    target_link_libraries(ez2input PRIVATE ez2platform_gl ez2core)

    # The whole loop, end to end: an auto-play run must judge every note KOOL
    # and score exactly the theoretical maximum. Needs the game, so it skips
    # itself when EZ2_CHART is unset.
    add_test(NAME play_autoplay
             COMMAND ez2play --auto --fast --frames 20000)
    set_tests_properties(play_autoplay PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "AUTOPLAY PERFECT")
    # The BGA behind the notes. Asserts on "bga: loaded" so it cannot pass on
    # a song that simply has no scene - 153 of the library's 436 do not.
    add_test(NAME play_bga
             COMMAND ez2play --auto --fast --bga --frames 4000)
    set_tests_properties(play_bga PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "bga: scene")

    # The VIDEO background inside the play loop, which is a different path
    # from bga_video (the decoder alone) and from play_bga (the .str scene).
    # It names a song rather than taking one from the environment, because
    # which songs have a movie is a property of the library, not of the run:
    # 152 of 436 do, and 10asterios is one.
    add_test(NAME play_bga_video
             COMMAND ez2play --select --mode StreetMix --song 10asterios
                     --auto --fast --bga --frames 2)
    set_tests_properties(play_bga_video PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "bga: video")

    # THE WHOLE SESSION, driven by nobody: three stages and the runner's own
    # ending, now that ez2/session.c decides the flow. --song preselects the
    # first stage; --auto makes song select PICK when its frame budget runs
    # out rather than quitting, which is what lets stages 2 and 3 happen with
    # nobody at the keyboard. It writes nothing: --select does not imply
    # --save.
    #
    # A session that stops after ONE stage would pass any check that only
    # looks for a screenshot, which is what this test used to do - so the
    # assertion is the ending, and the failure regex is the two wrong endings.
    add_test(NAME play_session
             COMMAND ez2play --select --mode StreetMix --song babydance
                     --tier hd --auto --fast --frames 4
                     --shot ${CMAKE_CURRENT_BINARY_DIR}/session.bmp)
    set_tests_properties(play_session PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "session: all stages played"
      FAIL_REGULAR_EXPRESSION "session: left song select|GAME OVER")
    # THE ATTRACT SCREEN, and the only test that walks it. play_session and
    # play_course both pass --mode, and that skips run_title entirely - so
    # until this existed the suite said nothing at all about the title, and
    # the three defects it shipped with were all found by eye: an animation
    # frozen on cell 0, bright art flickering black under a colour key the
    # game does not have, and a logo chart nobody opened.
    #
    # None of the three changes the exit code, and none of them stops a
    # screenshot being written - so the probe reads the FRAMEBUFFER back
    # (ezFrameLuma) and judges itself, printing "title: ok" or "title: FAIL
    # <why>". Its thresholds live in ez2play.c next to the measurements they
    # came from. Each was checked by putting the defect back: dropping the
    # logo gives "a chart did not open", stubbing ez2_str_cell to return the
    # raw texture_id gives "the picture never changes", and passing
    # allow_white = 1 to the colour key gives "the picture jumps".
    add_test(NAME title_screen COMMAND ez2play --title-probe --fast)
    set_tests_properties(title_screen PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "title: ok"
      FAIL_REGULAR_EXPRESSION "title: FAIL")
    # A RADIO COURSE, which has no song table at all - four stages from
    # stage.ini, which is the only four-stage path in the game and so the only
    # thing that exercises MaxBaseStage=4 end to end. --seed fixes the pool
    # draw; without one it follows the clock, as the game does.
    add_test(NAME play_course
             COMMAND ez2play --select --mode 5RadioMix --course 5d
                     --auto --fast --frames 4)
    set_tests_properties(play_course PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "stage 4 of 4"
      FAIL_REGULAR_EXPRESSION "no song table|no course|no chart for stage")

    add_test(NAME gfx_smoke
             COMMAND ez2gfxdemo --frames 2 --shot ${CMAKE_CURRENT_BINARY_DIR}/smoke.bmp)
    set_tests_properties(gfx_smoke PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "screenshot: written"
      FAIL_REGULAR_EXPRESSION "FAILED|blank frame")
  endif()
else()
  message(STATUS "ez2port: no SDL found - building core and tools only")
endif()

# --- tests ------------------------------------------------------------------

add_executable(test_crypt tests/test_crypt.c)
target_link_libraries(test_crypt PRIVATE ez2core)

add_test(NAME crypt_golden
         COMMAND test_crypt ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/synthetic.hex)

add_executable(test_abm tests/test_abm.c)
target_link_libraries(test_abm PRIVATE ez2core)
add_test(NAME abm_decode COMMAND test_abm)
add_executable(test_dds tests/test_dds.c)
target_link_libraries(test_dds PRIVATE ez2core)
add_test(NAME dds_bc3 COMMAND test_dds)
add_executable(test_hidbridge tests/test_hidbridge.c)
target_link_libraries(test_hidbridge PRIVATE ez2core)
add_test(NAME hid_bridge COMMAND test_hidbridge)

add_executable(test_strscr tests/test_strscr.c)
target_link_libraries(test_strscr PRIVATE ez2core)
add_test(NAME str_scr_parse COMMAND test_strscr)
add_executable(test_strplay tests/test_strplay.c)
target_link_libraries(test_strplay PRIVATE ez2core)
add_test(NAME str_player COMMAND test_strplay)

add_executable(test_chart tests/test_chart.c)
target_link_libraries(test_chart PRIVATE ez2core)
add_test(NAME chart_parse COMMAND test_chart)

add_executable(test_audio tests/test_audio.c)
target_link_libraries(test_audio PRIVATE ez2core)
add_test(NAME audio_parse COMMAND test_audio)

add_executable(test_score tests/test_score.c)
target_link_libraries(test_score PRIVATE ez2core)
add_test(NAME score_judge COMMAND test_score)

# The differential oracle: the ORIGINAL's own scoring code, compiled with the
# decomp's VC7.1 toolchain and run against the port's. Skips itself (77) when
# that toolchain is absent, so it is safe everywhere.
add_test(NAME score_oracle
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/oracle/run.sh)
set_tests_properties(score_oracle PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)

# The trace replay tool's self-test: synthesizes a trace from the port's own
# model, replays it (must agree), perturbs it (must diverge at the right event
# with the right caller attribution). Needs no game data and no capture.
add_test(NAME trace_selftest
         COMMAND ez2trace --selftest ${CMAKE_CURRENT_BINARY_DIR}/selftest.trace)

# And the real thing, once a capture exists: replay it against the port.
# Point EZ2_TRACE at a captured file; skips (77) while none is present.
add_test(NAME oracle_trace COMMAND ez2trace)
set_tests_properties(oracle_trace PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1")

add_executable(test_ranking tests/test_ranking.c)
target_link_libraries(test_ranking PRIVATE ez2core)
add_test(NAME ranking COMMAND test_ranking)

add_executable(test_font tests/test_font.c)
target_link_libraries(test_font PRIVATE ez2core)
add_test(NAME font COMMAND test_font)

add_executable(test_keyconf tests/test_keyconf.c)
target_link_libraries(test_keyconf PRIVATE ez2core)
add_test(NAME keyconf COMMAND test_keyconf)

# CV2Mix judged NOTHING until the whole-library sweep caught it: ez2judge
# resolved .gds lanes for display but judged against mode.c's static set,
# which for CV2Mix is deliberately empty. All 103 of its charts scored 0 on a
# perfect play. This names a song rather than taking one from the environment,
# because which songs are CV2's is a property of the library.
add_test(NAME judge_cv2
         COMMAND ez2judge --mode CV2Mix --song 21)
set_tests_properties(judge_cv2 PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "rate    100.00%"
  FAIL_REGULAR_EXPRESSION "notes   0 judged")

# A NOTE ORDER MUST NOT CHANGE WHAT YOU HAVE TO HIT. MIRROR relocates every
# lane and a perfect play must still be perfect: if the shuffle created or
# lost a note the rate would move, and that is the only failure here that
# matters. The mirrors need the `.gds` control ids, so this also pins that
# ez2judge builds its lane map from the descriptor rather than from the mode's
# static lane set - without the ids MIRROR is still fine (it goes by position)
# but KEY and SP would silently do nothing.
add_test(NAME judge_order
         COMMAND ez2judge --mode StreetMix --song 6dancewith --order MIRROR)
set_tests_properties(judge_order PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "rate    100.00%"
  FAIL_REGULAR_EXPRESSION "order: MIRROR -> 0 swaps")

add_test(NAME judge_order_key
         COMMAND ez2judge --mode StreetMix --song 6dancewith --order KEY)
set_tests_properties(judge_order_key PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "rate    100.00%"
  FAIL_REGULAR_EXPRESSION "control ids unknown")

# THE DECODER, WITH NO WINDOW IN THE WAY. `bga_video` renders a movie frame
# through the platform layer and so needs a display; on a headless box - and on
# the Windows cross build under wine, where SDL cannot reach a video driver at
# all - it skips, and until this existed nothing checked the decoder there.
if(FFMPEG_FOUND)
  add_executable(test_video tests/test_video.c)
  target_link_libraries(test_video PRIVATE ez2media ez2core)
  target_compile_definitions(test_video PRIVATE EZ2_HAVE_VIDEO=1)
  add_test(NAME video_decode COMMAND test_video)
  set_tests_properties(video_decode PROPERTIES
    SKIP_RETURN_CODE 77
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

add_executable(test_vfs tests/test_vfs.c)
target_link_libraries(test_vfs PRIVATE ez2core)
add_test(NAME vfs_resolve COMMAND test_vfs)

add_executable(test_session tests/test_session.c)
target_link_libraries(test_session PRIVATE ez2core)
add_test(NAME session_flow COMMAND test_session)

add_executable(test_credit tests/test_credit.c)
target_link_libraries(test_credit PRIVATE ez2core)
add_test(NAME credit_counter COMMAND test_credit)

add_executable(test_noteorder tests/test_noteorder.c)
target_link_libraries(test_noteorder PRIVATE ez2core)
add_test(NAME note_order COMMAND test_noteorder)

add_executable(test_selectwheel tests/test_selectwheel.c)
target_link_libraries(test_selectwheel PRIVATE ez2core)
add_test(NAME select_wheel COMMAND test_selectwheel)

add_executable(test_scroll tests/test_scroll.c)
target_link_libraries(test_scroll PRIVATE ez2core)
add_test(NAME note_scroll COMMAND test_scroll)

add_executable(test_testmenu tests/test_testmenu.c)
target_link_libraries(test_testmenu PRIVATE ez2core)
add_test(NAME test_menu COMMAND test_testmenu)

add_executable(test_speed tests/test_speed.c)
target_link_libraries(test_speed PRIVATE ez2core)
add_test(NAME speed_steps COMMAND test_speed)

add_executable(test_stageini tests/test_stageini.c)
target_link_libraries(test_stageini PRIVATE ez2core)
add_test(NAME stage_courses COMMAND test_stageini)

add_executable(test_songdb tests/test_songdb.c)
target_link_libraries(test_songdb PRIVATE ez2core)
add_test(NAME song_table COMMAND test_songdb)

add_executable(test_usersongs tests/test_usersongs.c)
target_link_libraries(test_usersongs PRIVATE ez2core)
add_test(NAME user_songs COMMAND test_usersongs)

add_executable(test_textspec tests/test_textspec.c)
target_link_libraries(test_textspec PRIVATE ez2core)
target_compile_definitions(test_textspec PRIVATE EZ2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME text_spec COMMAND test_textspec)

add_executable(test_bmson tests/test_bmson.c)
target_link_libraries(test_bmson PRIVATE ez2core)
add_test(NAME bmson_import COMMAND test_bmson)

add_executable(test_mix tests/test_mix.c)
target_link_libraries(test_mix PRIVATE ez2core)
add_test(NAME mix_units COMMAND test_mix)

add_executable(test_gds tests/test_gds.c)
target_link_libraries(test_gds PRIVATE ez2core)
add_test(NAME gds_slots COMMAND test_gds)

add_executable(test_pvi tests/test_pvi.c)
target_link_libraries(test_pvi PRIVATE ez2core)
add_test(NAME pvi_skin COMMAND test_pvi)

# The Wide switch and the anchor rule. No renderer: it links ez2core only and
# includes platform.h purely to check the two anchor enums still agree.
add_executable(test_layout tests/test_layout.c)
target_link_libraries(test_layout PRIVATE ez2core)
add_test(NAME layout_anchors COMMAND test_layout)

# The port's own settings file - defaults, round trip, and what a hand-edited
# or partial file does.
add_executable(test_portcfg tests/test_portcfg.c)
target_link_libraries(test_portcfg PRIVATE ez2core)
add_test(NAME port_settings COMMAND test_portcfg)

# Where the port's own settings live. The four hand-rolled copies of this
# resolver all returned "nowhere" on Windows, so nothing saved or loaded; this
# pins every branch by moving the environment out from under it.
add_executable(test_cfgdir tests/test_cfgdir.c)
target_link_libraries(test_cfgdir PRIVATE ez2core)
add_test(NAME config_dir COMMAND test_cfgdir)

# Which sound cards a machine has, out of /proc/asound - the list the AUDIO
# DEVICE row offers. Canned text, so it runs on a build box with no sound.
add_executable(test_audiodev tests/test_audiodev.c)
target_link_libraries(test_audiodev PRIVATE ez2core)
add_test(NAME audio_devices COMMAND test_audiodev)

# The binding grammar - a key, a pad button, a hat direction, a turntable -
# and the file it lives in. Text only: no SDL, no window, nothing plugged in.
add_executable(test_bindspec tests/test_bindspec.c)
target_link_libraries(test_bindspec PRIVATE ez2core)
add_test(NAME bindings COMMAND test_bindspec)

# The cabinet's lamps: the model transcribed from the matched functions, the
# binding file, and the HID output-report parser that makes an output index
# mean what it means in 2EZConfig. No device is touched, so it runs anywhere.
add_executable(test_lamps tests/test_lamps.c)
target_link_libraries(test_lamps PRIVATE ez2core)
add_test(NAME lamps COMMAND test_lamps)

# THE PLUGIN PROTOCOL'S WIRE TEXT. Escaping is the whole risk: one unescaped
# quote in a player name does not corrupt a field, it ends the line early and
# every parser downstream rejects the record.
add_executable(test_pluginmsg tests/test_pluginmsg.c)
target_link_libraries(test_pluginmsg PRIVATE ez2core)
add_test(NAME plugin_messages COMMAND test_pluginmsg)

# PER-PLAYER OPTIONS, and the equality rule the play loop branches on: when
# the two sides match it takes the single-skin path that predates any of this,
# which is what keeps one-player runs bit-identical.
add_executable(test_playeropts tests/test_playeropts.c)
target_link_libraries(test_playeropts PRIVATE ez2core)
add_test(NAME player_options COMMAND test_playeropts)

add_executable(test_rng tests/test_rng.c)
target_link_libraries(test_rng PRIVATE ez2core)
add_test(NAME rng_msvc COMMAND test_rng)

add_executable(test_mode tests/test_mode.c)
target_link_libraries(test_mode PRIVATE ez2core)
add_test(NAME mode_lanes COMMAND test_mode)

add_executable(test_oracle tests/test_oracle.c)
target_link_libraries(test_oracle PRIVATE ez2core)

# The oracle test needs the game, which is not in this repository. It skips
# itself when EZ2_INI is unset or the files are missing.
add_test(NAME oracle_ini COMMAND test_oracle)
set_tests_properties(oracle_ini PROPERTIES
  SKIP_RETURN_CODE 77
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
)

# Last, so every executable it stages is already defined.
ez2_dropin_target()
