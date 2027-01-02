# AnimaJS Wildlife package: 329-species taxonomy, biome ecology filtering,
# on-demand upstream GLB downloading (lucia-engine/animaJS), vertex-color & embedded
# texture rendering, procedural fallback mesh builder, and gait/flight/swim animation.
find_package(nlohmann_json CONFIG REQUIRED)

set(ANIMA_JS_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsCatalog.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsMotion.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsAssetCache.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsMeshBuilder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsThumbnailRaster.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/AnimaJsExtractionSystem.cpp")

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_AnimaJs
        PACKAGE anima-js
        MODULE_NAME AnimaJs
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_link_libraries(GePkgModule_AnimaJs PRIVATE nlohmann_json::nlohmann_json)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_AnimaJsEditor
        PACKAGE anima-js
        MODULE_NAME AnimaJs.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_sources(GePkgModule_AnimaJsEditor PRIVATE ${ANIMA_JS_CORE_SOURCES})
    target_link_libraries(GePkgModule_AnimaJsEditor PRIVATE nlohmann_json::nlohmann_json)
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(AnimaJsTests
        Tests/AnimaJsTests.cpp
        ${ANIMA_JS_CORE_SOURCES})
    set_target_properties(AnimaJsTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(AnimaJsTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_compile_definitions(AnimaJsTests PRIVATE
        GE_ANIMA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(AnimaJsTests PRIVATE
        Engine
        GTest::gtest
        GTest::gtest_main
        nlohmann_json::nlohmann_json)
    target_compile_features(AnimaJsTests PRIVATE cxx_std_20)
    ge_set_output_tests(AnimaJsTests)
    ge_stage_runtime_dependencies(AnimaJsTests)
    add_dependencies(AnimaJsTests StageTestAssets)
    add_test(NAME AnimaJsTests COMMAND $<TARGET_FILE:AnimaJsTests>)
endif()
