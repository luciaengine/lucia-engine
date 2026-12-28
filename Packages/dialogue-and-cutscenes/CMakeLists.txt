# Dialogue & Cutscenes package: clean-room branching dialogue VM, per-line cutscene cue
# sequencer, and condition-filtered salient content selector.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_DialogueAndCutscenes
        PACKAGE dialogue-and-cutscenes
        MODULE_NAME DialogueAndCutscenes
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_DialogueAndCutscenesEditor
        PACKAGE dialogue-and-cutscenes
        MODULE_NAME DialogueAndCutscenes.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_DialogueAndCutscenesEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/DialogueVm.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/CutsceneSequencer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/SalientSelector.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/DialogueSceneBuilder.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(DialogueAndCutscenesTests
        Tests/DialogueAndCutscenesTests.cpp
        Native/DialogueVm.cpp
        Native/CutsceneSequencer.cpp
        Native/SalientSelector.cpp
        Native/DialogueSceneBuilder.cpp
        Native/CutscenePlayerSceneSchema.cpp
        Native/CutsceneSequencerSystem.cpp)
    set_target_properties(DialogueAndCutscenesTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(DialogueAndCutscenesTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(DialogueAndCutscenesTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(DialogueAndCutscenesTests PRIVATE cxx_std_20)
    ge_set_output_tests(DialogueAndCutscenesTests)
    ge_stage_runtime_dependencies(DialogueAndCutscenesTests)
    add_dependencies(DialogueAndCutscenesTests StageTestAssets)
    add_test(NAME DialogueAndCutscenesTests COMMAND $<TARGET_FILE:DialogueAndCutscenesTests>)
endif()
