cmake_minimum_required(VERSION 3.20)

project(SurfaceAging LANGUAGES CXX)

add_library(SurfaceAging OBJECT
    Source/GeometryAnalysis.cpp
    Source/SurfaceMaskEvaluator.cpp
    Source/SurfaceAgingPresets.cpp
    Source/PaintPeelGenerator.cpp
    Source/MicroScatterGenerator.cpp
    Source/MossPlacementGenerator.cpp
    Source/SurfaceAgingApi.cpp
    Source/SurfaceAgingScriptApi.cpp
)

target_compile_features(SurfaceAging PUBLIC cxx_std_20)

target_include_directories(SurfaceAging
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_link_libraries(SurfaceAging
    PUBLIC
        ECS
        LevelDesign
        Mathematics
        Noise
        Terrain
        Types
    PRIVATE
        ECSComponents
        Logger
        TerrainECS
)

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(SurfaceAgingTests
        Tests/SurfaceAgingTests.cpp
    )
    target_compile_definitions(SurfaceAgingTests PRIVATE
        GE_RENDERING_SHADER_DIR="${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders"
    )
    target_link_libraries(SurfaceAgingTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    set_target_properties(SurfaceAgingTests PROPERTIES FOLDER "Engine/Tests")
    ge_set_output_tests(SurfaceAgingTests)
    ge_stage_runtime_dependencies(SurfaceAgingTests)
    add_test(NAME SurfaceAgingTests COMMAND SurfaceAgingTests)
endif()
