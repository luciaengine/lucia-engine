# Hydrology & Rivers package: clean-room priority-flood drainage, lake water balance,
# vector river networks, confined meander migration, and valley carving.
if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_HydrologyRivers
        PACKAGE hydrology-rivers
        MODULE_NAME HydrologyRivers
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_HydrologyRiversEditor
        PACKAGE hydrology-rivers
        MODULE_NAME HydrologyRivers.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_HydrologyRiversEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/HydrologySolver.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/VectorRiverNetwork.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(HydrologyRiversTests
        Tests/HydrologyRiversTests.cpp
        Native/HydrologySolver.cpp
        Native/VectorRiverNetwork.cpp
        Native/HydrologyRiversMeshBuilder.cpp
        Native/HydrologyRiversExtractionSystem.cpp
        Native/HydrologyRiversSceneSchema.cpp)
    set_target_properties(HydrologyRiversTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(HydrologyRiversTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(HydrologyRiversTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(HydrologyRiversTests PRIVATE cxx_std_20)
    ge_set_output_tests(HydrologyRiversTests)
    ge_stage_runtime_dependencies(HydrologyRiversTests)
    add_dependencies(HydrologyRiversTests StageTestAssets)
    add_test(NAME HydrologyRiversTests COMMAND $<TARGET_FILE:HydrologyRiversTests>)
endif()
