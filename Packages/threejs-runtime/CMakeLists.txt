# Three.js native JavaScript runtime package: Apple JavaScriptCore (JSC JIT) on APPLE, QuickJS-NG elsewhere.
if(EMSCRIPTEN)
    return()
endif()

find_package(nlohmann_json CONFIG REQUIRED)

# Lean standalone host configuration, manifest, HUD telemetry, and bundle packager
# (no Editor, CoreCLR, GPU, or JS-engine dependencies).
add_library(ThreeJsStandaloneHostLib STATIC
    Host/StandaloneHostCompatibilityReport.cpp
    Host/StandaloneHostCompatibilityReport.h
    Host/StandaloneHostDevWatcher.cpp
    Host/StandaloneHostDevWatcher.h
    Host/StandaloneHostFrameBudget.cpp
    Host/StandaloneHostFrameBudget.h
    Host/StandaloneHostHud.cpp
    Host/StandaloneHostHud.h
    Host/StandaloneHostManifest.cpp
    Host/StandaloneHostManifest.h
    Host/StandaloneHostOptions.cpp
    Host/StandaloneHostOptions.h
    Host/StandaloneThreeHostPackager.cpp
    Host/StandaloneThreeHostPackager.h)
set_target_properties(ThreeJsStandaloneHostLib PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    FOLDER "Packages/threejs-runtime")
target_compile_features(ThreeJsStandaloneHostLib PUBLIC cxx_std_20)
target_include_directories(ThreeJsStandaloneHostLib
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ThreeJsStandaloneHostLib
    PUBLIC
        Types
    PRIVATE
        nlohmann_json::nlohmann_json)

if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(ThreeJsStandaloneHostTests
        Tests/ThreeJsStandaloneHostTests.cpp)
    set_target_properties(ThreeJsStandaloneHostTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_compile_features(ThreeJsStandaloneHostTests PRIVATE cxx_std_20)
    target_link_libraries(ThreeJsStandaloneHostTests PRIVATE
        ThreeJsStandaloneHostLib
        GTest::gtest
        GTest::gtest_main)
    ge_set_output_tests(ThreeJsStandaloneHostTests)
    add_test(NAME ThreeJsStandaloneHostTests COMMAND $<TARGET_FILE:ThreeJsStandaloneHostTests>)
endif()

set(_ge_use_jsc OFF)
set(GE_JSC_INCLUDE_DIR "")
if(APPLE)
    find_library(GE_JSC_FRAMEWORK JavaScriptCore)
    if(GE_JSC_FRAMEWORK)
        set(_ge_use_jsc ON)
    endif()
elseif(UNIX)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GE_JSC_GTK QUIET javascriptcoregtk-4.1)
    endif()
    find_library(GE_JSC_FRAMEWORK NAMES javascriptcoregtk-4.1 HINTS ${GE_JSC_GTK_LIBRARY_DIRS})
    find_path(GE_JSC_INCLUDE_DIR JavaScriptCore/JavaScript.h
        HINTS ${GE_JSC_GTK_INCLUDE_DIRS}
        PATH_SUFFIXES webkitgtk-4.1)
    if(GE_JSC_FRAMEWORK AND GE_JSC_INCLUDE_DIR)
        set(_ge_use_jsc ON)
    endif()
endif()

if(NOT _ge_use_jsc)
    find_package(qjs CONFIG QUIET)
    if(NOT TARGET qjs)
        message(STATUS "Packages/threejs-runtime: neither JavaScriptCore nor qjs found; skipping native Three.js runtime targets.")
        return()
    endif()
endif()

find_path(GE_THREEJS_STB_INCLUDE_DIR "stb_image.h")
find_path(GE_THREEJS_WGPU_INCLUDE_DIR NAMES webgpu/webgpu.h)
find_library(GE_THREEJS_WGPU_LIBRARY NAMES wgpu_native)

# Carry the drawing pipeline in the native module so standalone exports and the
# editor resolve the same implementation without another npm install.
set(_three_batch_source "${CMAKE_CURRENT_SOURCE_DIR}/Core/ThirdParty/ThreeRTBatching.js")
set(_three_batch_header "${CMAKE_BINARY_DIR}/generated/ThreeRTBatchingText.h")
add_custom_command(
    OUTPUT "${_three_batch_header}"
    COMMAND ${CMAKE_COMMAND} "-DSRC=${_three_batch_source}" "-DOUT=${_three_batch_header}"
        -DSYMBOL=kThreeRTBatchingText -P "${CMAKE_SOURCE_DIR}/cmake/EmbedTextFile.cmake"
    DEPENDS "${_three_batch_source}" "${CMAKE_SOURCE_DIR}/cmake/EmbedTextFile.cmake"
    VERBATIM)
add_library(ThreeJsRuntimeCore STATIC
    "${_three_batch_header}"
    Core/BrowserShims.cpp
    Core/BrowserShims.h
    Core/GlslTranspiler.cpp
    Core/GlslTranspiler.h
    Core/JsEngineApi.h
    Core/NativeAbiBridge.cpp
    Core/NativeAbiBridge.h
    Core/NativeGlLoader.h
    Core/NativePathTracer.cpp
    Core/NativePathTracer.h
    Core/NativeWebGL2Context.cpp
    Core/NativeWebGL2Context.h
    Core/NativeWebGLBridge.cpp
    Core/NativeWebGLBridge.h
    Core/NativeWebGLRenderer.cpp
    Core/NativeWebGLRenderer.h
    Core/NativeWebGpuBridge.cpp
    Core/NativeWebGpuBridge.h
    Core/NativeWorkerManager.cpp
    Core/NativeWorkerManager.h
    Core/QuickJsRuntime.cpp
    Core/QuickJsRuntime.h
    Core/ThreeJsInputForwarder.cpp
    Core/ThreeJsInputForwarder.h
    Core/ThreeJsRuntimeSystem.cpp
    Core/ThreeJsRuntimeSystem.h
    Core/ThreeJsSceneComponent.h
    Core/ThreeJsSceneDataStore.cpp
    Core/ThreeJsSceneMirror.cpp
    Core/ThreeJsSceneMirror.h
    Core/ThreeJsSceneSchema.cpp
    Core/ThreeJsSceneSchema.h
    Core/ThreeJsSession.cpp
    Core/ThreeJsSession.h
    Core/WebAudioEngine.cpp
    Core/WebAudioEngine.h)
set_target_properties(ThreeJsRuntimeCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    FOLDER "Packages/threejs-runtime")
target_compile_features(ThreeJsRuntimeCore PUBLIC cxx_std_20)
target_include_directories(ThreeJsRuntimeCore
    PRIVATE "${CMAKE_BINARY_DIR}/generated"
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        ${GE_THREEJS_STB_INCLUDE_DIR})
if(GE_THREEJS_WGPU_INCLUDE_DIR AND GE_THREEJS_WGPU_LIBRARY)
    target_compile_definitions(ThreeJsRuntimeCore PUBLIC GE_THREEJS_HAS_WGPU=1)
    target_include_directories(ThreeJsRuntimeCore PUBLIC "${GE_THREEJS_WGPU_INCLUDE_DIR}")
    target_link_libraries(ThreeJsRuntimeCore PUBLIC "${GE_THREEJS_WGPU_LIBRARY}")
    if(WIN32)
        # wgpu-native is a static Rust library whose std runtime imports NT
        # file/pipe entry points, user-profile lookup, and Winsock directly.
        target_link_libraries(ThreeJsRuntimeCore PUBLIC ntdll userenv ws2_32)
    endif()
endif()
if(_ge_use_jsc)
    target_sources(ThreeJsRuntimeCore PRIVATE
        Core/JscCompat.cpp
        Core/JscCompat.h)
    target_compile_definitions(ThreeJsRuntimeCore PUBLIC GE_THREEJS_USE_JSC=1)
    if(GE_JSC_INCLUDE_DIR)
        target_include_directories(ThreeJsRuntimeCore PUBLIC "${GE_JSC_INCLUDE_DIR}")
    endif()
    target_link_libraries(ThreeJsRuntimeCore
        PUBLIC
            Engine
            ${GE_JSC_FRAMEWORK}
            nlohmann_json::nlohmann_json)
else()
    target_link_libraries(ThreeJsRuntimeCore
        PUBLIC
            Engine
            qjs
            nlohmann_json::nlohmann_json)
endif()
if(APPLE AND NOT IOS)
    find_library(GE_OPENGL_FRAMEWORK OpenGL REQUIRED)
    find_library(GE_IMAGEIO_FRAMEWORK ImageIO REQUIRED)
    find_library(GE_COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
    find_library(GE_COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    target_compile_definitions(ThreeJsRuntimeCore PUBLIC GL_SILENCE_DEPRECATION=1)
    target_link_libraries(ThreeJsRuntimeCore PUBLIC
        ${GE_OPENGL_FRAMEWORK}
        ${GE_IMAGEIO_FRAMEWORK}
        ${GE_COREGRAPHICS_FRAMEWORK}
        ${GE_COREFOUNDATION_FRAMEWORK})
elseif(WIN32 OR UNIX)
    find_package(glfw3 CONFIG QUIET)
    if(TARGET glfw)
        target_compile_definitions(ThreeJsRuntimeCore PUBLIC GE_THREEJS_HAS_GLFW_GL=1)
        target_link_libraries(ThreeJsRuntimeCore PUBLIC glfw)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(ThreeJsRuntimeCore PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_ThreeJsRuntime
        PACKAGE threejs-runtime
        MODULE_NAME ThreejsRuntime
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_link_libraries(GePkgModule_ThreeJsRuntime PRIVATE ThreeJsRuntimeCore)

    add_executable(ThreeJsStandaloneHost
        Host/main.cpp)
    set_target_properties(ThreeJsStandaloneHost PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Packages/threejs-runtime")
    target_compile_features(ThreeJsStandaloneHost PRIVATE cxx_std_20)
    target_link_libraries(ThreeJsStandaloneHost PRIVATE
        ThreeJsStandaloneHostLib
        ThreeJsRuntimeCore)
    ge_set_output_app(ThreeJsStandaloneHost "ThreeJsStandaloneHost")
    ge_stage_runtime_dependencies(ThreeJsStandaloneHost)
    if(APPLE AND _ge_use_jsc)
        add_custom_command(TARGET ThreeJsStandaloneHost POST_BUILD
            COMMAND codesign -f -s - --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/cmake/AllowJit.entitlements" "$<TARGET_FILE:ThreeJsStandaloneHost>"
            COMMENT "Signing ThreeJsStandaloneHost with allow-jit entitlement for JavaScriptCore JIT"
            VERBATIM)
    endif()
endif()

if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(ThreeJsRuntimeTests
        Tests/ThreeJsBatchingTests.cpp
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
    if(APPLE AND _ge_use_jsc)
        add_custom_command(TARGET ThreeJsRuntimeTests POST_BUILD
            COMMAND codesign -f -s - --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/cmake/AllowJit.entitlements" "$<TARGET_FILE:ThreeJsRuntimeTests>"
            COMMENT "Signing ThreeJsRuntimeTests with allow-jit entitlement for JavaScriptCore JIT"
            VERBATIM)
    endif()
    add_dependencies(ThreeJsRuntimeTests StageTestAssets)
    add_test(NAME ThreeJsRuntimeTests COMMAND $<TARGET_FILE:ThreeJsRuntimeTests>)
endif()
