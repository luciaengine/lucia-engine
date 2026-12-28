# SDF & ProcGeo package: clean-room flat CSG/SDF bytecode raymarching, watertight dual-grid
# rock formations, Bezier-kerb road junction meshing, bound-culled branching SDF growth, and
# genome-driven organism generation.
set(SDF_AND_PROCGEO_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/SdfScene.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/DualContourMesher.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/RockFormation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/RoadJunction.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/BranchingSdf.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/OrganismGrowth.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_SdfAndProcgeo
        PACKAGE sdf-and-procgeo
        MODULE_NAME SdfAndProcgeo
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_SdfAndProcgeoEditor
        PACKAGE sdf-and-procgeo
        MODULE_NAME SdfAndProcgeo.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_SdfAndProcgeoEditor PRIVATE ${SDF_AND_PROCGEO_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(SdfAndProcgeoTests
        Tests/SdfAndProcgeoTests.cpp
        ${SDF_AND_PROCGEO_CORE_SOURCES}
        Native/SdfAndProcgeoMeshBuilder.cpp
        Native/SdfAndProcgeoExtractionSystem.cpp
        Native/SdfAndProcgeoSceneSchema.cpp)
    set_target_properties(SdfAndProcgeoTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(SdfAndProcgeoTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(SdfAndProcgeoTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(SdfAndProcgeoTests PRIVATE cxx_std_20)
    ge_set_output_tests(SdfAndProcgeoTests)
    ge_stage_runtime_dependencies(SdfAndProcgeoTests)
    add_dependencies(SdfAndProcgeoTests StageTestAssets)
    add_test(NAME SdfAndProcgeoTests COMMAND $<TARGET_FILE:SdfAndProcgeoTests>)
endif()
