# Garment Cloth package: automatic cloth rig building, proxy mesh skinning,
# hand-cloth interaction probes, and constrained Delaunay sewing pattern triangulation.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GarmentCloth
        PACKAGE garment-cloth
        MODULE_NAME GarmentCloth
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GarmentClothEditor
        PACKAGE garment-cloth
        MODULE_NAME GarmentCloth.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_GarmentClothEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/GarmentCloth.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GarmentClothTests
        Tests/GarmentClothTests.cpp
        Native/GarmentClothSceneSchema.cpp
        Native/GarmentCloth.cpp
        Native/GarmentCoverageCheck.cpp
        Native/GarmentClothSystem.cpp)
    set_target_properties(GarmentClothTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(GarmentClothTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GarmentClothTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(GarmentClothTests PRIVATE cxx_std_20)
    ge_set_output_tests(GarmentClothTests)
    ge_stage_runtime_dependencies(GarmentClothTests)
    add_dependencies(GarmentClothTests StageTestAssets)
    add_test(NAME GarmentClothTests COMMAND $<TARGET_FILE:GarmentClothTests>)
endif()
