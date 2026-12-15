# Three.js native JavaScript runtime package powered by QuickJS-NG and shared Engine::PageResources.
if(EMSCRIPTEN)
    return()
endif()

find_package(qjs CONFIG QUIET)
if(NOT TARGET qjs)
    message(STATUS "Packages/threejs-runtime: qjs (quickjs-ng) not found; skipping native Three.js runtime targets.")
    return()
endif()

find_package(nlohmann_json CONFIG REQUIRED)
find_path(GE_THREEJS_STB_INCLUDE_DIR "stb_image.h")

add_library(ThreeJsRuntimeCore STATIC
    Core/BrowserShims.cpp
    Core/BrowserShims.h
    Core/NativeAbiBridge.cpp
    Core/NativeAbiBridge.h
    Core/QuickJsRuntime.cpp
    Core/QuickJsRuntime.h
    Core/ThreeJsSession.cpp
    Core/ThreeJsSession.h)
set_target_properties(ThreeJsRuntimeCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    FOLDER "Packages/threejs-runtime")
target_compile_features(ThreeJsRuntimeCore PUBLIC cxx_std_20)
target_include_directories(ThreeJsRuntimeCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        ${GE_THREEJS_STB_INCLUDE_DIR})
target_link_libraries(ThreeJsRuntimeCore
    PUBLIC
        Engine
        qjs
        nlohmann_json::nlohmann_json)

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_ThreeJsRuntime
        PACKAGE threejs-runtime
        MODULE_NAME ThreeJsRuntime
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_link_libraries(GePkgModule_ThreeJsRuntime PRIVATE ThreeJsRuntimeCore)
endif()

if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(ThreeJsRuntimeTests
        Tests/ThreeJsRuntimeTests.cpp)
    set_target_properties(ThreeJsRuntimeTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_include_directories(ThreeJsRuntimeTests PRIVATE
        "${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/TestSupport")
    target_compile_definitions(ThreeJsRuntimeTests PRIVATE
        GE_THREEJS_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    target_compile_features(ThreeJsRuntimeTests PRIVATE cxx_std_20)
    target_link_libraries(ThreeJsRuntimeTests PRIVATE
        Engine
        ThreeJsRuntimeCore
        SharedHeadlessDeviceTestSupport
        GTest::gtest
        GTest::gtest_main)
    ge_set_output_tests(ThreeJsRuntimeTests)
    ge_stage_runtime_dependencies(ThreeJsRuntimeTests)
    add_dependencies(ThreeJsRuntimeTests StageTestAssets)
    add_test(NAME ThreeJsRuntimeTests COMMAND $<TARGET_FILE:ThreeJsRuntimeTests>)
endif()
