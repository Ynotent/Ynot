cmake_minimum_required(VERSION 3.22)
# Oldest macOS the Mac app supports. Must be set before project(); without it the app
# requires the macOS version of the machine that built it (CI: macOS 15), and Macs on
# older systems refuse to open it. iOS builds pass their own target on the command line.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
endif()
project(Ynot VERSION 0.22.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(YNOT_BUILD_TESTS "Build shared-core unit tests" ON)
option(YNOT_BUILD_CLI "Build the ynot command-line tool" ON)
option(YNOT_BUILD_APP "Build the JUCE application (fetches JUCE unless YNOT_JUCE_DIR is set)" OFF)
set(YNOT_JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout (optional)")
set(YNOT_ASIO_SDK_DIR "" CACHE PATH "Path to Steinberg's ASIO SDK (Windows, optional)")

# ---------------------------------------------------------------- shared core
# Pure C++20, no OS audio/UI dependencies. Linked by every platform shell:
#   macOS / iOS  -> static library inside the Xcode targets
#   Windows      -> static library inside the desktop app
#   Android      -> built by the NDK, exposed to Kotlin via JNI
add_library(ynot_core STATIC
    core/src/json.cpp
    core/src/platform.cpp
    core/src/model.cpp
    core/src/media.cpp
    core/src/project_format.cpp
    core/src/engine.cpp
    core/src/compatibility.cpp
    core/src/collab.cpp
    core/src/audio_device.cpp
    core/src/ui_layout.cpp
    core/src/account.cpp
    core/src/demo.cpp
    core/src/recorder.cpp
    core/src/edit.cpp
    core/src/midi_recorder.cpp
    core/src/quantize.cpp
    core/src/stretch.cpp
    core/src/sampler.cpp
    core/src/analysis.cpp
    core/src/clearance.cpp
    core/src/effects.cpp
    core/src/loudness.cpp
    core/src/notes.cpp
    core/src/regions.cpp
    core/src/library_folder.cpp
    core/src/visualizer.cpp
    core/src/video_look.cpp
    core/src/video_edit.cpp
    core/src/lyrics_align.cpp
    core/src/project_tools.cpp
    core/src/factory.cpp
    core/src/plugin_params.cpp
    core/src/song_templates.cpp
    core/src/mood_light.cpp
    core/src/preamp.cpp
    core/src/loop_library.cpp
    core/src/markers.cpp
    core/src/score.cpp
    core/src/master_suite.cpp
    core/src/visual_scenes.cpp
    core/src/mixassist.cpp
    core/src/inspire.cpp
    core/src/reference_kit.cpp
    core/src/ai_music.cpp
    core/src/packs.cpp
    core/src/drums.cpp
    core/src/pitch_correct.cpp
)
target_include_directories(ynot_core PUBLIC core/include)
if(MSVC)
    target_compile_options(ynot_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(ynot_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Mobile cross-compiles only need the library.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR ANDROID)
    set(YNOT_BUILD_TESTS OFF)
    set(YNOT_BUILD_CLI OFF)
endif()

if(YNOT_BUILD_APP)
    if(YNOT_JUCE_DIR)
        add_subdirectory(${YNOT_JUCE_DIR} ${CMAKE_BINARY_DIR}/juce EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.4
            GIT_SHALLOW TRUE
            # Intel-only Audio Units on Apple silicon: load them out of process (Rosetta).
            PATCH_COMMAND ${CMAKE_COMMAND} -DPATCH=${CMAKE_SOURCE_DIR}/cmake/patches/juce-au-out-of-process.patch
                          -P ${CMAKE_SOURCE_DIR}/cmake/apply_patch.cmake)
        FetchContent_MakeAvailable(juce)
    endif()
endif()

if(YNOT_BUILD_CLI)
    add_executable(ynot tools/ynot-cli/main.cpp)
    target_link_libraries(ynot PRIVATE ynot_core)
endif()

if(YNOT_BUILD_TESTS)
    enable_testing()
    add_executable(ynot_core_tests
        core/tests/test_main.cpp
        core/tests/test_json.cpp
        core/tests/test_project_format.cpp
        core/tests/test_engine.cpp
        core/tests/test_compatibility.cpp
        core/tests/test_collab.cpp
        core/tests/test_platform.cpp
        core/tests/test_recorder.cpp
        core/tests/test_edit.cpp
        core/tests/test_midi.cpp
        core/tests/test_quantize.cpp
        core/tests/test_stretch.cpp
        core/tests/test_sampler.cpp
        core/tests/test_analysis.cpp
        core/tests/test_clearance.cpp
        core/tests/test_buses.cpp
        core/tests/test_resample.cpp
        core/tests/test_dynamics.cpp
        core/tests/test_mixassist.cpp
        core/tests/test_quality.cpp
        core/tests/test_notes.cpp
        core/tests/test_regions.cpp
        core/tests/test_library_folder.cpp
        core/tests/test_visualizer.cpp
        core/tests/test_video_edit.cpp
        core/tests/test_lyrics_align.cpp
        core/tests/test_project_tools.cpp
        core/tests/test_factory.cpp
        core/tests/test_plugin_params.cpp
        core/tests/test_song_templates.cpp
        core/tests/test_mood_light.cpp
        core/tests/test_preamp.cpp
        core/tests/test_loop_library.cpp
        core/tests/test_markers.cpp
        core/tests/test_score.cpp
        core/tests/test_master_suite.cpp
        core/tests/test_visual_scenes.cpp
        core/tests/test_inspire.cpp
        core/tests/test_reference_kit.cpp
        core/tests/test_ai_music.cpp
        core/tests/test_nudge.cpp
        core/tests/test_packs.cpp
        core/tests/test_tempo.cpp
        core/tests/test_loop.cpp
        core/tests/test_mixer.cpp
        core/tests/test_drums.cpp
        core/tests/test_tune.cpp
        core/tests/test_midi_controls.cpp
    )
    target_link_libraries(ynot_core_tests PRIVATE ynot_core)
    add_test(NAME ynot_core_tests COMMAND ynot_core_tests)
endif()

if(YNOT_BUILD_APP)
    add_subdirectory(app)
endif()
