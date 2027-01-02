# Neko Animator package: rigged timeline, analytical 2-bone limb IK, world-space pinning,
# and procedural state cross-fading (100% clean-room C++20).
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_NekoAnimator)
        ge_add_engine_package_module(GePkgModule_NekoAnimator
            PACKAGE neko-animator
            MODULE_NAME NekoAnimator
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_NekoAnimatorEditor)
        ge_add_engine_package_module(GePkgModule_NekoAnimatorEditor
            PACKAGE neko-animator
            MODULE_NAME NekoAnimator.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_NekoAnimatorEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/NekoAnimator.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/NekoLimbIK.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/NekoTimeline.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET NekoAnimatorTests)
        find_package(GTest REQUIRED)
        add_executable(NekoAnimatorTests
            Tests/NekoAnimatorTests.cpp
            Native/NekoAnimator.cpp
            Native/NekoLimbIK.cpp
            Native/NekoTimeline.cpp
            Native/NekoAnimatorSceneSchema.cpp
            Native/NekoAnimatorSystem.cpp)
        set_target_properties(NekoAnimatorTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_include_directories(NekoAnimatorTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(NekoAnimatorTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(NekoAnimatorTests PRIVATE cxx_std_20)
        ge_set_output_tests(NekoAnimatorTests)
        ge_stage_runtime_dependencies(NekoAnimatorTests)
        add_dependencies(NekoAnimatorTests StageTestAssets)
        add_test(NAME NekoAnimatorTests COMMAND $<TARGET_FILE:NekoAnimatorTests>)
    endif()
endif()
