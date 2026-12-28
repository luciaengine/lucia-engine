# Game Feel package: clean-room hitstop, coyote time, input buffering,
# volume-preserving squash-and-stretch spring, recoil, flash envelope, and trauma-squared shake.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GameFeel
        PACKAGE game-feel
        MODULE_NAME GameFeel
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GameFeelEditor
        PACKAGE game-feel
        MODULE_NAME GameFeel.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_GameFeelEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/GameFeel.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GameFeelTests
        Tests/GameFeelTests.cpp
        Native/GameFeel.cpp
        Native/GameFeelSceneSchema.cpp
        Native/GameFeelSystem.cpp)
    set_target_properties(GameFeelTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(GameFeelTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GameFeelTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(GameFeelTests PRIVATE cxx_std_20)
    ge_set_output_tests(GameFeelTests)
    ge_stage_runtime_dependencies(GameFeelTests)
    add_dependencies(GameFeelTests StageTestAssets)
    add_test(NAME GameFeelTests COMMAND $<TARGET_FILE:GameFeelTests>)
endif()
