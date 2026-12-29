# GeoloJS package: procedural bedrock outcrops, fractured slabs, stratified boulders,
# river cobbles, gravel beds, basalt columns, hoodoos, arches, concretions, karst blades,
# tufa, landforms, and tileable procedural stone surfaces.
set(GEOLO_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloNoise.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloGeology.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloStoneBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloFormationBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloJsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloJsExtractionSystem.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GeoloJsSceneSchema.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GeoloJs
        PACKAGE geolo-js
        MODULE_NAME GeoloJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GeoloJsEditor
        PACKAGE geolo-js
        MODULE_NAME GeoloJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_GeoloJsEditor PRIVATE ${GEOLO_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GeoloJsTests
        Tests/GeoloJsTests.cpp
        ${GEOLO_JS_CORE_SOURCES})
    set_target_properties(GeoloJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(GeoloJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GeoloJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(GeoloJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(GeoloJsTests)
    ge_stage_runtime_dependencies(GeoloJsTests)
    add_dependencies(GeoloJsTests StageTestAssets)
    add_test(NAME GeoloJsTests COMMAND $<TARGET_FILE:GeoloJsTests>)
endif()
