# AlltagJS package: MIT-licensed procedural tools, folding furniture, market goods,
# and street fixtures (460 models across 50 collections) with articulated joints,
# water-plane simulation, host-driven effects, and site-aware placement.
set(ALLTAG_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AlltagCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AlltagPlacement.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AlltagMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AlltagSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AlltagExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_AlltagJs
        PACKAGE alltag-js
        MODULE_NAME AlltagJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_AlltagJsEditor
        PACKAGE alltag-js
        MODULE_NAME AlltagJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_AlltagJsEditor PRIVATE ${ALLTAG_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(AlltagJsTests
        Tests/AlltagJsTests.cpp
        ${ALLTAG_JS_CORE_SOURCES})
    set_target_properties(AlltagJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(AlltagJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(AlltagJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(AlltagJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(AlltagJsTests)
    ge_stage_runtime_dependencies(AlltagJsTests)
    add_dependencies(AlltagJsTests StageTestAssets)
    add_test(NAME AlltagJsTests COMMAND $<TARGET_FILE:AlltagJsTests>)
endif()
