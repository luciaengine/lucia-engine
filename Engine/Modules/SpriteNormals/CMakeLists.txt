cmake_minimum_required(VERSION 3.20)
project(SpriteNormals LANGUAGES CXX)

add_library(SpriteNormals OBJECT
    Include/SpriteNormals/SpriteNormals.h
    Source/SpriteNormals.cpp
    Source/SpriteNormalsField.cpp
    Source/SpriteNormalsField.h
    Source/SpriteNormalsInflate.cpp
)

set_target_properties(SpriteNormals PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    FOLDER "2D"
)

if(NOT MSVC)
    set_source_files_properties(Source/SpriteNormalsInflate.cpp PROPERTIES
        COMPILE_OPTIONS "-ffp-contract=off")
endif()

target_include_directories(SpriteNormals
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(SpriteNormals
    PUBLIC
        Types
        Mathematics
        nlohmann_json::nlohmann_json
    PRIVATE
        Logger
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(SpriteNormalsTests
        Tests/SpriteNormalsTests.cpp
    )
    target_link_libraries(SpriteNormalsTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json
    )
    ge_set_output_tests(SpriteNormalsTests)
    ge_stage_runtime_dependencies(SpriteNormalsTests)
    add_test(NAME SpriteNormalsTests COMMAND SpriteNormalsTests)
endif()
