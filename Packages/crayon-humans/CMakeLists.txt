# Crayon Humans package: clean-room stylized humanoid character creator,
# proportion/face sculpting, wardrobe/cloth physics, 33-clip procedural motion library,
# Scene View gizmos, and CC BY 4.0 export sidecars.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_CrayonHumans)
        ge_add_engine_package_module(GePkgModule_CrayonHumans
            PACKAGE crayon-humans
            MODULE_NAME CrayonHumans
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_CrayonHumansEditor)
        ge_add_engine_package_module(GePkgModule_CrayonHumansEditor
            PACKAGE crayon-humans
            MODULE_NAME CrayonHumans.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_CrayonHumansEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/CrayonCharacterPreset.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET CrayonHumansTests)
        find_package(GTest REQUIRED)
        add_executable(CrayonHumansTests
            Tests/CrayonHumansTests.cpp
            Native/CrayonCharacterPreset.cpp
            Native/CrayonCharacterSceneSchema.cpp
            Native/CrayonCharacterSystem.cpp)
        set_target_properties(CrayonHumansTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_include_directories(CrayonHumansTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(CrayonHumansTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(CrayonHumansTests PRIVATE cxx_std_20)
        ge_set_output_tests(CrayonHumansTests)
        ge_stage_runtime_dependencies(CrayonHumansTests)
        add_dependencies(CrayonHumansTests StageTestAssets)
        add_test(NAME CrayonHumansTests COMMAND $<TARGET_FILE:CrayonHumansTests>)
    endif()
endif()
