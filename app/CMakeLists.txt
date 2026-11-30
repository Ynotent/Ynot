# Ynot app: one JUCE application for macOS, Windows, iOS (and Linux as a dev host).
# Android (M5) compiles these same sources from a Gradle/NDK project, because
# JUCE's CMake API does not target Android.

juce_add_binary_data(ynot_app_assets
    HEADER_NAME BinaryData.h
    NAMESPACE BinaryData
    SOURCES ${CMAKE_SOURCE_DIR}/design/tokens.json)

set(YNOT_APP_SOURCES
    src/JuceAudioDevice.cpp
    src/JucePluginHost.cpp
    src/Session.cpp
    src/MidiControl.cpp
    src/SamplerView.cpp
    src/AiPanel.cpp
    src/CreatorPanels.cpp
    src/MixAssistantPanel.cpp
    src/CollabSession.cpp
    src/CollabPanel.cpp
    src/HelpPanel.cpp
    src/TutorialPanel.cpp
    src/PianoRollView.cpp
    src/PluginSelector.cpp
    src/SunoFolder.cpp
    src/VideoWriter.cpp
    src/VideoRenderer.cpp
    src/VideoMaker.cpp
    src/VideoEditor.cpp
    src/MovieReader.cpp
    src/ProjectEditors.cpp
    src/LyricsRecognizer.cpp
    src/MidiClock.cpp
    src/MainComponent.cpp
    src/ArrangeView.cpp
    src/MixerView.cpp
    src/PluginWindow.cpp
    src/NewSongPanel.cpp
    src/MoodLight.cpp
    src/SceneVisualizer.cpp
    src/VisualizerStudio.cpp
    src/PluginManager.cpp
    src/PreampPanel.cpp
    src/LoopBrowser.cpp
    src/PlayControls.cpp
    src/AiStudio.cpp
    src/AiEngine.cpp
    src/MasterSuitePanel.cpp
    src/ScoreView.cpp
    src/MidiFileIO.cpp
    src/StepSequencerView.cpp
    src/TunePanel.cpp
    src/InspectorView.cpp
    src/PluginSandbox.cpp
    src/AudioImporter.cpp
    src/AudioExporter.cpp
    src/ExportPanel.cpp
    src/AudioIOPanel.cpp)

# Free Apple IDs need a bundle id nobody else uses to put the app on an iPhone/iPad
# (tools/install-ios.sh passes one made from your team id).
set(YNOT_BUNDLE_ID "${YNOT_BUNDLE_ID}" CACHE STRING "App bundle identifier")

juce_add_gui_app(YnotApp
    PRODUCT_NAME "Ynot"
    COMPANY_NAME "Ynot"
    BUNDLE_ID "com.ynot.app"
    VERSION ${PROJECT_VERSION}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Ynot records audio from your microphone or audio interface."
    BACKGROUND_AUDIO_ENABLED TRUE
    IPHONE_SCREEN_ORIENTATIONS UIInterfaceOrientationPortrait UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    DOCUMENT_EXTENSIONS ynot ynotsong
    # A .ynot song is a package on the Mac: one item in Finder (like a pro DAW's project), with its
    # recordings, autosave and video inside.
    PLIST_TO_MERGE [[<plist><dict>
      <key>UTExportedTypeDeclarations</key><array><dict>
        <key>UTTypeIdentifier</key><string>com.ynot.song</string>
        <key>UTTypeDescription</key><string>Ynot Song</string>
        <key>UTTypeConformsTo</key><array><string>com.apple.package</string><string>public.composite-content</string></array>
        <key>UTTypeTagSpecification</key><dict><key>public.filename-extension</key><array><string>ynot</string></array></dict>
      </dict></array>
      <key>CFBundleDocumentTypes</key><array>
        <dict><key>CFBundleTypeName</key><string>Ynot Song</string><key>CFBundleTypeRole</key><string>Editor</string>
          <key>LSItemContentTypes</key><array><string>com.ynot.song</string></array>
          <key>LSTypeIsPackage</key><true/><key>LSHandlerRank</key><string>Owner</string></dict>
        <dict><key>CFBundleTypeName</key><string>Ynot Shared Song</string><key>CFBundleTypeRole</key><string>Editor</string>
          <key>CFBundleTypeExtensions</key><array><string>ynotsong</string></array></dict>
      </array>
    </dict></plist>]]
    # Original Ynot icon (design/icon): JUCE makes the .icns / .ico / iOS sizes from it.
    ICON_BIG "${CMAKE_SOURCE_DIR}/design/icon/ynot-icon-1024.png"
    ICON_SMALL "${CMAKE_SOURCE_DIR}/design/icon/ynot-icon-256.png")

target_sources(YnotApp PRIVATE src/Main.cpp ${YNOT_APP_SOURCES})
if(WIN32)
    # Media Foundation: WMV/WMA/MP4/M4A/AAC import (audio from video containers too).
    target_sources(YnotApp PRIVATE src/MediaFoundationDecoder.cpp src/VideoWriterWindows.cpp src/MovieReaderWindows.cpp)
    target_link_libraries(YnotApp PRIVATE mf mfplat mfreadwrite mfuuid ole32)
endif()
if(APPLE)
    target_sources(YnotApp PRIVATE src/AppleAacEncoder.cpp src/VideoWriterApple.mm src/MovieReaderApple.mm)  # M4A + MP4
    set_source_files_properties(src/VideoWriterApple.mm src/MovieReaderApple.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(YnotApp PRIVATE "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo")
endif()

# Speech recognition for caption timing: whisper.cpp (MIT), built in, on desktop. Apple
# silicon runs it on the GPU (Metal). The model file downloads on first use.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT ANDROID)
    option(YNOT_WITH_WHISPER "Build in whisper.cpp for automatic caption timing" ON)
else()
    set(YNOT_WITH_WHISPER OFF)
endif()
if(YNOT_WITH_WHISPER)
    include(FetchContent)
    set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
    set(WHISPER_SDL2 OFF CACHE BOOL "" FORCE)
    set(WHISPER_CURL OFF CACHE BOOL "" FORCE)
    set(GGML_NATIVE OFF CACHE BOOL "" FORCE)          # portable builds (runs on any Mac/PC)
    set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
    set(GGML_METAL_EMBED_LIBRARY ON CACHE BOOL "" FORCE)
    set(GGML_BLAS OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(whisper
        GIT_REPOSITORY https://github.com/ggml-org/whisper.cpp.git
        GIT_TAG v1.9.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(whisper)
    target_link_libraries(YnotApp PRIVATE whisper)
    target_compile_definitions(YnotApp PRIVATE YNOT_WITH_WHISPER=1)
endif()

set(YNOT_JUCE_DEFS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:YnotApp,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:YnotApp,JUCE_VERSION>"
    # VST3 hosting is desktop-only (see JucePluginHost.cpp); AU covers AUv2 on macOS and AUv3 on iOS.
    $<IF:$<STREQUAL:${CMAKE_SYSTEM_NAME},iOS>,JUCE_PLUGINHOST_VST3=0,JUCE_PLUGINHOST_VST3=1>
    JUCE_PLUGINHOST_AU=1
    JUCE_USE_ANDROID_OBOE=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    # Audio import: MP3 everywhere; Windows Media (WMA/WMV, plus MP4/AAC) on Windows.
    # Core Audio (M4A/AAC/MP4) is on by default on Apple platforms.
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_WINDOWS_MEDIA_FORMAT=1)

if(YNOT_ASIO_SDK_DIR)
    list(APPEND YNOT_JUCE_DEFS JUCE_ASIO=1)
    set(YNOT_ASIO_INCLUDE "${YNOT_ASIO_SDK_DIR}/common")
endif()

set(YNOT_JUCE_MODULES
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_audio_devices
    juce::juce_gui_extra)

target_compile_definitions(YnotApp PRIVATE ${YNOT_JUCE_DEFS})
target_include_directories(YnotApp PRIVATE ${YNOT_ASIO_INCLUDE})
target_link_libraries(YnotApp PRIVATE
    ynot_core ynot_app_assets ${YNOT_JUCE_MODULES}
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

if(YNOT_BUILD_TESTS AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_console_app(YnotAppTests PRODUCT_NAME "YnotAppTests")
    target_sources(YnotAppTests PRIVATE tests/AppTests.cpp src/JucePluginHost.cpp src/JuceAudioDevice.cpp src/PluginSandbox.cpp src/AudioImporter.cpp)
    if(WIN32)
        target_sources(YnotAppTests PRIVATE src/MediaFoundationDecoder.cpp)
        target_link_libraries(YnotAppTests PRIVATE mf mfplat mfreadwrite mfuuid ole32)
    endif()
    target_compile_definitions(YnotAppTests PRIVATE ${YNOT_JUCE_DEFS}
        YNOT_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    # Same JUCE modules as the app: plugin hosting on macOS needs frameworks (e.g. CoreAudioKit
    # for AU generic views) that only the full module set pulls in.
    target_link_libraries(YnotAppTests PRIVATE
        ynot_core ${YNOT_JUCE_MODULES} juce::juce_recommended_config_flags)
    if(APPLE)
        target_link_libraries(YnotAppTests PRIVATE "-framework CoreAudioKit")
    endif()
    add_test(NAME ynot_app_tests COMMAND YnotAppTests)
endif()
