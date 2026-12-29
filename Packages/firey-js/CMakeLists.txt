# FireyJS package: dual-target procedural fire, molten surfaces, rocket exhaust, thermal materials,
# and synthesized stereo audio parameters adapted from FireyJS (MIT license).
set(FIREY_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsPresets.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsSimulation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsThermal.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsComponent.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/FireyJsExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_FireyJs
        PACKAGE firey-js
        MODULE_NAME FireyJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_FireyJsEditor
        PACKAGE firey-js
        MODULE_NAME FireyJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_FireyJsEditor PRIVATE ${FIREY_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(FireyJsTests
        Tests/FireyJsTests.cpp
        ${FIREY_JS_CORE_SOURCES})
    set_target_properties(FireyJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(FireyJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(FireyJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(FireyJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(FireyJsTests)
    ge_stage_runtime_dependencies(FireyJsTests)
    add_dependencies(FireyJsTests StageTestAssets)
    add_test(NAME FireyJsTests COMMAND $<TARGET_FILE:FireyJsTests>)
endif()
