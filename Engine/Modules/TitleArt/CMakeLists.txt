cmake_minimum_required(VERSION 3.20)
project(TitleArt LANGUAGES CXX)

add_library(TitleArt OBJECT
    Include/TitleArt/TitleArt.h
    Source/TitleArt.cpp
)

set_target_properties(TitleArt PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "2D"
)

target_include_directories(TitleArt
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(TitleArt
    PUBLIC
        Types
        Mathematics
        nlohmann_json::nlohmann_json
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(TitleArtTests
        Tests/TitleArtTests.cpp
    )
    target_link_libraries(TitleArtTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json
    )
    ge_set_output_tests(TitleArtTests)
    ge_stage_runtime_dependencies(TitleArtTests)
    add_test(NAME TitleArtTests COMMAND TitleArtTests)
endif()
