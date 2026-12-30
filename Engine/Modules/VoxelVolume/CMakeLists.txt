cmake_minimum_required(VERSION 3.20)
project(VoxelVolume LANGUAGES CXX)

add_library(VoxelVolume OBJECT
    Include/VoxelVolume/VoxelVolume.h
    Source/VoxelVolume.cpp
)

set_target_properties(VoxelVolume PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Geometry"
)

target_include_directories(VoxelVolume
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(VoxelVolume
    PUBLIC
        Types
        Mathematics
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(VoxelVolumeTests
        Tests/VoxelVolumeTests.cpp
    )
    target_link_libraries(VoxelVolumeTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(VoxelVolumeTests)
    ge_stage_runtime_dependencies(VoxelVolumeTests)
    add_test(NAME VoxelVolumeTests COMMAND VoxelVolumeTests)
endif()
