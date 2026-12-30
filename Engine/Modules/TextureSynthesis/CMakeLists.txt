cmake_minimum_required(VERSION 3.20)
project(TextureSynthesis LANGUAGES CXX)

add_library(TextureSynthesis OBJECT
    Include/TextureSynthesis/TextureSynthesis.h
    Source/TextureSynthesis.cpp
)

set_target_properties(TextureSynthesis PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "2D"
)

target_include_directories(TextureSynthesis
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(TextureSynthesis
    PUBLIC
        Types
        Mathematics
        nlohmann_json::nlohmann_json
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(TextureSynthesisTests
        Tests/TextureSynthesisTests.cpp
    )
    target_link_libraries(TextureSynthesisTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json
    )
    ge_set_output_tests(TextureSynthesisTests)
    ge_stage_runtime_dependencies(TextureSynthesisTests)
    add_test(NAME TextureSynthesisTests COMMAND TextureSynthesisTests)
endif()
