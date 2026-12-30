cmake_minimum_required(VERSION 3.20)
project(Lattice LANGUAGES CXX)

add_library(Lattice OBJECT
    Include/Lattice/Lattice.h
    Source/Lattice.cpp
)

set_target_properties(Lattice PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Geometry"
)

target_include_directories(Lattice
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

target_link_libraries(Lattice
    PUBLIC
        Types
        Mathematics
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(LatticeTests
        Tests/LatticeTests.cpp
    )
    target_link_libraries(LatticeTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(LatticeTests)
    ge_stage_runtime_dependencies(LatticeTests)
    add_test(NAME LatticeTests COMMAND LatticeTests)
endif()
