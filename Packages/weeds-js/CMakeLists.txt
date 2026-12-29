# WeedsJS package: MIT-licensed procedural grass meadows, row crops, vineyards, wildflower habitats,
# surface moss/lichens, and wind-coupled vegetation fields (adapted from maxliebscher/WeedsJS).
set(WEEDS_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WeedsCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WeedsField.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WeedsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WeedsSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WeedsExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_WeedsJs
        PACKAGE weeds-js
        MODULE_NAME WeedsJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_WeedsJsEditor
        PACKAGE weeds-js
        MODULE_NAME WeedsJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_WeedsJsEditor PRIVATE ${WEEDS_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(WeedsJsTests
        Tests/WeedsJsTests.cpp
        ${WEEDS_JS_CORE_SOURCES})
    set_target_properties(WeedsJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(WeedsJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(WeedsJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(WeedsJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(WeedsJsTests)
    ge_stage_runtime_dependencies(WeedsJsTests)
    add_dependencies(WeedsJsTests StageTestAssets)
    add_test(NAME WeedsJsTests COMMAND $<TARGET_FILE:WeedsJsTests>)
endif()
