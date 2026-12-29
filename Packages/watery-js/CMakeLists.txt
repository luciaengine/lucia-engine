# WateryJS package: procedural water bodies (lakes/ponds, river courses, breaking waves,
# fractured ice sheets), optical transit/caustics, buoyancy, Kelvin wakes, and drainage.
set(WATERY_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsSimulation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsExtractionSystem.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsSceneSchema.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_WateryJs
        PACKAGE watery-js
        MODULE_NAME WateryJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_WateryJsEditor
        PACKAGE watery-js
        MODULE_NAME WateryJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_WateryJsEditor PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsSimulation.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Native/WateryJsMeshBuilder.cpp")
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(WateryJsTests
        Tests/WateryJsTests.cpp
        ${WATERY_JS_CORE_SOURCES})
    set_target_properties(WateryJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(WateryJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(WateryJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(WateryJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(WateryJsTests)
    ge_stage_runtime_dependencies(WateryJsTests)
    add_dependencies(WateryJsTests StageTestAssets)
    add_test(NAME WateryJsTests COMMAND $<TARGET_FILE:WateryJsTests>)
endif()
