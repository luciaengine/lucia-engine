# Procgen Worlds package: clean-room world map biome/Voronoi/river generation,
# seamless spherical procedural planets, Jump Flood territory border SDFs,
# and interior curved map label placement.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_ProcgenWorlds
        PACKAGE procgen-worlds
        MODULE_NAME ProcgenWorlds
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_ProcgenWorldsEditor
        PACKAGE procgen-worlds
        MODULE_NAME ProcgenWorlds.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_ProcgenWorldsEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenWorlds.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenWorldsSceneBuilder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenWorldSceneSchema.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenWorldMeshBuilder.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenWorldExtractionSystem.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(ProcgenWorldsTests
        Tests/ProcgenWorldsTests.cpp
        Native/ProcgenWorlds.cpp
        Native/ProcgenWorldsSceneBuilder.cpp
        Native/ProcgenWorldSceneSchema.cpp
        Native/ProcgenWorldMeshBuilder.cpp
        Native/ProcgenWorldExtractionSystem.cpp)
    set_target_properties(ProcgenWorldsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(ProcgenWorldsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(ProcgenWorldsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(ProcgenWorldsTests PRIVATE cxx_std_20)
    ge_set_output_tests(ProcgenWorldsTests)
    ge_stage_runtime_dependencies(ProcgenWorldsTests)
    add_dependencies(ProcgenWorldsTests StageTestAssets)
    add_test(NAME ProcgenWorldsTests COMMAND $<TARGET_FILE:ProcgenWorldsTests>)
endif()
