cmake_minimum_required(VERSION 3.20)
project(Audio LANGUAGES CXX C)

# Public headers
file(GLOB_RECURSE AUDIO_PUBLIC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/Audio/*.h
)

set(AUDIO_SOURCES
    Source/AudioDecoderConfig.cpp
    Source/AudioScriptApi.cpp
    Source/AudioSystem.cpp
    Source/MiniaudioBackend.cpp
    Source/ProceduralAudioCache.cpp
    Source/ProceduralAudioSynth.cpp
    Source/VoiceNote.cpp
    Source/VehicleAudioAbi.cpp
    Source/VehicleAudioSynth.cpp
    Source/PhysicsAudioRouter.cpp
    Source/AcousticScene.cpp
    Source/AcousticPropagation.cpp
    Source/BinauralSpatializer.cpp
    Source/AudioMixerDsp.cpp
    Source/ReverbZone.cpp
    Source/AdaptiveMusic.cpp
    Source/MusicalPattern.cpp
    Source/AudioDiff.cpp
    Source/LoudnessMeter.cpp
    Source/DialogueDucker.cpp
    Source/BeatGridSync.cpp
    Source/AudioQaGate.cpp
    Source/SoundEvent.cpp
    Source/AmbienceZone.cpp
    Source/DeviceOutput.h
    Source/miniaudio_impl.c
)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    enable_language(OBJC)
    set_source_files_properties(Source/miniaudio_impl.c PROPERTIES LANGUAGE OBJC)
endif()

add_library(Audio OBJECT ${AUDIO_PUBLIC_HEADERS} ${AUDIO_SOURCES})

set_target_properties(Audio PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Audio"
)

target_compile_features(Audio PUBLIC cxx_std_20)

target_include_directories(Audio
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        Source
        ${CMAKE_SOURCE_DIR}/Engine/Include
)

target_link_libraries(Audio
    PUBLIC
        Logger
        Types
        Mathematics
        AssetCore
        AssetRuntime
)

find_package(Vorbis CONFIG REQUIRED)
target_link_libraries(Audio PRIVATE Platform)
target_link_libraries(Audio PRIVATE Vorbis::vorbisfile)

# macOS: Link CoreAudio frameworks for miniaudio
# According to miniaudio docs, we should link these frameworks explicitly
# to avoid runtime linking issues that can cause notarization problems
if(APPLE)
    target_link_libraries(Audio
        PRIVATE
            "-framework CoreFoundation"
            "-framework CoreAudio"
            "-framework AudioToolbox"
    )
endif()



if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_link_libraries(Audio PRIVATE "-framework AVFoundation")
endif()

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
    find_package(GTest REQUIRED)
    add_executable(AudioAcousticsTests
        Tests/AudioAcousticsTests.cpp
        Source/ProceduralAudioSynth.cpp
        Source/PhysicsAudioRouter.cpp
        Source/AcousticScene.cpp
        Source/AcousticPropagation.cpp
        Source/AudioDiff.cpp
        ${CMAKE_SOURCE_DIR}/Engine/Source/Engine/Audio/PhysicsAudioBridge.cpp
    )
    target_include_directories(AudioAcousticsTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
        ${CMAKE_SOURCE_DIR}/Engine/Modules/Physics/Include
        ${CMAKE_SOURCE_DIR}/Engine/Modules/GenerationalVector/Include
    )
    target_link_libraries(AudioAcousticsTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(AudioAcousticsTests PRIVATE dl)
    endif()
    ge_set_output_tests(AudioAcousticsTests)
    ge_stage_runtime_dependencies(AudioAcousticsTests)
    add_test(NAME AudioAcousticsTests COMMAND AudioAcousticsTests)

    add_executable(AdaptiveMusicAndAcousticsTests
        Tests/AdaptiveMusicAndAcousticsTests.cpp
        Source/AcousticPropagation.cpp
        Source/AdaptiveMusic.cpp
        Source/MusicalPattern.cpp
    )
    target_include_directories(AdaptiveMusicAndAcousticsTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
    )
    target_link_libraries(AdaptiveMusicAndAcousticsTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(AdaptiveMusicAndAcousticsTests PRIVATE dl)
    endif()
    ge_set_output_tests(AdaptiveMusicAndAcousticsTests)
    ge_stage_runtime_dependencies(AdaptiveMusicAndAcousticsTests)
    add_test(NAME AdaptiveMusicAndAcousticsTests COMMAND AdaptiveMusicAndAcousticsTests)

    add_executable(AudioDspAndBinauralTests
        Tests/AudioDspAndBinauralTests.cpp
        Source/BinauralSpatializer.cpp
        Source/AudioMixerDsp.cpp
        Source/ReverbZone.cpp
        Source/AudioDiff.cpp
    )
    target_include_directories(AudioDspAndBinauralTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
    )
    target_link_libraries(AudioDspAndBinauralTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(AudioDspAndBinauralTests PRIVATE dl)
    endif()
    ge_set_output_tests(AudioDspAndBinauralTests)
    ge_stage_runtime_dependencies(AudioDspAndBinauralTests)
    add_test(NAME AudioDspAndBinauralTests COMMAND AudioDspAndBinauralTests)

    add_executable(AudioLoudnessAndQaTests
        Tests/AudioLoudnessAndQaTests.cpp
        Source/LoudnessMeter.cpp
        Source/DialogueDucker.cpp
        Source/BeatGridSync.cpp
        Source/AudioQaGate.cpp
        Source/AdaptiveMusic.cpp
    )
    target_include_directories(AudioLoudnessAndQaTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
    )
    target_link_libraries(AudioLoudnessAndQaTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(AudioLoudnessAndQaTests PRIVATE dl)
    endif()
    ge_set_output_tests(AudioLoudnessAndQaTests)
    ge_stage_runtime_dependencies(AudioLoudnessAndQaTests)
    add_test(NAME AudioLoudnessAndQaTests COMMAND AudioLoudnessAndQaTests)

    add_executable(AudioAmbienceAndTruePeakTests
        Tests/AudioAmbienceAndTruePeakTests.cpp
        Source/LoudnessMeter.cpp
        Source/AdaptiveMusic.cpp
        Source/SoundEvent.cpp
        Source/AmbienceZone.cpp
    )
    target_include_directories(AudioAmbienceAndTruePeakTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
    )
    target_link_libraries(AudioAmbienceAndTruePeakTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(AudioAmbienceAndTruePeakTests PRIVATE dl)
    endif()
    ge_set_output_tests(AudioAmbienceAndTruePeakTests)
    ge_stage_runtime_dependencies(AudioAmbienceAndTruePeakTests)
    add_test(NAME AudioAmbienceAndTruePeakTests COMMAND AudioAmbienceAndTruePeakTests)

    add_executable(VehicleAudioSynthTests
        Tests/VehicleAudioSynthTests.cpp
        Source/VehicleAudioSynth.cpp
        Source/VehicleAudioAbi.cpp
        Source/AudioDiff.cpp
    )
    target_include_directories(VehicleAudioSynthTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
        ${CMAKE_SOURCE_DIR}/Engine/Include
    )
    target_link_libraries(VehicleAudioSynthTests PRIVATE
        Types
        Mathematics
        Logger
        Memory
        GTest::gtest
        GTest::gtest_main
    )
    if(UNIX AND NOT APPLE)
        target_link_libraries(VehicleAudioSynthTests PRIVATE dl)
    endif()
    ge_set_output_tests(VehicleAudioSynthTests)
    ge_stage_runtime_dependencies(VehicleAudioSynthTests)
    add_test(NAME VehicleAudioSynthTests COMMAND VehicleAudioSynthTests)
endif()
