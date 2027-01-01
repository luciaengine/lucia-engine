cmake_minimum_required(VERSION 3.20)

project(LevelDesign LANGUAGES CXX)

file(GLOB_RECURSE LEVEL_DESIGN_PUBLIC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/Include/LevelDesign/*.h
)

set(LEVEL_DESIGN_SOURCES
    Source/PolyMesh.cpp
    Source/GeometryAttributes.cpp
    Source/SdfModel.cpp
    Source/SdfMeshExtraction.cpp
    Source/MeshOps.cpp
    Source/LevelWalls.cpp
    Source/LevelRoofs.cpp
    Source/RockGeometry.cpp
    Source/ConveyorGeometry.cpp
    Source/TrimSheet.cpp
    Source/MeshCut.cpp
    Source/LevelWear.cpp
    Source/RubbleGenerator.cpp
    Source/SpatialPlacement.cpp
    Source/SceneBoundsLint.cpp
    Source/GeometryLint.cpp
    Source/StructuralArchitecture.cpp
    Source/SemanticWorldMap.cpp
    Source/ProceduralGeometryGraph.cpp
)

add_library(LevelDesign OBJECT
    ${LEVEL_DESIGN_PUBLIC_HEADERS}
    ${LEVEL_DESIGN_SOURCES}
)

target_compile_features(LevelDesign PUBLIC cxx_std_20)

target_include_directories(LevelDesign
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

find_package(nlohmann_json CONFIG REQUIRED)
find_package(Clipper2 CONFIG REQUIRED)

target_link_libraries(LevelDesign
    PUBLIC
        Types
        Mathematics
        Noise
        Serialization
        Logger
        nlohmann_json::nlohmann_json
    PRIVATE
        Clipper2::Clipper2
)

if(BUILD_TESTING AND NOT EMSCRIPTEN AND NOT GE_MOBILE)
    find_package(GTest REQUIRED)
    add_executable(LevelDesignTests
        Tests/LevelDesignTests.cpp
        Tests/GeometryAttributeTests.cpp
        Tests/SdfModelTests.cpp
        Tests/PlacementTests.cpp
        Tests/PlacementViewTests.cpp
        Tests/SceneBoundsLintTests.cpp
        Tests/GeometryLintTests.cpp
        Tests/StructuralArchitectureTests.cpp
        Tests/SemanticWorldMapTests.cpp
        Tests/ProceduralGeometryGraphTests.cpp
        ${CMAKE_SOURCE_DIR}/Engine/Source/Engine/LevelDesign/LevelMeshConversion.cpp
    )
    target_include_directories(LevelDesignTests PRIVATE
        ${CMAKE_SOURCE_DIR}/Engine/Include
        ${CMAKE_SOURCE_DIR}/Engine/Modules/AssetCore/Include
    )
    target_link_libraries(LevelDesignTests PRIVATE
        LevelDesign
        Types
        Mathematics
        Noise
        Serialization
        Logger
        Memory
        nlohmann_json::nlohmann_json
        GTest::gtest
        GTest::gtest_main
    )
    ge_set_output_tests(LevelDesignTests)
    ge_stage_runtime_dependencies(LevelDesignTests)
    add_test(NAME LevelDesignTests COMMAND LevelDesignTests)
endif()
