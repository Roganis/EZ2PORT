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
  # -Wformat-truncation is off on purpose: `snprintf(buf, sizeof buf, "%s",
  # src)` is this tree's deliberate bounded copy, and the warning fires on
  # every one of them without finding a defect.
  add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-format-truncation)
endif()

# --- ez2core: portable engine pieces with no platform dependency ------------
add_library(ez2core STATIC
  ez2/crypt.c
  ez2/keytable.c
  ez2/theme.c
  ez2/scenetrace.c
  ez2/screenspec.c
  ez2/flowspec.c
  ez2/abm.c
  ez2/dds.c
  ez2/str.c
  ez2/strplay.c
  ez2/scr.c
  ez2/bm3.c
  ez2/chart.c
  ez2/bpmline.c
  ez2/chartpair.c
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
  ez2/tone.c
  ez2/loudness.c
  ez2/loudscan.c
  ez2/chartmix.c
  ez2/thread.c
  ez2/mbcomp.c
  ez2/master.c
  ez2/framestats.c
  ez2/benchreport.c
  ez2/kezvoice.c
  ez2/songdb.c
  ez2/usersongs.c
  ez2/songindex.c
  ez2/keymap.c
  ez2/picbga.c
  ez2/usercats.c
  ez2/json.c
  ez2/zip.c
  ez2/soundpack.c
  ez2/update.c
  ez2/clipjson.c
  ez2/bmson.c
  ez2/ttf.c
  ez2/textspec.c
  ez2/vfs.c
  ez2/cfgdir.c
  ez2/pluginmsg.c
  ez2/playeropts.c
  ez2/file.c
  ez2/noteorder.c
  ez2/optword.c
  ez2/selectwheel.c
  ez2/selectopts.c
  ez2/selecttabs.c
  ez2/songsearch.c
  ez2/selectcode.c
  ez2/cardprofile.c
  ez2/totp.c
  ez2/skill.c
  ez2/rankgrade.c
  ez2/phoneapi.c
  ez2/dhkey.c
  ez2/qr.c
  ez2/lanecover.c
  ez2/session.c
  ez2/ranking.c
  ez2/savefile.c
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
# stb_truetype is somebody else's header: SYSTEM keeps its warnings out of
# our build (every STBTT_STATIC function it does not use is "unused").
target_include_directories(ez2core SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_include_directories(ez2core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ez2core PUBLIC m)
# ez2/thread.c: POSIX threads off Windows (the Win32 calls on it, so the
# drop-in grows no winpthread dependency)
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(ez2core PUBLIC Threads::Threads)
endif()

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
  add_library(ez2media STATIC media/video.c media/movie.c media/videoplay.c media/audio.c media/image.c)
  target_include_directories(ez2media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(ez2media PUBLIC PkgConfig::FFMPEG ez2core)
  message(STATUS "ez2port: ffmpeg found - video enabled")
else()
  message(STATUS "ez2port: no ffmpeg - building without video")
endif()

# --- ez2scene: the BGA renderer ---------------------------------------------
#
# It draws, so it cannot live in ez2core; both ez2bga and ez2play want it, so
# it should not live in either. The platform symbols it calls are resolved by
# whichever backend the linking tool pulls in.
add_library(ez2scene STATIC scene/bga.c scene/bm3bga.c scene/skin.c scene/lights.c
            scene/scenehost.c)
target_include_directories(ez2scene PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ez2scene PUBLIC ez2core)
# scenehost.c loads the optional EZ2DEMOSCENE library (SCENE-RENDERER.md)
if(NOT WIN32)
  target_link_libraries(ez2scene PUBLIC ${CMAKE_DL_LIBS})
endif()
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
if(FFMPEG_FOUND)      # a song's sounds may be OGG (ez2/soundpack.h)
  target_link_libraries(ez2render PRIVATE ez2media)
  target_compile_definitions(ez2render PRIVATE EZ2_HAVE_VIDEO=1)
endif()

add_executable(ez2judge tools/ez2judge.c)
target_link_libraries(ez2judge PRIVATE ez2core m)

add_executable(ez2lanes tools/ez2lanes.c)
target_link_libraries(ez2lanes PRIVATE ez2core)

add_executable(ez2trace tools/ez2trace.c)
target_link_libraries(ez2trace PRIVATE ez2core m)

# The .str/.scr writers' acceptance test (MODDING.md 2.1): core only, no SDL.
add_executable(ez2roundtrip tools/ez2roundtrip.c)
target_link_libraries(ez2roundtrip PRIVATE ez2core)

enable_testing()
# A test judged by what it prints must also have exited well (exitstatus.sh;
# the FAIL_REGULAR_EXPRESSION half is at the end of this file). CMake 3.29 puts
# CMAKE_TEST_LAUNCHER before every test that runs one of our programs; the few
# that start with another command name EZ2_EXITSTATUS themselves.
set(EZ2_EXITSTATUS)
if(NOT CMAKE_HOST_WIN32)
  set(EZ2_EXITSTATUS sh ${CMAKE_CURRENT_SOURCE_DIR}/tests/exitstatus.sh)
  set(CMAKE_TEST_LAUNCHER ${EZ2_EXITSTATUS})
endif()

# --- platform layer ---------------------------------------------------------
# SDL3. Absent = the core and tools still build, which is what keeps the crypt
# pipeline testable on a machine with no graphics.
find_package(SDL3 QUIET)
# release.py's Linux build: SDL's library travels beside the programs
option(EZ2_BUNDLE_SDL "stage SDL's shared library in the drop-in folder" OFF)
if(EZ2_BUNDLE_SDL AND NOT WIN32)
  set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
  set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()
# the scene renderer's loader threads (scene/bm3bga.c: a beatmania III
# scene's pages decode off the game thread) are SDL's
if(SDL3_FOUND)
  target_link_libraries(ez2scene PUBLIC SDL3::SDL3)
  target_compile_definitions(ez2scene PRIVATE EZ2_SCENE_THREADS=1)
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

# THE PORT'S OWN FONTS. Names in Japanese, Korean and Chinese are in Noto Sans
# CJK, cut down by tools/cjkfont.py, so that they look the same everywhere. An imported song's title plate, version badge and
# category label are rendered in the game's style from Roboto Bold
# (third_party/fonts, Apache-2.0), which the build copies beside the
# executable so ez2/ttf.c finds it without a system font.
add_custom_target(ez2_fonts ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Roboto-Bold.ttf
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/FiraSans-Light.ttf
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NotoSansCJK-Bold.ttc
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NotoSansCJK-Regular.ttc
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/DejaVuSans-Bold.ttf
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-OFL-NotoSansCJK.txt
          ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-DejaVu.txt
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

# The phone app's pages, for the phones that have none (tools/ez2phones.c).
add_custom_target(ez2_phone_pages ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_CURRENT_SOURCE_DIR}/reader/phone/assets/ui ${CMAKE_CURRENT_BINARY_DIR}/phone
  COMMENT "the phone pages -> the output folder")

# THE SCREEN MANIFESTS (MODDING.md 2.4, ez2/screenspec.h): the flavour
# screens as data, copied beside the executable as screens/.
add_custom_target(ez2_screens ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/screens
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/warning.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/warningshort.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/modeintro.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/interlude.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/gameover.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/ending.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/title.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/modeselect.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/select.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/result.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/totalresult.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/ranking.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/testmenu.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/flow.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/tutorial.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/play.ini
          ${CMAKE_CURRENT_BINARY_DIR}/screens
  COMMENT "screens/*.ini -> the output folder")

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
  foreach(t ez2play ez2lights ez2input ez2reader ez2phones)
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
  elseif(EZ2_BUNDLE_SDL AND TARGET SDL3::SDL3)
    # Linux, for release.py: the library beside the program, under the name
    # the program asks for, and found there ($ORIGIN).
    list(APPEND copies
         COMMAND ${CMAKE_COMMAND} -E copy_if_different
                 $<TARGET_FILE:SDL3::SDL3> ${stage}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3>
         COMMAND ${CMAKE_STRIP} --strip-unneeded
                 ${stage}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3>)
  endif()
  list(APPEND copies
       COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}/fonts
       COMMAND ${CMAKE_COMMAND} -E copy_if_different
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Roboto-Bold.ttf
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/FiraSans-Light.ttf
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NotoSansCJK-Bold.ttc
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/NotoSansCJK-Regular.ttc
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/DejaVuSans-Bold.ttf
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-OFL-NotoSansCJK.txt
               ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/LICENSE-DejaVu.txt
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
               ${stage}/text
       COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}/screens
       COMMAND ${CMAKE_COMMAND} -E copy_if_different
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/warning.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/warningshort.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/modeintro.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/interlude.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/gameover.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/ending.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/title.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/modeselect.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/select.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/result.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/totalresult.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/ranking.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/testmenu.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/flow.ini
               ${CMAKE_CURRENT_SOURCE_DIR}/screens/tutorial.ini
          ${CMAKE_CURRENT_SOURCE_DIR}/screens/play.ini
               ${stage}/screens)
  list(APPEND copies
       COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/reader/phone/assets/ui ${stage}/phone)
  # the notices go wherever the programs do
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/dropin-README.txt.in
                 ${stage}/EZ2PORT-README.txt COPYONLY)
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/LICENSE ${stage}/licenses/LICENSE.txt COPYONLY)
  configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/release-third-party.txt
                 ${stage}/licenses/THIRD-PARTY.txt COPYONLY)
  add_custom_target(dropin
    COMMAND ${CMAKE_COMMAND} -E make_directory ${stage}
    ${copies}
    COMMENT "staging the drop-in folder in ${stage}")
endfunction()


if(SDL3_FOUND)
  add_subdirectory(platform/gl)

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

  # The original machine's I/O card (platform/common/ezcabinet.c), simulated.
  add_executable(test_cabinet tests/test_cabinet.c)
  target_link_libraries(test_cabinet PRIVATE ez2platform_gl)
  add_test(NAME cabinet_card COMMAND test_cabinet)
  set_tests_properties(cabinet_card PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy"
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # The editor's seams (EZ2EDIT-ROADMAP.md P1, P2): the event hook, and an
  # offscreen canvas that must be the window's picture pixel for pixel.
  add_executable(test_canvastarget tests/test_canvastarget.c)
  target_link_libraries(test_canvastarget PRIVATE ez2platform_gl)
  add_test(NAME canvas_target COMMAND test_canvastarget)
  set_tests_properties(canvas_target PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # The texture prefetch: what its thread makes is what a plain load makes, and
  # language, themes and list may change under it. No game needed.
  add_executable(test_prefetch tests/test_prefetch.c)
  target_link_libraries(test_prefetch PRIVATE ez2platform_gl)
  target_compile_definitions(test_prefetch PRIVATE EZ2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME texture_prefetch COMMAND test_prefetch)
  set_tests_properties(texture_prefetch PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # A clip and a scene from memory draw what their files draw (P3), and a
  # real clip is the same in a target as in the window. Needs the game.
  add_executable(test_clipmem tests/test_clipmem.c)
  target_link_libraries(test_clipmem PRIVATE ez2scene ez2platform_gl ez2core m)
  if(FFMPEG_FOUND)
    target_link_libraries(test_clipmem PRIVATE ez2media)
  endif()
  add_test(NAME clip_memory COMMAND test_clipmem)
  set_tests_properties(clip_memory PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # A theme's sound as an author saved it: a real WAV loads (D5).
  add_executable(test_soundwav tests/test_soundwav.c)
  target_link_libraries(test_soundwav PRIVATE ez2platform_gl)
  add_test(NAME sound_wav COMMAND test_soundwav ${CMAKE_CURRENT_BINARY_DIR})
  set_tests_properties(sound_wav PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_AUDIODRIVER=dummy;SDL_VIDEODRIVER=offscreen"
    PASS_REGULAR_EXPRESSION "PASSED"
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
  # EZ2EDIT (EZ2EDIT-ROADMAP.md): the native theming editor - Dear ImGui
  # (third_party/imgui, decision A) in the port's own window and GL context.
  # ImGui's own files are somebody else's code: compiled with its warnings
  # off, and SYSTEM so its headers do not warn in ours.
  add_library(imgui STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/imgui_demo.cpp
    third_party/imgui/backends/imgui_impl_sdl3.cpp
    third_party/imgui/backends/imgui_impl_opengl3.cpp)
  target_include_directories(imgui SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
  target_link_libraries(imgui PUBLIC SDL3::SDL3 ${CMAKE_DL_LIBS})
  target_compile_options(imgui PRIVATE -w)

  add_executable(ez2edit tools/ez2edit/main.cpp
    tools/ez2edit/ui/documents.cpp tools/ez2edit/ui/preview.cpp
    tools/ez2edit/ui/timeline.cpp tools/ez2edit/ui/props.cpp
    tools/ez2edit/ui/edits.cpp tools/ez2edit/ui/script.cpp
    tools/ez2edit/ui/textures.cpp tools/ez2edit/ui/scene.cpp
    tools/ez2edit/ui/tree.cpp tools/ez2edit/ui/asset.cpp tools/ez2edit/ui/screen.cpp
    tools/ez2edit/ui/live.cpp tools/ez2edit/ui/plates.cpp tools/ez2edit/ui/themes.cpp)
  target_link_libraries(ez2edit PRIVATE ez2editcore ez2session ez2scene ez2platform_gl ez2core imgui m)
  if(FFMPEG_FOUND)
    target_link_libraries(ez2edit PRIVATE ez2media)
  endif()
  # the shell opens, lays out its dock space, shoots and saves its layout -
  # in a throwaway config folder, so the user's own is never touched
  add_test(NAME ez2edit_shell
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_test_cfg
                   --frames 5 --shot ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_shell.bmp)
  set_tests_properties(ez2edit_shell PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_test_cfg;EZ2_ROOT=;EZ2_THEME=;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "shot .* written|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|no window")

  # step 1, end to end: the viewer opens the game's clip (EZ2_STR, as
  # bga_render uses; the root is EZ2_ROOT by the project rules) and plays it
  add_test(NAME ez2edit_viewer
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_test_cfg
                   --open-env EZ2_STR --play --frames 40
                   --shot ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_viewer.bmp)
  set_tests_properties(ez2edit_viewer PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_test_cfg;EZ2_THEME=;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "opened .* layers.*shot .* written|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|no window|not in the game|not a clip|cannot read")

  # step 2, by hand but scripted: the game's b3.str edited through the
  # editor's own input (tests/ez2edit/step2.ezs) - select, drag, undo, redo,
  # a key moved in time, added and deleted, turned, nudged, copied and
  # pasted, saved into a scratch theme that is emptied first
  add_test(NAME ez2edit_step2_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step2)
  set_tests_properties(ez2edit_step2_clean PROPERTIES FIXTURES_SETUP ez2edit_step2)
  add_test(NAME ez2edit_step2
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step2/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step2/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step2.ezs
                   "bg\\Complex\\b3.str")
  set_tests_properties(ez2edit_step2 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step2
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step2/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 3, scripted: pictures replaced (the canvas checked pixel by pixel),
  # dropped as a new layer and a new texture, a flipbook, saved
  add_test(NAME ez2edit_step3_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step3)
  set_tests_properties(ez2edit_step3_clean PROPERTIES FIXTURES_SETUP ez2edit_step3)
  add_test(NAME ez2edit_step3
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step3/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step3/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step3.ezs
                   "bg\\Complex\\b3.str")
  set_tests_properties(ez2edit_step3 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step3
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step3/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 4: the scene document - every edit undone to the original bytes
  add_executable(test_scene tests/test_scene.c)
  target_link_libraries(test_scene PRIVATE ez2editcore ez2scene ez2platform_gl ez2core m)
  if(FFMPEG_FOUND)
    target_link_libraries(test_scene PRIVATE ez2media)
  endif()
  add_test(NAME editor_scene COMMAND ${EZ2_EXITSTATUS} ${CMAKE_COMMAND} -E env --unset=EZ2_THEME
           $<TARGET_FILE:test_scene> ${CMAKE_CURRENT_BINARY_DIR}/test_scene_scratch)
  set_tests_properties(editor_scene PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # step 6: textures, flipbooks, movies, sounds out of and into a theme;
  # the zip half needs no game
  add_executable(test_assets tests/test_assets.c)
  target_link_libraries(test_assets PRIVATE ez2editcore ez2scene ez2platform_gl ez2core m)
  if(FFMPEG_FOUND)
    target_link_libraries(test_assets PRIVATE ez2media)
    target_compile_definitions(test_assets PRIVATE EZ2_HAVE_VIDEO=1)
  endif()
  add_test(NAME editor_assets COMMAND ${EZ2_EXITSTATUS} ${CMAKE_COMMAND} -E env --unset=EZ2_THEME
           $<TARGET_FILE:test_assets> ${CMAKE_CURRENT_BINARY_DIR}/test_assets_scratch)
  set_tests_properties(editor_assets PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 300
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  # step 4, scripted: Complex.scr in scene mode - a record selected, dragged
  # to another section and tick, undone and redone, added and deleted,
  # picked on the picture, saved, and its clip opened in a tab of its own
  add_test(NAME ez2edit_step4_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step4)
  set_tests_properties(ez2edit_step4_clean PROPERTIES FIXTURES_SETUP ez2edit_step4)
  add_test(NAME ez2edit_step4
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step4/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step4/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step4.ezs
                   "bg\\Complex\\Complex.scr")
  set_tests_properties(ez2edit_step4 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step4
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step4/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 5, scripted: the game tree - searched, a clip opened from it and
  # saved (the badge), rows selected by click / Ctrl / Shift, exported and
  # reset together, a reset leaving an open tab's file alone
  add_test(NAME ez2edit_step5_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step5)
  set_tests_properties(ez2edit_step5_clean PROPERTIES FIXTURES_SETUP ez2edit_step5)
  add_test(NAME ez2edit_step5
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step5/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step5/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step5.ezs)
  set_tests_properties(ez2edit_step5 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step5
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step5/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 6, scripted: the Asset panel's buttons and their file dialogs -
  # a texture, the coin flipbook and a still, a sound, a movie, a
  # selection's PNGs as a zip and back
  add_test(NAME ez2edit_step6_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step6)
  set_tests_properties(ez2edit_step6_clean PROPERTIES FIXTURES_SETUP ez2edit_step6)
  add_test(NAME ez2edit_step6
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step6/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step6/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step6.ezs)
  set_tests_properties(ez2edit_step6 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step6
    SKIP_RETURN_CODE 77
    TIMEOUT 300
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step6/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 7a, scripted: the screen composer on the title - shot by a child
  # ez2play, a role dragged, nudged, typed, re-pointed, anchored, reset
  add_test(NAME ez2edit_step7_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7)
  set_tests_properties(ez2edit_step7_clean PROPERTIES FIXTURES_SETUP ez2edit_step7)
  add_test(NAME ez2edit_step7
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step7.ezs)
  set_tests_properties(ez2edit_step7 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step7
    SKIP_RETURN_CODE 77
    TIMEOUT 600
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 7b, scripted: the title running inside the editor - replayed to a
  # frame twice to the same picture, stepped, a role dragged on the running
  # screen, another screen and back
  add_test(NAME ez2edit_step7b_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7b)
  set_tests_properties(ez2edit_step7b_clean PROPERTIES FIXTURES_SETUP ez2edit_step7b)
  add_test(NAME ez2edit_step7b
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7b/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7b/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step7b.ezs)
  set_tests_properties(ez2edit_step7b PROPERTIES
    FIXTURES_REQUIRED ez2edit_step7b
    SKIP_RETURN_CODE 77
    TIMEOUT 600
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step7b/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # SCENE-RENDERER.md step 5, scripted: a theme's EZ2SKIN scene in the
  # composer (added from the theme's own projects, reset) - and, when the
  # scene library is named at configure time (EZ2_EMBED_LIB), drawn inside
  # the live screen and replayed to the same picture
  foreach(t step5scene step5scene_live)
    if(t STREQUAL "step5scene_live" AND NOT DEFINED ENV{EZ2_EMBED_LIB})
      continue()
    endif()
    add_test(NAME ez2edit_${t}_clean
             COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_${t})
    add_test(NAME ez2edit_${t}_setup
             COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/scenes
                     ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_${t}/theme/scenes)
    set_tests_properties(ez2edit_${t}_clean ez2edit_${t}_setup PROPERTIES FIXTURES_SETUP ez2edit_${t})
    set_tests_properties(ez2edit_${t}_setup PROPERTIES DEPENDS ez2edit_${t}_clean)
    add_test(NAME ez2edit_${t}
             COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_${t}/cfg
                     --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_${t}/theme
                     --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/${t}.ezs)
    set(_env "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_${t}/cfg;EZ2_SKIP_IF_ABSENT=1")
    if(t STREQUAL "step5scene_live")
      list(APPEND _env "EZ2_EMBED_LIB=$ENV{EZ2_EMBED_LIB}")
    endif()
    set_tests_properties(ez2edit_${t} PROPERTIES
      FIXTURES_REQUIRED ez2edit_${t}
      SKIP_RETURN_CODE 77
      TIMEOUT 600
      ENVIRONMENT "${_env}"
      PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
      FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")
  endforeach()

  # step 8, scripted: a text plate restyled, saved, reset; a theme made,
  # carded, played, renamed while edited, a file removed, exported
  add_test(NAME ez2edit_step8_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step8)
  set_tests_properties(ez2edit_step8_clean PROPERTIES FIXTURES_SETUP ez2edit_step8)
  add_test(NAME ez2edit_step8
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step8/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step8/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step8.ezs)
  set_tests_properties(ez2edit_step8 PROPERTIES
    FIXTURES_REQUIRED ez2edit_step8
    SKIP_RETURN_CODE 77
    TIMEOUT 300
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_step8/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 9: --script FILE --shot OUT - a whole flow run headless, then its
  # picture (what replaced the browser editor's selftest)
  add_test(NAME ez2edit_script_shot_clean
           COMMAND ${CMAKE_COMMAND} -E rm -rf ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_script_shot)
  set_tests_properties(ez2edit_script_shot_clean PROPERTIES FIXTURES_SETUP ez2edit_script_shot)
  add_test(NAME ez2edit_script_shot
           COMMAND ez2edit --config-dir ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_script_shot/cfg
                   --theme ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_script_shot/theme
                   --script ${CMAKE_CURRENT_SOURCE_DIR}/tests/ez2edit/step2.ezs
                   --shot ${CMAKE_CURRENT_BINARY_DIR}/ez2edit_script_shot/shot.bmp
                   "bg\\Complex\\b3.str")
  set_tests_properties(ez2edit_script_shot PROPERTIES
    FIXTURES_REQUIRED ez2edit_script_shot
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/ez2edit_script_shot/cfg;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "script: [0-9]+ checks, 0 failed.*shot .* written|SKIP"
    FAIL_REGULAR_EXPRESSION "FAIL:|FAILED|no window|imgui-error")

  # step 1: the clip document - game paths, and no stale picture on a scrub
  add_executable(test_docclip tests/test_docclip.c)
  target_link_libraries(test_docclip PRIVATE ez2editcore ez2scene ez2platform_gl ez2core m)
  if(FFMPEG_FOUND)
    target_link_libraries(test_docclip PRIVATE ez2media)
  endif()
  add_test(NAME editor_docclip COMMAND test_docclip)
  set_tests_properties(editor_docclip PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

  add_executable(ez2bga tools/ez2bga.c)
  target_link_libraries(ez2bga PRIVATE ez2scene ez2platform_gl ez2core m)
  if(FFMPEG_FOUND)
    target_link_libraries(ez2bga PRIVATE ez2media)
    target_compile_definitions(ez2bga PRIVATE EZ2_HAVE_VIDEO=1)
  endif()

  # A beatmania III scene, run through its own VM and put on the screen
  # (BM3-BGA.md). The library is not shipped, so point BM3_SCENE at an
  # INDEX.IDX to exercise it; without one the path does not exist and the
  # test skips exactly as the other game-data tests do.
  if(DEFINED ENV{BM3_SCENE})
    set(BM3_SCENE_PATH $ENV{BM3_SCENE})
  else()
    set(BM3_SCENE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/tests/absent/INDEX.IDX)
  endif()
  add_test(NAME bm3_render
           COMMAND ez2bga ${BM3_SCENE_PATH} --at 4
                   --shot ${CMAKE_CURRENT_BINARY_DIR}/bm3.bmp)
  set_tests_properties(bm3_render PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
    # only the beatmania III path prints this, so the test cannot pass by
    # rendering something else
    PASS_REGULAR_EXPRESSION "beatmania III scene")

  include(tools/bm3tests.cmake OPTIONAL)

  # THE BACKGROUND HAS TO CHANGE DURING THE SONG. A beatmania III song names
  # measures at which the scene is replaced rather than one scene throughout
  # (BM3-BGA.md 8.3), and showing the first one for four minutes was a real
  # defect the owner reported. Two scenes, a half-second measure, and the
  # second change has to be reached and announced.
  # A change is scheduled in one of two spellings and both have to land at the
  # right SECOND, which is what the compositor works in since 2026-09-15: a
  # bare measure, multiplied by --bar-seconds, and a time with a trailing `s`
  # that is used as it stands. Measure 2 at half a second a bar is 1.000 s.
  if(DEFINED ENV{BM3_LIBRARY})
    add_test(NAME bm3_change
             COMMAND ez2bga $ENV{BM3_LIBRARY}/MEM/HUNYAKO/INDEX.IDX
                     --bar-seconds 0.5 --trace --at 3 --beat 30
                     --changes "0:$ENV{BM3_LIBRARY}/MEM/HUNYAKO/INDEX.IDX,2:$ENV{BM3_LIBRARY}/MEM/BUS/INDEX.IDX")
    set_tests_properties(bm3_change PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "CHANGE at 1\\.000 s")
    add_test(NAME bm3_change_timed
             COMMAND ez2bga $ENV{BM3_LIBRARY}/MEM/HUNYAKO/INDEX.IDX
                     --bar-seconds 0.5 --trace --at 3 --beat 30
                     --changes "2.25s:$ENV{BM3_LIBRARY}/MEM/BUS/INDEX.IDX")
    set_tests_properties(bm3_change_timed PROPERTIES
      SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
      PASS_REGULAR_EXPRESSION "CHANGE at 2\\.2[0-9]* s")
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

  # The first thing in the port that is a game rather than a tool. THE
  # SESSION IS A LIBRARY (EZ2EDIT-ROADMAP.md 7b): every file but the few-line
  # main is ez2session, which ez2play links and the editor runs in-process
  # (ez2play_main on a fiber, the platform embedded - platform.h). The code
  # is the same code; ez2play is main() calling it.
  add_library(ez2session STATIC
    tools/ez2play/main.c tools/ez2play/core.c tools/ez2play/play.c
    tools/ez2play/select.c tools/ez2play/title.c tools/ez2play/demo.c tools/ez2play/result.c tools/ez2play/rankbar.c tools/ez2play/advanced.c tools/ez2play/bpmbar.c tools/ez2play/scorebar.c
    tools/ez2play/screens.c tools/ez2play/flow.c
    tools/ez2play/clips.c tools/ez2play/ranking.c tools/ez2play/testmenu.c
    tools/ez2play/portmenu.c tools/ez2play/bench.c tools/ez2play/measure.c
    tools/ez2play/mastertest.c
    tools/ez2play/update.c
    tools/ez2play/skinexport.c tools/ez2play/transition.c
    tools/ez2play/deck.c tools/ez2play/warm.c tools/ez2play/ahead.c
    tools/ez2play/samples.c
    tools/ez2play/cards.c
    tools/ez2play/phones.c tools/ez2play/playlog.c)
  add_dependencies(ez2session ez2_version)
  target_include_directories(ez2session PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/gen)
  # ez2scene BEFORE the platform library: scene/lights.c calls the seam's
  # ezLights*, and a static archive listed first cannot be revisited for a
  # symbol a later archive turns out to need.
  target_link_libraries(ez2session PUBLIC ez2scene ez2platform_gl ez2core m)
  add_executable(ez2play tools/ez2play/exe.c)
  add_dependencies(ez2play ez2_version)
  target_link_libraries(ez2play PRIVATE ez2session)

  # The lamp binding helper - 2EZConfig's light page as a command line. It
  # needs the HID half of the platform layer and nothing else; it opens no
  # window, so it runs on a cabinet over ssh.
  add_executable(ez2lights tools/ez2lights.c)
  target_link_libraries(ez2lights PRIVATE ez2platform_gl ez2core)

  # The input side of the same job: find a controller's button numbers, and
  # bind them. --watch needs the event pump, so it links the whole backend.
  add_executable(ez2input tools/ez2input.c)
  target_link_libraries(ez2input PRIVATE ez2platform_gl ez2core)

  # The card reader's wire: serial on one side, the port's pipe on the other.
  add_executable(ez2reader tools/ez2reader.c tools/espflash.c)
  target_link_libraries(ez2reader PRIVATE ez2core)
  if(WIN32)
    target_link_libraries(ez2reader PRIVATE setupapi)
    # A console program gets a window of its own from a game that has let its
    # console go: one for each reader, in front of the game (the cabinet).
    set_target_properties(ez2reader PROPERTIES WIN32_EXECUTABLE ON)
  endif()

  # The phones in the room: the network on one side, the port's pipe on the other.
  add_executable(ez2phones tools/ez2phones.c)
  target_link_libraries(ez2phones PRIVATE ez2core)
  if(WIN32)
    target_link_libraries(ez2phones PRIVATE ws2_32 iphlpapi)
    set_target_properties(ez2phones PROPERTIES WIN32_EXECUTABLE ON)
  endif()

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

  # ONE CELL OF AN ATLAS, MAGNIFIED, MUST NOT CARRY ITS NEIGHBOUR. A `.str`
  # layer names a uv RECT and the BGA's art is merged sheets, so half a texel
  # past the rect is another sprite; at 640x480 the sample never goes there
  # and at any larger window it does. Nothing else in the suite can see this -
  # a shot of the real thing at 1:1 is clean by construction - so the test
  # draws its own 2x2 atlas and reads the frame back. Without the clamp in
  # gl_platform.c it reports 15,323 contaminated pixels.
  add_test(NAME gfx_uvclamp
           COMMAND ez2gfxdemo --uvclamp
                   --shot ${CMAKE_CURRENT_BINARY_DIR}/uvclamp.bmp)
  set_tests_properties(gfx_uvclamp PROPERTIES
    SKIP_RETURN_CODE 77
    ENVIRONMENT "SDL_VIDEODRIVER=offscreen;EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "uvclamp: ok"
    FAIL_REGULAR_EXPRESSION "uvclamp: FAIL")

  # OPENGL 2.1 (platform/gl/gl21.c, for the cabinets' own computers) DRAWS WHAT
  # 3.3 DRAWS: every recipe under every blend, both ways, one picture.
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_FOUND AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME gfx_gl21
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/gl21_same.py
                     $<TARGET_FILE:ez2gfxdemo> ${CMAKE_CURRENT_BINARY_DIR})
    set_tests_properties(gfx_gl21 PROPERTIES SKIP_RETURN_CODE 77
      ENVIRONMENT "SDL_VIDEODRIVER=offscreen")
  endif()
else()
  message(STATUS "ez2port: no SDL3 found - building core and tools only")
endif()

# --- tests ------------------------------------------------------------------

# A self-contained test on the core library: one source file under tests/,
# linked against ez2core only, registered under NAME. Thirty-odd tests are
# exactly this shape; the ones that need an argument, a define or another
# library are still spelled out below.
function(ez2_core_test target name)
  add_executable(${target} tests/${target}.c)
  target_link_libraries(${target} PRIVATE ez2core)
  add_test(NAME ${name} COMMAND ${target})
endfunction()

add_executable(test_crypt tests/test_crypt.c)
target_link_libraries(test_crypt PRIVATE ez2core)

add_test(NAME crypt_golden
         COMMAND test_crypt ${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/synthetic.hex)

ez2_core_test(test_abm abm_decode)
ez2_core_test(test_chartpair chart_pair)
ez2_core_test(test_bpmline bpm_line)
ez2_core_test(test_ttf ttf_others)
target_compile_definitions(test_ttf PRIVATE EZ2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
ez2_core_test(test_dds dds_bc3)
ez2_core_test(test_hidbridge hid_bridge)

ez2_core_test(test_strscr str_scr_parse)
ez2_core_test(test_strplay str_player)
ez2_core_test(test_strscrwrite str_scr_write)

# THE WRITERS' ACCEPTANCE TEST IS THE READERS' OWN (MODDING.md 2.1): parse
# then write every .str and .scr in the shipped library and require byte
# identity - all of the v148 clips and all of the SCR0 scenes; the 14 clips
# the writer converts to v148 by decision and the headerless scenes are
# listed, not failed. Needs the game, so it skips itself (77) when EZ2_ROOT
# is unset; the tool reads the root from the environment as ez2judge does.
# THE EDITOR'S CORE (EZ2EDIT-ROADMAP.md): documents, the keyframe model and
# the command stack, in C with no ImGui and no window, so ctest can drive
# them headless. The panels (C++, ImGui) link it; nothing else does.
add_library(ez2editcore STATIC tools/ez2edit/core/tween.c tools/ez2edit/core/project.c
                        tools/ez2edit/core/doc_clip.c tools/ez2edit/core/cmd.c
                        tools/ez2edit/core/edit.c tools/ez2edit/core/io.c
                        tools/ez2edit/core/picture.c tools/ez2edit/core/doc_scene.c
                        tools/ez2edit/core/tree.c
                        tools/ez2edit/core/assets.c tools/ez2edit/core/screens.c
                        tools/ez2edit/core/fiber.c tools/ez2edit/core/plates.c
                        tools/ez2edit/core/themes.c)
# SDL for PNGs (SDL_SavePNG, 3.4) and for running ffmpeg on a movie import
target_link_libraries(ez2editcore PUBLIC ez2core SDL3::SDL3 m)
# a dropped PNG / JPEG / video frame is read through ffmpeg when the build has it
if(FFMPEG_FOUND)
  target_link_libraries(ez2editcore PUBLIC ez2media)
  target_compile_definitions(ez2editcore PRIVATE EZ2_HAVE_VIDEO=1)
endif()

# P4: the keyframe model against the engine's player, over the library.
add_executable(test_tween tests/test_tween.c)
target_link_libraries(test_tween PRIVATE ez2editcore)
add_test(NAME tween_model COMMAND test_tween)
set_tests_properties(tween_model PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "PASSED|SKIP"
  FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

# Step 0: which game and theme the editor opens (clipedit.sh's rules, in C).
# Step 2: every edit undoes to the original bytes; Save / Export read back.
add_executable(test_edit tests/test_edit.c)
target_link_libraries(test_edit PRIVATE ez2editcore)
add_test(NAME editor_edits COMMAND test_edit ${CMAKE_CURRENT_BINARY_DIR}/test_edit_scratch)
set_tests_properties(editor_edits PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "PASSED|SKIP"
  FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

# Step 3: a dropped picture made a game texture - depths, fits, PNG in.
add_executable(test_picture tests/test_picture.c)
target_link_libraries(test_picture PRIVATE ez2editcore)
add_test(NAME editor_picture COMMAND test_picture ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(editor_picture PROPERTIES
  PASS_REGULAR_EXPRESSION "PASSED"
  FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

# Step 7b: the fibers the editor runs a game session on
add_executable(test_fiber tests/test_fiber.c)
target_link_libraries(test_fiber PRIVATE ez2editcore)
add_test(NAME editor_fiber COMMAND test_fiber)
set_tests_properties(editor_fiber PROPERTIES
  PASS_REGULAR_EXPRESSION "PASSED"
  FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

add_executable(test_project tests/test_project.c)
target_link_libraries(test_project PRIVATE ez2editcore)
add_test(NAME editor_project COMMAND test_project ${CMAKE_CURRENT_BINARY_DIR}/test_project_home)
set_tests_properties(editor_project PROPERTIES
  PASS_REGULAR_EXPRESSION "PASSED"
  FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")

add_test(NAME str_scr_roundtrip COMMAND ez2roundtrip)
set_tests_properties(str_scr_roundtrip PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "roundtrip: ok"
  FAIL_REGULAR_EXPRESSION "roundtrip: FAIL")

# THE INTERPRETER THAT CAN ACTUALLY RUN THE EDITOR'S TESTS. find_package
# picks the first python3 on the PATH, which here was a ~/.local/bin/
# python3.11 without Pillow - so a test skipped itself on every run while a
# perfectly good /usr/bin/python3 sat beside it (test_plates.py compares
# renders through Pillow). Ask each candidate whether it has Pillow.
find_package(Python3 COMPONENTS Interpreter QUIET)
set(EZ2_EDITOR_PYTHON "")
foreach(cand ${Python3_EXECUTABLE} /usr/bin/python3 /usr/local/bin/python3)
  if(NOT EZ2_EDITOR_PYTHON AND EXISTS ${cand})
    execute_process(COMMAND ${cand} -c "import PIL"
                    RESULT_VARIABLE _pil OUTPUT_QUIET ERROR_QUIET)
    if(_pil EQUAL 0)
      set(EZ2_EDITOR_PYTHON ${cand})
    endif()
  endif()
endforeach()
if(NOT EZ2_EDITOR_PYTHON AND Python3_Interpreter_FOUND)
  set(EZ2_EDITOR_PYTHON ${Python3_EXECUTABLE})   # it will say why it skips
endif()


# What the phones are told, over this machine's own network.
if(TARGET ez2phones AND UNIX AND EZ2_EDITOR_PYTHON)
  add_test(NAME phones
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_phones.py
                   $<TARGET_FILE:ez2phones>)
  set_tests_properties(phones PROPERTIES PASS_REGULAR_EXPRESSION "PASSED" TIMEOUT 120)
endif()

# The card reader's wire, against a reader made of a pseudo-terminal.
if(TARGET ez2reader AND UNIX AND EZ2_EDITOR_PYTHON)
  add_test(NAME card_reader
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_reader.py
                   $<TARGET_FILE:ez2reader>)
  set_tests_properties(card_reader PROPERTIES PASS_REGULAR_EXPRESSION "PASSED")
  # ...and given a newer program: a chip's loader, made up, on the same terms.
  add_test(NAME reader_update
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_readerupdate.py
                   $<TARGET_FILE:ez2reader>)
  set_tests_properties(reader_update PROPERTIES PASS_REGULAR_EXPRESSION "PASSED" TIMEOUT 180)
endif()

# Step 5: the editor's game tree (core/tree.c) - it was held node for node
# against tools/gametree.py until the browser editor was retired (step 9);
# the tree is the user's game, so now it is held to what a tree of the game
# must be, on the real game. Host only (a Linux python driving the tool).
add_executable(test_tree tests/test_tree.c)
target_link_libraries(test_tree PRIVATE ez2editcore)
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME editor_tree
           COMMAND ${EZ2_EXITSTATUS} ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tree.py
                   $<TARGET_FILE:test_tree>
                   ${CMAKE_CURRENT_SOURCE_DIR}/screens ${CMAKE_CURRENT_BINARY_DIR}/test_tree_scratch)
  set_tests_properties(editor_tree PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 300
    ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL")
endif()

# Step 7a: the screen composer's model (core/screens.c) - what it agreed on
# with tools/editor/screens.py before the retirement is golden
# (tests/golden/screens/): roles, the theme copy's writes byte for byte, the
# ez2play command lines; and a real shot's hit boxes when the game is there.
add_executable(test_screens tests/test_screens.c)
target_link_libraries(test_screens PRIVATE ez2editcore)
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME editor_screens
           COMMAND ${EZ2_EXITSTATUS} ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_screens.py
                   $<TARGET_FILE:test_screens> $<TARGET_FILE:ez2play>
                   ${CMAKE_CURRENT_SOURCE_DIR}/screens ${CMAKE_CURRENT_BINARY_DIR}/test_screens_scratch)
  set_tests_properties(editor_screens PROPERTIES
    TIMEOUT 300
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

# Step 8: the text plates (core/plates.c) - golden against what
# tools/editor/text.py agreed on (tests/golden/plates/), and rendered as
# ez2asset plate renders them
add_executable(test_plates tests/test_plates.c)
target_link_libraries(test_plates PRIVATE ez2editcore)
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME editor_plates
           COMMAND ${EZ2_EXITSTATUS} ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_plates.py
                   $<TARGET_FILE:test_plates> $<TARGET_FILE:ez2asset>
                   ${CMAKE_CURRENT_SOURCE_DIR}/text ${CMAKE_CURRENT_BINARY_DIR}/test_plates_scratch)
  set_tests_properties(editor_plates PROPERTIES
    TIMEOUT 300
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

# Step 8: themes as objects (core/themes.c) - golden against what
# tools/editor/themes.py agreed on (tests/golden/themes/), plus the play
# list and rename
add_executable(test_themes tests/test_themes.c)
target_link_libraries(test_themes PRIVATE ez2editcore ez2scene ez2platform_gl ez2core m)
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME editor_themes
           COMMAND ${EZ2_EXITSTATUS} ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_themes.py
                   $<TARGET_FILE:test_themes>
                   ${CMAKE_CURRENT_SOURCE_DIR}/screens ${CMAKE_CURRENT_BINARY_DIR}/test_themes_scratch)
  set_tests_properties(editor_themes PROPERTIES
    TIMEOUT 300
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

# A theme's skips and variants, played (MODDING.md 5.2, SKIN-TREE-ROADMAP.md
# A and B): an oracle script drives a credit through a throwaway theme that
# skips the warning and the mode select and has no difficulty page, then the
# page back, then faithful mode. Needs the game; skips without it.
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME flow_played
           COMMAND ${EZ2_EXITSTATUS} ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_flow.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_flow_scratch)
  set_tests_properties(flow_played PROPERTIES
    TIMEOUT 400
    SKIP_RETURN_CODE 77
    PASS_REGULAR_EXPRESSION "PASSED"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

# A CLOSE, PLAYED: the real program asked once, on each of five screens, must
# end there and then. Needs the game; skips without it.
if(EZ2_EDITOR_PYTHON AND UNIX AND NOT CMAKE_CROSSCOMPILING AND TARGET ez2play)
  add_test(NAME close_played
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_close.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_close_scratch)
  set_tests_properties(close_played PROPERTIES TIMEOUT 200 SKIP_RETURN_CODE 77)
endif()

# THE WRONG-KEY RULE, COINS AND THE TEST MENU, PLAYED: scripted presses
# through the real program, on a chart the test writes. Needs the game.
if(EZ2_EDITOR_PYTHON AND NOT CMAKE_CROSSCOMPILING AND TARGET ez2play)
  add_test(NAME rules_played
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_rules.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_rules_scratch)
  set_tests_properties(rules_played PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
  add_test(NAME failstop_played
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_failstop.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_failstop_scratch)
  set_tests_properties(failstop_played PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
endif()

# A COURSE PLAYED TO ITS END - its results' art, its board - AND THE QUICK
# RESTART. It saves into a tree of links of its own. Needs the game.
if(EZ2_EDITOR_PYTHON AND UNIX AND NOT CMAKE_CROSSCOMPILING AND TARGET ez2play)
  add_test(NAME course_played
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_course.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_course_scratch)
  set_tests_properties(course_played PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
endif()

# TWO PLAYERS, TWO DIFFICULTIES, and both scores kept. Saves into trees of
# links of its own. Needs the game.
if(EZ2_EDITOR_PYTHON AND UNIX AND NOT CMAKE_CROSSCOMPILING AND TARGET ez2play)
  add_test(NAME versus_played
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_versus.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_versus_scratch)
  set_tests_properties(versus_played PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
  # from a stage to the next song select: no held plate
  add_test(NAME stage_lead
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stagelead.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_stagelead_scratch)
  set_tests_properties(stage_lead PROPERTIES TIMEOUT 200 SKIP_RETURN_CODE 77)
  # the test menu's MASTER SOUND page, heard, seen and set
  add_test(NAME master_page
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_masterpage.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_masterpage_scratch)
  set_tests_properties(master_page PROPERTIES TIMEOUT 200 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # a card's speed is the green number, from one tempo to the next
  add_test(NAME card_speed
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cardspeed.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_cardspeed_scratch)
  set_tests_properties(card_speed PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
  # the operator's combos, held in a song: nothing of them is on the card
  add_test(NAME combo_held
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_combo.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_combo_scratch)
  set_tests_properties(combo_held PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
  # the boosts and the last song, from one credit to the next
  add_test(NAME card_kept
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cardkept.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_cardkept_scratch)
  set_tests_properties(card_kept PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # a player's settings from their phone, and a result for it
  add_test(NAME card_phone
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cardphone.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_cardphone_scratch)
  set_tests_properties(card_phone PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # signing in from a phone with no reader: START, or the code on the screen
  add_test(NAME phone_in
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_phonein.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_phonein_scratch)
  set_tests_properties(phone_in PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # no lamp stays lit while the next screen loads
  add_test(NAME lamps_dark
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lampsdark.py $<TARGET_FILE:ez2play>)
  set_tests_properties(lamps_dark PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
  # the lane covers: one a player, from their reader, live, and in the green number
  add_test(NAME lane_cover
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_lanecover.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_lanecover_scratch)
  set_tests_properties(lane_cover PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
  # a song plays itself between two rounds of the title
  add_test(NAME demo_song
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_demosong.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_demosong_scratch)
  set_tests_properties(demo_song PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # a card's rank, over a song played, rated anew and changed; alone, as its keys are
  # pressed by the frame and the song goes by the sound's clock
  add_test(NAME card_rank
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_rank.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_rank_scratch)
  set_tests_properties(card_rank PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # the search on the reader's page, and its songs in the player's tab
  add_test(NAME reader_search
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_readersearch.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_readersearch_scratch)
  set_tests_properties(reader_search PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 PROCESSORS 3)   # three games at once, as fast as they go
  # the song select's short strip: a player's own tab, and no levels or letters
  add_test(NAME song_tabs
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_songtabs.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_songtabs_scratch)
  # alone: a card left at the title is signed out after a minute, and beside the rules'
  # eighteen games this one's title takes longer
  set_tests_properties(song_tabs PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77 RUN_SERIAL ON)
  # a card's name is the name: nobody with one is asked
  add_test(NAME card_name
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cardname.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_cardname_scratch)
  set_tests_properties(card_name PROPERTIES TIMEOUT 400 SKIP_RETURN_CODE 77)
  # one set of players for both readers
  add_test(NAME card_shared
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cardshared.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_cardshared_scratch)
  set_tests_properties(card_shared PROPERTIES TIMEOUT 200 SKIP_RETURN_CODE 77)
  # the samples read, and the speed eased, behind the READY count
  add_test(NAME ready_count
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ready.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_ready_scratch)
  set_tests_properties(ready_count PROPERTIES TIMEOUT 200 SKIP_RETURN_CODE 77)
endif()

# THE UPDATER, from a server of the test's own: installed and started, put
# back, and refused with the folder as it was. No network; needs the game.
if(EZ2_EDITOR_PYTHON AND UNIX AND NOT CMAKE_CROSSCOMPILING AND TARGET ez2play)
  add_test(NAME updater
           COMMAND ${EZ2_EDITOR_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_updater.py
                   $<TARGET_FILE:ez2play> ${CMAKE_CURRENT_BINARY_DIR}/test_updater_scratch)
  set_tests_properties(updater PROPERTIES TIMEOUT 300 SKIP_RETURN_CODE 77)
endif()

# THE JSON EDIT FORM'S ACCEPTANCE TEST IS THE SAME SWEEP WITH THE TEXT FORM IN
# THE MIDDLE (ez2/clipjson.h): parse -> to-json -> from-json -> encode, and
# the bytes must still be the file's. What it proves beyond the binary
# round-trip is that every float in the library survives its decimal spelling
# and that every non-finite one survives its string form. Same skip rule.
ez2_core_test(test_clipjson clip_json)
add_test(NAME str_scr_json_roundtrip COMMAND ez2roundtrip --json)
set_tests_properties(str_scr_json_roundtrip PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1"
  PASS_REGULAR_EXPRESSION "roundtrip: ok"
  FAIL_REGULAR_EXPRESSION "roundtrip: FAIL")

ez2_core_test(test_chart chart_parse)

ez2_core_test(test_audio audio_parse)

ez2_core_test(test_score score_judge)

# The differential oracle: the ORIGINAL's own scoring code, compiled with the
# decomp's VC7.1 toolchain and run against the port's. Skips itself (77) when
# that toolchain is absent, so it is safe everywhere.
add_test(NAME score_oracle
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tools/oracle/score/run.sh)
set_tests_properties(score_oracle PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)

# The trace replay tool's self-test: synthesizes a trace from the port's own
# model, replays it (must agree), perturbs it (must diverge at the right event
# with the right caller attribution). Needs no game data and no capture.
add_test(NAME trace_selftest
         COMMAND ez2trace --selftest ${CMAKE_CURRENT_BINARY_DIR}/selftest.trace)

# THE CHART CONVERTER'S TICK GRID. bmson2ez writes the .ez the port then reads,
# and its fixed 192-a-measure grid put 81% of `The Least 100 sec`'s notes more
# than 100 ms from where its source puts them - a soflan chart spends its
# length at the low BPM, where a tick is 89 ms rather than 5. `--selftest`
# builds that shape in memory, so it needs no game data and no bmson: it fails
# if the chosen grid misses, if two tempo records land on one tick (qsort in
# ez2_tempo_build cannot break that tie), and - the half that makes it a check
# rather than a formality - if the OLD fixed grid looks fine on it.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME bmson_grid
           COMMAND ${Python3_EXECUTABLE}
                   ${CMAKE_CURRENT_SOURCE_DIR}/tools/bmson2ez.py --selftest)
endif()

# And the real thing, once a capture exists: replay it against the port.
# Point EZ2_TRACE at a captured file; skips (77) while none is present.
add_test(NAME oracle_trace COMMAND ez2trace)
set_tests_properties(oracle_trace PROPERTIES
  SKIP_RETURN_CODE 77
  ENVIRONMENT "EZ2_SKIP_IF_ABSENT=1")

ez2_core_test(test_ranking ranking)
ez2_core_test(test_savefile save_files)

ez2_core_test(test_font font)

ez2_core_test(test_keyconf keyconf)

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
  add_executable(test_movie tests/test_movie.c)
  target_link_libraries(test_movie PRIVATE ez2media ez2core)
  add_test(NAME movie COMMAND test_movie)
  add_executable(test_videoplay tests/test_videoplay.c)
  target_link_libraries(test_videoplay PRIVATE ez2media ez2core)
  add_test(NAME videoplay COMMAND test_videoplay)
  set_tests_properties(movie PROPERTIES SKIP_RETURN_CODE 77)
  target_compile_definitions(test_video PRIVATE EZ2_HAVE_VIDEO=1)
  add_test(NAME video_decode COMMAND test_video)
  set_tests_properties(video_decode PROPERTIES
    SKIP_RETURN_CODE 77
    PASS_REGULAR_EXPRESSION "PASSED|SKIP"
    FAIL_REGULAR_EXPRESSION "FAILED|FAIL:")
endif()

ez2_core_test(test_vfs vfs_resolve)
ez2_core_test(test_theme theme_overlay)
ez2_core_test(test_screenspec screen_manifest)
ez2_core_test(test_flowspec flow_file)

ez2_core_test(test_session session_flow)

ez2_core_test(test_credit credit_counter)

ez2_core_test(test_noteorder note_order)

ez2_core_test(test_selectwheel select_wheel)

ez2_core_test(test_selectopts select_opts)

ez2_core_test(test_selecttabs select_tabs)

ez2_core_test(test_songsearch song_search)

ez2_core_test(test_cardprofile card_profile)
ez2_core_test(test_totp phone_code)
ez2_core_test(test_skill skill)
ez2_core_test(test_rankgrade rank_grades)

ez2_core_test(test_scroll note_scroll)

ez2_core_test(test_testmenu test_menu)

ez2_core_test(test_speed speed_steps)

ez2_core_test(test_optword option_words)

ez2_core_test(test_stageini stage_courses)

ez2_core_test(test_songdb song_table)

ez2_core_test(test_usersongs user_songs)
ez2_core_test(test_usercats user_categories)
# An added song's sounds in one file, and the tool that makes it.
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/soundpack-test)
add_executable(test_soundpack tests/test_soundpack.c)
target_link_libraries(test_soundpack PRIVATE ez2core)
add_test(NAME sound_pack COMMAND test_soundpack ${CMAKE_CURRENT_BINARY_DIR}/soundpack-test)
if(FFMPEG_FOUND)
  target_link_libraries(test_soundpack PRIVATE ez2media)
  target_compile_definitions(test_soundpack PRIVATE EZ2_HAVE_VIDEO=1)
  add_test(NAME pack_sounds
           COMMAND ${EZ2_EXITSTATUS} python3 -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_packsounds.py
                   $<TARGET_FILE:test_soundpack> ${CMAKE_CURRENT_BINARY_DIR}/soundpack-test)
  set_tests_properties(pack_sounds PROPERTIES SKIP_RETURN_CODE 77)
endif()

add_executable(test_textspec tests/test_textspec.c)
target_link_libraries(test_textspec PRIVATE ez2core)
target_compile_definitions(test_textspec PRIVATE EZ2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME text_spec COMMAND test_textspec)

ez2_core_test(test_bmson bmson_import)
ez2_core_test(test_picbga picture_bga)

ez2_core_test(test_mix mix_units)
# The effector's bass/treble boosts - 2EZConfig's shelves and its mapping
# at this game's mixer levels, flat as a true bypass, and the glide.
ez2_core_test(test_tone tone_shelves)
ez2_core_test(test_loudness loudness_meter)
ez2_core_test(test_update update)
ez2_core_test(test_loudscan loudness_sweep)
ez2_core_test(test_mbcomp multiband_compressor)
ez2_core_test(test_master master_chain)
ez2_core_test(test_framestats frame_stats)
ez2_core_test(test_ezlate late_present)
target_link_libraries(test_ezlate PRIVATE SDL3::SDL3)
ez2_core_test(test_benchreport bench_report)
ez2_core_test(test_kezvoice keysound_voices)

ez2_core_test(test_gds gds_slots)

ez2_core_test(test_pvi pvi_skin)

# The Wide switch and the anchor rule. No renderer: it links ez2core only and
# includes platform.h purely to check the two anchor enums still agree.
ez2_core_test(test_layout layout_anchors)

# The port's own settings file - defaults, round trip, and what a hand-edited
# or partial file does.
ez2_core_test(test_portcfg port_settings)

# Where the port's own settings live. The four hand-rolled copies of this
# resolver all returned "nowhere" on Windows, so nothing saved or loaded; this
# pins every branch by moving the environment out from under it.
ez2_core_test(test_cfgdir config_dir)

# Which sound cards a machine has, out of /proc/asound - the list the AUDIO
# DEVICE row offers. Canned text, so it runs on a build box with no sound.
ez2_core_test(test_audiodev audio_devices)

# The binding grammar - a key, a pad button, a hat direction, a turntable -
# and the file it lives in. Text only: no SDL, no window, nothing plugged in.
ez2_core_test(test_bindspec bindings)

# The cabinet's lamps: the model transcribed from the matched functions, the
# binding file, and the HID output-report parser that makes an output index
# mean what it means in 2EZConfig. No device is touched, so it runs anywhere.
ez2_core_test(test_lamps lamps)

# THE PLUGIN PROTOCOL'S WIRE TEXT. Escaping is the whole risk: one unescaped
# quote in a player name does not corrupt a field, it ends the line early and
# every parser downstream rejects the record.
ez2_core_test(test_pluginmsg plugin_messages)

# PER-PLAYER OPTIONS, and the equality rule the play loop branches on: when
# the two sides match it takes the single-skin path that predates any of this,
# which is what keeps one-player runs bit-identical.
ez2_core_test(test_playeropts player_options)

ez2_core_test(test_rng rng_msvc)

ez2_core_test(test_mode mode_lanes)

add_executable(test_oracle tests/test_oracle.c)
target_link_libraries(test_oracle PRIVATE ez2core)

# The oracle test needs the game, which is not in this repository. It skips
# itself when EZ2_INI is unset or the files are missing.
add_test(NAME oracle_ini COMMAND test_oracle)
set_tests_properties(oracle_ini PROPERTIES
  SKIP_RETURN_CODE 77
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
)

# The other half of exitstatus.sh, for every test that is judged by its text.
get_property(_tests DIRECTORY PROPERTY TESTS)
foreach(_t IN LISTS _tests)
  get_test_property(${_t} PASS_REGULAR_EXPRESSION _pass)
  if(_pass)
    set_property(TEST ${_t} APPEND PROPERTY FAIL_REGULAR_EXPRESSION "EXIT STATUS [0-9]")
  endif()
endforeach()

# Last, so every executable it stages is already defined.
ez2_dropin_target()
