# Botanical Growth package: clean-room plant growth animation, causal morph-rig compilation,
# trellis-guided growth, branch collar welding, analytic bark sculpting, and differential growth meshes.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_BotanicalGrowth
        PACKAGE botanical-growth
        MODULE_NAME BotanicalGrowth
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_BotanicalGrowthEditor
        PACKAGE botanical-growth
        MODULE_NAME BotanicalGrowth.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_BotanicalGrowthEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/BotanicalGrowth.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(BotanicalGrowthTests
        Tests/BotanicalGrowthTests.cpp
        Native/BotanicalGrowth.cpp
        Native/BotanicalGrowthMeshBuilder.cpp
        Native/BotanicalGrowthExtractionSystem.cpp
        Native/BotanicalGrowthSceneSchema.cpp)
    set_target_properties(BotanicalGrowthTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(BotanicalGrowthTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(BotanicalGrowthTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(BotanicalGrowthTests PRIVATE cxx_std_20)
    ge_set_output_tests(BotanicalGrowthTests)
    ge_stage_runtime_dependencies(BotanicalGrowthTests)
    add_dependencies(BotanicalGrowthTests StageTestAssets)
    add_test(NAME BotanicalGrowthTests COMMAND $<TARGET_FILE:BotanicalGrowthTests>)
endif()
