cmake_minimum_required(VERSION 3.20)

project(GaussianSplatting LANGUAGES CXX)

add_library(GaussianSplatting OBJECT
    Source/SplatCloud.cpp
    Source/SplatLodAndSort.cpp
    Source/SplatRegionEditor.cpp
    Source/SplatLodTree.cpp
    Source/SplatSdfEditor.cpp
    Source/SplatCollisionBaker.cpp
    Source/MeshToSplatConverter.cpp
    Source/SortlessSplatRaster.cpp
)

target_compile_features(GaussianSplatting PUBLIC cxx_std_20)

target_include_directories(GaussianSplatting
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(GaussianSplatting
    PUBLIC
        Types
        Mathematics
)

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
    find_package(GTest REQUIRED)
    add_executable(GaussianSplattingUpgradeTests
        Tests/GaussianSplattingUpgradeTests.cpp
    )
    target_link_libraries(GaussianSplattingUpgradeTests PRIVATE
        GaussianSplatting
        Types
        Mathematics
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(GaussianSplattingUpgradeTests)
    ge_stage_runtime_dependencies(GaussianSplattingUpgradeTests)
    add_test(NAME GaussianSplattingUpgradeTests COMMAND GaussianSplattingUpgradeTests)
endif()
