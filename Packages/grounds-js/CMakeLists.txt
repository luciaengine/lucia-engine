# GroundsJS package: 58 procedural ground surface presets and reactive heightfield deformation
# (snow, mud, dry sand, wet sand) with swept footprint/tyre stamps, slope relaxation, seepage
# films, weathering refill, procedural mesh generation, and live editor inspector.
set(GROUNDS_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GroundsJsCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GroundsJsDeformation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GroundsJsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GroundsJsSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/GroundsJsExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GroundsJs
        PACKAGE grounds-js
        MODULE_NAME GroundsJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GroundsJsEditor
        PACKAGE grounds-js
        MODULE_NAME GroundsJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_GroundsJsEditor PRIVATE ${GROUNDS_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(GroundsJsTests
        Tests/GroundsJsTests.cpp
        ${GROUNDS_JS_CORE_SOURCES})
    set_target_properties(GroundsJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(GroundsJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GroundsJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(GroundsJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(GroundsJsTests)
    ge_stage_runtime_dependencies(GroundsJsTests)
    add_dependencies(GroundsJsTests StageTestAssets)
    add_test(NAME GroundsJsTests COMMAND $<TARGET_FILE:GroundsJsTests>)
endif()
