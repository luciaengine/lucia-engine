cmake_minimum_required(VERSION 3.20)
project(Dialogue LANGUAGES CXX)

add_library(Dialogue OBJECT
    Include/Dialogue/Dialogue.h
    Source/Dialogue.cpp
)

set_target_properties(Dialogue PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "Gameplay"
)

target_include_directories(Dialogue
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(Dialogue
    PUBLIC
        Types
        nlohmann_json::nlohmann_json
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(DialogueTests
        Tests/DialogueTests.cpp
    )
    target_link_libraries(DialogueTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json
    )
    ge_set_output_tests(DialogueTests)
    ge_stage_runtime_dependencies(DialogueTests)
    add_test(NAME DialogueTests COMMAND DialogueTests)
endif()
