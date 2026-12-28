# Procgen Dungeons package: clean-room wave function collapse, Markov 2D rewrite rules,
# connected dungeon generation (BSP/Poisson/cavern), level graph chain decomposition,
# room door configuration spaces, and minimum rectilinear polygon partitioning.
set(PROCGEN_DUNGEONS_NATIVE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WaveFunctionCollapse.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/MarkovRewrite.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/DungeonGenerator.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GraphChainDecomposition.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/RoomConfigSpace.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/RectilinearPartition.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenDungeons.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenDungeonsSceneBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenDungeonSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenDungeonMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/ProcgenDungeonExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_ProcgenDungeons
        PACKAGE procgen-dungeons
        MODULE_NAME ProcgenDungeons
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_ProcgenDungeonsEditor
        PACKAGE procgen-dungeons
        MODULE_NAME ProcgenDungeons.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_ProcgenDungeonsEditor PRIVATE
        ${PROCGEN_DUNGEONS_NATIVE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(ProcgenDungeonsTests
        Tests/ProcgenDungeonsTests.cpp
        ${PROCGEN_DUNGEONS_NATIVE_SOURCES})
    set_target_properties(ProcgenDungeonsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(ProcgenDungeonsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(ProcgenDungeonsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(ProcgenDungeonsTests PRIVATE cxx_std_20)
    ge_set_output_tests(ProcgenDungeonsTests)
    ge_stage_runtime_dependencies(ProcgenDungeonsTests)
    add_dependencies(ProcgenDungeonsTests StageTestAssets)
    add_test(NAME ProcgenDungeonsTests COMMAND $<TARGET_FILE:ProcgenDungeonsTests>)
endif()
