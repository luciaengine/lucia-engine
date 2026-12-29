# Voxel World package: clean-room greedy meshing, deterministic chunk streaming,
# 4x4x4 sparse voxel tree raymarching, RGB/sky flood-fill lighting, primitive column-interval
# voxelization, QEF dual-contouring remeshing, and sparse 8x8x8 volume file exchange.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_VoxelWorld
        PACKAGE voxel-world
        MODULE_NAME VoxelWorld
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_VoxelWorldEditor
        PACKAGE voxel-world
        MODULE_NAME VoxelWorld.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_VoxelWorldEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/VoxelChunk.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/SparseVoxelTree.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/VoxelLighting.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/VoxelRemesh.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/VoxelWorldSceneBuilder.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(VoxelWorldTests
        Tests/VoxelWorldTests.cpp
        Native/VoxelChunk.cpp
        Native/SparseVoxelTree.cpp
        Native/VoxelLighting.cpp
        Native/VoxelRemesh.cpp
        Native/VoxImporter.cpp
        Native/VoxelDestruction.cpp
        Native/VoxelDestructionSystem.cpp
        Native/VoxelIslandSplitter.cpp
        Native/VoxelWorldSceneBuilder.cpp
        Native/VoxelWorldSceneSchema.cpp
        Native/VoxelWorldMeshBuilder.cpp
        Native/VoxelWorldExtractionSystem.cpp)
    set_target_properties(VoxelWorldTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(VoxelWorldTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(VoxelWorldTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(VoxelWorldTests PRIVATE cxx_std_20)
    ge_set_output_tests(VoxelWorldTests)
    ge_stage_runtime_dependencies(VoxelWorldTests)
    add_dependencies(VoxelWorldTests StageTestAssets)
    add_test(NAME VoxelWorldTests COMMAND $<TARGET_FILE:VoxelWorldTests>)
endif()
