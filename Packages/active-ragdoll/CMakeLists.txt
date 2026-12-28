# Active Ragdoll package: procedural gait planning, capture-point balance recovery,
# and protective fall bracing (100% clean-room C++20).
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    if(NOT TARGET GePkgModule_ActiveRagdoll)
        ge_add_engine_package_module(GePkgModule_ActiveRagdoll
            PACKAGE active-ragdoll
            MODULE_NAME ActiveRagdoll
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            KIND runtime
            PREBUILT_SUBDIR Binaries/Runtime)
    endif()

    if(TARGET EditorSDK AND NOT TARGET GePkgModule_ActiveRagdollEditor)
        ge_add_engine_package_module(GePkgModule_ActiveRagdollEditor
            PACKAGE active-ragdoll
            MODULE_NAME ActiveRagdoll.Editor
            SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
            KIND editor
            PREBUILT_SUBDIR Binaries/Editor
            EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
        target_sources(GePkgModule_ActiveRagdollEditor PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProceduralGait.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/BalanceRecovery.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/Native/FallBracing.cpp")
    endif()

    if(BUILD_TESTING AND NOT TARGET ActiveRagdollTests)
        find_package(GTest REQUIRED)
        add_executable(ActiveRagdollTests
            Tests/ActiveRagdollTests.cpp
            Native/ActiveRagdollSceneSchema.cpp
            Native/ActiveRagdollSystem.cpp
            Native/ProceduralGait.cpp
            Native/BalanceRecovery.cpp
            Native/FallBracing.cpp)
        target_include_directories(ActiveRagdollTests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/Native"
            "${CMAKE_SOURCE_DIR}/Engine/Tests"
            "${CMAKE_SOURCE_DIR}/Tests")
        target_link_libraries(ActiveRagdollTests PRIVATE Engine GTest::gtest GTest::gtest_main)
        target_compile_features(ActiveRagdollTests PRIVATE cxx_std_20)
        ge_set_output_tests(ActiveRagdollTests)
        ge_stage_runtime_dependencies(ActiveRagdollTests)
        add_dependencies(ActiveRagdollTests StageTestAssets)
        add_test(NAME ActiveRagdollTests COMMAND $<TARGET_FILE:ActiveRagdollTests>)
    endif()
endif()
