# Kimodo Motion package: clean-room two-stage kinematic motion synthesis,
# SOMA (77/30-joint) and G1 (34-joint) mapping, BVH/JSON export, and live SkeletonStore driving.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_KimodoMotion)
        ge_add_engine_package_module(GePkgModule_KimodoMotion
            PACKAGE kimodo-motion
            MODULE_NAME KimodoMotion
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_KimodoMotionEditor)
        ge_add_engine_package_module(GePkgModule_KimodoMotionEditor
            PACKAGE kimodo-motion
            MODULE_NAME KimodoMotion.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_KimodoMotionEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/KimodoSkeletonMap.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/KimodoConstraintSolver.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/KimodoBridge.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET KimodoMotionTests)
        find_package(GTest REQUIRED)
        add_executable(KimodoMotionTests
            Tests/KimodoMotionTests.cpp
            Native/KimodoSkeletonMap.cpp
            Native/KimodoConstraintSolver.cpp
            Native/KimodoBridge.cpp
            Native/KimodoMotionSceneSchema.cpp
            Native/KimodoMotionSystem.cpp)
        set_target_properties(KimodoMotionTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_include_directories(KimodoMotionTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(KimodoMotionTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(KimodoMotionTests PRIVATE cxx_std_20)
        ge_set_output_tests(KimodoMotionTests)
        ge_stage_runtime_dependencies(KimodoMotionTests)
        add_dependencies(KimodoMotionTests StageTestAssets)
        add_test(NAME KimodoMotionTests COMMAND $<TARGET_FILE:KimodoMotionTests>)
    endif()
endif()
