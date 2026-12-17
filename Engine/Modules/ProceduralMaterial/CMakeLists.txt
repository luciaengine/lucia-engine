cmake_minimum_required(VERSION 3.20)

project(ProceduralMaterial LANGUAGES CXX)

file(GLOB_RECURSE PROCEDURAL_MATERIAL_PUBLIC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/ProceduralMaterial/*.h
)

set(PROCEDURAL_MATERIAL_SOURCES
    Source/MaterialGraphCompiler.cpp
    Source/MaterialGraphEvaluator.cpp
    Source/MaterialGraphExporter.cpp
    Source/MaterialGraphPresets.cpp
)

add_library(ProceduralMaterial OBJECT
    ${PROCEDURAL_MATERIAL_PUBLIC_HEADERS}
    ${PROCEDURAL_MATERIAL_SOURCES}
)

target_compile_features(ProceduralMaterial PUBLIC cxx_std_20)

target_include_directories(ProceduralMaterial
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

find_package(nlohmann_json CONFIG REQUIRED)

target_link_libraries(ProceduralMaterial
    PUBLIC
        Types
        Mathematics
        Noise
        Image
        JobSystem
        Serialization
        Logger
        nlohmann_json::nlohmann_json
)

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
    find_package(GTest REQUIRED)
    add_executable(ProceduralMaterialTests
        Tests/ProceduralMaterialTests.cpp
    )
    target_link_libraries(ProceduralMaterialTests PRIVATE
        ProceduralMaterial
        Types
        Mathematics
        Noise
        Image
        JobSystem
        Serialization
        Logger
        Memory
        nlohmann_json::nlohmann_json
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(ProceduralMaterialTests)
    ge_stage_runtime_dependencies(ProceduralMaterialTests)
    add_test(NAME ProceduralMaterialTests COMMAND ProceduralMaterialTests)
endif()
