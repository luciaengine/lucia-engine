# TreadmarksJS package: dual-target native C++20 and Three.js compatibility package.
set(TREADMARKS_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/TreadmarksField.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/TreadmarksMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/TreadmarksSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/TreadmarksExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_TreadmarksJs
        PACKAGE treadmarks-js
        MODULE_NAME TreadmarksJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_TreadmarksJsEditor
        PACKAGE treadmarks-js
        MODULE_NAME TreadmarksJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_TreadmarksJsEditor PRIVATE ${TREADMARKS_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(TreadmarksJsTests
        Tests/TreadmarksJsTests.cpp
        ${TREADMARKS_JS_CORE_SOURCES})
    set_target_properties(TreadmarksJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(TreadmarksJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(TreadmarksJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(TreadmarksJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(TreadmarksJsTests)
    ge_stage_runtime_dependencies(TreadmarksJsTests)
    add_dependencies(TreadmarksJsTests StageTestAssets)
    add_test(NAME TreadmarksJsTests COMMAND $<TARGET_FILE:TreadmarksJsTests>)
endif()
