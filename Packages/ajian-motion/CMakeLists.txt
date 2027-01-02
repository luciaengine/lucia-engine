# Ajian Motion package: MIT character-free procedural humanoid studio, Skills65 preset library,
# sparse 7/13/21-pose reconstruction, editable gestures, and 51-joint JSON / BVH I/O (clean-room C++20).
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_AjianMotion)
        ge_add_engine_package_module(GePkgModule_AjianMotion
            PACKAGE ajian-motion
            MODULE_NAME AjianMotion
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_AjianMotionEditor)
        ge_add_engine_package_module(GePkgModule_AjianMotionEditor
            PACKAGE ajian-motion
            MODULE_NAME AjianMotion.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_AjianMotionEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/AjianMotionBridge.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/AjianGaitController.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/AjianPoseReconstructor.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/AjianExport.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET AjianMotionTests)
        find_package(GTest REQUIRED)
        add_executable(AjianMotionTests
            Tests/AjianMotionTests.cpp
            Native/AjianMotionBridge.cpp
            Native/AjianGaitController.cpp
            Native/AjianPoseReconstructor.cpp
            Native/AjianExport.cpp
            Native/AjianMotionSceneSchema.cpp
            Native/AjianMotionSystem.cpp)
        set_target_properties(AjianMotionTests PROPERTIES
            UNITY_BUILD OFF
            FOLDER "Tests/Packages")
        target_include_directories(AjianMotionTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(AjianMotionTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(AjianMotionTests PRIVATE cxx_std_20)
        ge_set_output_tests(AjianMotionTests)
        ge_stage_runtime_dependencies(AjianMotionTests)
        add_dependencies(AjianMotionTests StageTestAssets)
        add_test(NAME AjianMotionTests COMMAND $<TARGET_FILE:AjianMotionTests>)
    endif()
endif()
