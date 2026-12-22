cmake_minimum_required(VERSION 3.22)
project(CanopyKeys VERSION 1.5.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
if(APPLE)   # elsewhere this would confuse the speech library about the processor and make it slow
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build a universal Mac binary")
endif()

# JUCE: use a local checkout if present (./JUCE), otherwise fetch it.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# ASIO on Windows (lowest latency). Steinberg's SDK can't be redistributed, so the Windows build
# script downloads it into ./ASIOSDK; if it's there we turn ASIO on.
set(CANOPY_ASIO OFF)
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ASIOSDK/common/iasiodrv.h")
    set(CANOPY_ASIO ON)
    message(STATUS "ASIO SDK found - ASIO support enabled")
    # Newer SDKs declare ASIOInt32 as a 32-bit int; JUCE 8.0.4 passes long, which is also 32 bits on
    # Windows but a different C++ type. Same size, so make the SDK's name mean long.
    file(GLOB CANOPY_ASIO_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/ASIOSDK/common/*.h")
    foreach(h ${CANOPY_ASIO_HEADERS})
        file(READ "${h}" CANOPY_ASIO_TEXT)
        string(REGEX REPLACE "typedef[ \t]+[A-Za-z_0-9: \t]+[ \t]ASIOInt32[ \t]*;" "typedef long ASIOInt32;" CANOPY_ASIO_FIXED "${CANOPY_ASIO_TEXT}")
        string(REGEX REPLACE "using[ \t]+ASIOInt32[ \t]*=[^;]*;" "using ASIOInt32 = long;" CANOPY_ASIO_FIXED "${CANOPY_ASIO_FIXED}")
        string(REGEX REPLACE "#define[ \t]+ASIOInt32[ \t]+[A-Za-z_0-9]+" "#define ASIOInt32 long" CANOPY_ASIO_FIXED "${CANOPY_ASIO_FIXED}")
        if(NOT CANOPY_ASIO_FIXED STREQUAL CANOPY_ASIO_TEXT)
            file(WRITE "${h}" "${CANOPY_ASIO_FIXED}")
            message(STATUS "ASIO SDK: ASIOInt32 set to long in ${h}")
        endif()
    endforeach()
endif()

# On macOS the AU/VST3 are copied straight into ~/Library/Audio/Plug-Ins. On Windows copying into
# Program Files needs admin rights, so the build script does that step instead.
if(APPLE)
    set(CANOPY_COPY_AFTER_BUILD TRUE)
else()
    set(CANOPY_COPY_AFTER_BUILD FALSE)
endif()

if(APPLE)
    set(CANOPY_FORMATS AU VST3 Standalone)
else()
    set(CANOPY_FORMATS VST3 Standalone)
endif()

juce_add_plugin(CanopyKeys
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/docs/icon/icon-1024.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/docs/icon/icon-256.png"
    COMPANY_NAME "Tagbor Audio"
    BUNDLE_ID "com.tagboraudio.canopykeys"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    PLIST_TO_MERGE "<plist><dict><key>NSCameraUseContinuityCameraDeviceType</key><true/></dict></plist>"
    CAMERA_PERMISSION_ENABLED TRUE
    CAMERA_PERMISSION_TEXT "Canopy Keys shows your face and hands in the tutorial videos you record. Videos stay on this computer."
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Canopy Keys records your singing next to the keys, and writes down the words. The recording stays on this computer."
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${CANOPY_COPY_AFTER_BUILD}
    PLUGIN_MANUFACTURER_CODE Tgbr
    PLUGIN_CODE Ckys
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Sampler
    FORMATS ${CANOPY_FORMATS}
    PRODUCT_NAME "Canopy Keys")

juce_generate_juce_header(CanopyKeys)

set(CANOPY_ENGINE_SOURCES
    Source/Engine/SoundFont.cpp
    Source/Engine/Sf3Decompress.cpp
    Source/Engine/stb_vorbis.c
    Source/Engine/SampleStore.cpp
    Source/Engine/RenderPool.cpp
    Source/Engine/LayerRack.cpp)
# Chord names, recording and printable chord sheets (needs JUCE, except Chords.cpp).
set(CANOPY_MUSIC_SOURCES
    Source/Music/Chords.cpp
    Source/Music/Song.cpp
    Source/Music/Recorder.cpp
    Source/Music/Lyrics.cpp
    Source/Music/AppSettings.cpp
    Source/Music/MicRecorder.cpp
    Source/Music/Transcriber.cpp
    Source/Music/Updater.cpp
    Source/Studio/Studio.cpp
    Source/Studio/Video_none.cpp)
if(APPLE)
    set(CMAKE_OBJCXX_STANDARD 17)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    enable_language(OBJC)      # whisper.cpp's Metal files are plain Objective-C
    enable_language(OBJCXX)
    list(APPEND CANOPY_MUSIC_SOURCES Source/Studio/Video_mac.mm)
elseif(WIN32)
    list(APPEND CANOPY_MUSIC_SOURCES Source/Studio/Video_windows.cpp)
endif()

# Lyrics from singing: whisper.cpp, on the processor (no GPU or network needed once the model is there).
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
foreach(off GGML_NATIVE GGML_OPENMP GGML_METAL GGML_BLAS GGML_CCACHE WHISPER_BUILD_TESTS WHISPER_BUILD_EXAMPLES WHISPER_BUILD_SERVER GGML_ALL_WARNINGS)
    set(${off} OFF CACHE BOOL "" FORCE)
endforeach()
# On a Mac the graphics chip (Apple Silicon) and Accelerate do the heavy lifting, leaving the cores to the instrument.
if(APPLE)
    set(GGML_METAL ON CACHE BOOL "" FORCE)
    set(GGML_METAL_EMBED_LIBRARY ON CACHE BOOL "" FORCE)
    set(GGML_BLAS ON CACHE BOOL "" FORCE)
endif()
include(FetchContent)
FetchContent_Declare(whisper GIT_REPOSITORY https://github.com/ggml-org/whisper.cpp.git GIT_TAG v1.9.6 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(whisper)
set(CANOPY_LIBS juce::juce_audio_utils juce::juce_dsp juce::juce_cryptography whisper)
if(APPLE)
    list(APPEND CANOPY_LIBS "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo")
elseif(WIN32)
    list(APPEND CANOPY_LIBS mfplat mfreadwrite mfuuid mf ole32 delayimp)
    add_link_options(/DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll /DELAYLOAD:mf.dll)
endif()
# stb_vorbis (public domain Ogg Vorbis decoder, for .sf3): third-party C, built without warnings.
if(MSVC)
    set_source_files_properties(Source/Engine/stb_vorbis.c PROPERTIES COMPILE_OPTIONS "/W0" COMPILE_DEFINITIONS "STB_VORBIS_NO_PUSHDATA_API")
else()
    set_source_files_properties(Source/Engine/stb_vorbis.c PROPERTIES COMPILE_OPTIONS "-w" COMPILE_DEFINITIONS "STB_VORBIS_NO_PUSHDATA_API")
endif()
find_package(Threads REQUIRED)

target_sources(CanopyKeys PRIVATE
    ${CANOPY_ENGINE_SOURCES}
    ${CANOPY_MUSIC_SOURCES}
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

set(CANOPY_DEFS
    CANOPY_WHISPER=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
if(CANOPY_ASIO)
    list(APPEND CANOPY_DEFS JUCE_ASIO=1)
    target_include_directories(CanopyKeys PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ASIOSDK/common")
endif()
if(WIN32)
    list(APPEND CANOPY_DEFS JUCE_WASAPI=1 JUCE_DIRECTSOUND=1)
endif()
# Linux is only used for headless compile checks of this project; keep its dependency list minimal.
if(UNIX AND NOT APPLE)
    list(APPEND CANOPY_DEFS JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XSHM=0 JUCE_USE_XCURSOR=0 JUCE_ALSA=0 JUCE_JACK=0 JUCE_USE_FREETYPE=1)
endif()

target_compile_definitions(CanopyKeys PUBLIC ${CANOPY_DEFS})

target_link_libraries(CanopyKeys
    PRIVATE
        Threads::Threads
        ${CANOPY_LIBS}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Headless engine test (no JUCE): loads an .sf2, plays through the rack, checks the output.
add_executable(canopy_engine_test Source/Engine/EngineTest.cpp ${CANOPY_ENGINE_SOURCES})
target_link_libraries(canopy_engine_test PRIVATE Threads::Threads)
set_target_properties(canopy_engine_test PROPERTIES EXCLUDE_FROM_ALL TRUE)
# Disk-streaming test: identity vs RAM engine, zero misses under real-time pacing, memory budget, multi-core.
add_executable(canopy_stream_test Source/Engine/StreamTest.cpp ${CANOPY_ENGINE_SOURCES})
target_link_libraries(canopy_stream_test PRIVATE Threads::Threads)
set_target_properties(canopy_stream_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# .sf3 test: decoded samples vs the original .sf2, playback match, cache reuse, concurrency, damaged files.
add_executable(canopy_sf3_test Source/Engine/Sf3Test.cpp ${CANOPY_ENGINE_SOURCES})
target_link_libraries(canopy_sf3_test PRIVATE Threads::Threads)
set_target_properties(canopy_sf3_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Chord names, tracking, timelines and key detection (no JUCE).
add_executable(canopy_chord_test Source/Music/ChordTest.cpp Source/Music/Chords.cpp Source/Music/Lyrics.cpp)
set_target_properties(canopy_chord_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Headless processor test: exercises the plugin logic (loading, setlist, MIDI learn, state) without a host.
juce_add_console_app(canopy_test PRODUCT_NAME "canopy_test")
target_sources(canopy_test PRIVATE Source/TestHarness.cpp ${CANOPY_ENGINE_SOURCES} ${CANOPY_MUSIC_SOURCES} Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(canopy_test PRIVATE ${CANOPY_DEFS} JUCE_MODAL_LOOPS_PERMITTED=1 "JucePlugin_Name=\"Canopy Keys\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
target_link_libraries(canopy_test PRIVATE ${CANOPY_LIBS} juce::juce_recommended_config_flags)
juce_generate_juce_header(canopy_test)
set_target_properties(canopy_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Developer tool: opens the editor with a SoundFont loaded, for screenshots without a host.
juce_add_gui_app(canopy_ui_preview PRODUCT_NAME "canopy_ui_preview")
target_sources(canopy_ui_preview PRIVATE Source/UiPreview.cpp ${CANOPY_ENGINE_SOURCES} ${CANOPY_MUSIC_SOURCES} Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(canopy_ui_preview PRIVATE ${CANOPY_DEFS} JUCE_MODAL_LOOPS_PERMITTED=1 "JucePlugin_Name=\"Canopy Keys\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
target_link_libraries(canopy_ui_preview PRIVATE ${CANOPY_LIBS} juce::juce_recommended_config_flags)
juce_generate_juce_header(canopy_ui_preview)
set_target_properties(canopy_ui_preview PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Lyrics test: canopy_lyrics_test model.bin voice.wav [presetName] - prints words with times.
juce_add_console_app(canopy_lyrics_test PRODUCT_NAME "canopy_lyrics_test")
target_sources(canopy_lyrics_test PRIVATE Source/Music/LyricsTest.cpp ${CANOPY_MUSIC_SOURCES})
target_compile_definitions(canopy_lyrics_test PRIVATE ${CANOPY_DEFS} JUCE_MODAL_LOOPS_PERMITTED=1 "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
target_link_libraries(canopy_lyrics_test PRIVATE ${CANOPY_LIBS} juce::juce_recommended_config_flags)
juce_generate_juce_header(canopy_lyrics_test)
set_target_properties(canopy_lyrics_test PROPERTIES EXCLUDE_FROM_ALL TRUE)

# Video test: composes frames from test pictures, writes a real .mp4 on Mac/Windows, saves a still.
juce_add_console_app(canopy_video_test PRODUCT_NAME "canopy_video_test")
target_sources(canopy_video_test PRIVATE Source/Studio/VideoTest.cpp ${CANOPY_MUSIC_SOURCES})
target_compile_definitions(canopy_video_test PRIVATE ${CANOPY_DEFS} "JucePlugin_VersionString=\"${PROJECT_VERSION}\"")
target_link_libraries(canopy_video_test PRIVATE ${CANOPY_LIBS} juce::juce_recommended_config_flags)
juce_generate_juce_header(canopy_video_test)
set_target_properties(canopy_video_test PROPERTIES EXCLUDE_FROM_ALL TRUE)
