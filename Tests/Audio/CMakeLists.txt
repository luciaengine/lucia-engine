# Audio ECS tests — AudioEmitterSystem lifecycle-consumer coverage
# (P3 #389 lifecycle events + S1 #406 SwapGenerationGuard gap recovery),
# AudioListener +Z-forward convention pins, the Silent output's parity with the
# Device output, Ogg Vorbis decode and playback against the staged
# Engine/Tests/Fixtures/Audio clips, AudioSystem live voice control
# (volume, pitch, pan, pause and resume), the AudioSystem master mute, and the
# distance a sound is heard at far from the world origin.

find_package(GTest REQUIRED)

add_executable(AudioECSTests
    AudioAacRefusalTests.cpp
    AudioDecodeBoundTests.cpp
    AudioEmitterSystemTests.cpp
    AudioListenerSystemTests.cpp
    DeviceOutputTests.cpp
    AudioMasterMuteTests.cpp
    AudioOggVorbisTests.cpp
    AudioOutputTests.cpp
    AudioScriptApiTests.cpp
    VoiceNoteTests.cpp
    AudioVoiceControlTests.cpp
    AudioWorldPositionTests.cpp
    PhysicsAcousticAudioTests.cpp
    ${CMAKE_SOURCE_DIR}/Engine/Modules/Audio/Tests/AudioSystemAaaTests.cpp
)

# Modules are OBJECT libs aggregated into Engine.dll; link Engine alone and
# resolve module symbols across the import lib (Tests/Rendering precedent).
set_target_properties(AudioECSTests PROPERTIES UNITY_BUILD OFF)
target_compile_features(AudioECSTests PUBLIC cxx_std_20)

target_link_libraries(AudioECSTests
    PRIVATE
    Engine
    GTest::gtest
    GTest::gtest_main
)

# StagedTestPaths.h: exe-anchored fixture resolution.
target_include_directories(AudioECSTests PRIVATE ${CMAKE_SOURCE_DIR}/Engine/Tests)
# Assets/AudioAssetTesting.h: decoded PCM cap test seam, private to Assets.
target_include_directories(AudioECSTests PRIVATE ${CMAKE_SOURCE_DIR}/Engine/Source)
# AudioSlotVersion.h: the voice slot's version rule, private to the Audio module.
target_include_directories(AudioECSTests PRIVATE ${CMAKE_SOURCE_DIR}/Engine/Modules/Audio/Source)

target_include_directories(AudioECSTests PRIVATE ${CMAKE_SOURCE_DIR}/Tests ${CMAKE_SOURCE_DIR}/Engine/Tests)
if(TARGET StageTestAssets)
    add_dependencies(AudioECSTests StageTestAssets)
endif()

ge_set_output_tests(AudioECSTests)
ge_stage_runtime_dependencies(AudioECSTests)

include(GoogleTest)
gtest_discover_tests(AudioECSTests)
