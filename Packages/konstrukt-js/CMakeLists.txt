# KonstruktJS Structures package: 95-generator procedural structure catalog, terrain-fit and
# water-clearance solver, mesh builders (fences, bridges, timber frames, pergolas, pools,
# playgrounds, masonry, paths, garden, wildwood), ECS component, and live-preview Inspector.
set(KONSTRUKT_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/KonstruktCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/KonstruktTerrainFit.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/KonstruktMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/KonstruktSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/KonstruktExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_KonstruktJs
        PACKAGE konstrukt-js
        MODULE_NAME KonstruktJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_KonstruktJsEditor
        PACKAGE konstrukt-js
        MODULE_NAME KonstruktJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_KonstruktJsEditor PRIVATE ${KONSTRUKT_JS_CORE_SOURCES})
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(KonstruktJsTests
        Tests/KonstruktJsTests.cpp
        ${KONSTRUKT_JS_CORE_SOURCES})
    set_target_properties(KonstruktJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(KonstruktJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(KonstruktJsTests PRIVATE Engine GTest::gtest GTest::gtest_main)
    target_compile_features(KonstruktJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(KonstruktJsTests)
    ge_stage_runtime_dependencies(KonstruktJsTests)
    add_dependencies(KonstruktJsTests StageTestAssets)
    add_test(NAME KonstruktJsTests COMMAND $<TARGET_FILE:KonstruktJsTests>)
endif()
