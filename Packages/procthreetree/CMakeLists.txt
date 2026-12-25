# ProcThreeTree (TreeGen Studio) package.
# Desktop builds run a hybrid backend: verbatim treegen-native (C++23) + treegen_pbr fast path
# with the vendored ProcThreeTree JS bundle (via ThreeJsRuntimeCore) for Studio-only features.
# Web (Emscripten) and mobile builds run pure C++23 treegen-native + treegen_pbr with zero JS VM.
find_package(nlohmann_json CONFIG REQUIRED)

# Verbatim SamG-Coder/treegen-native + treegen_pbr compiled as an isolated C++23 static target.
# Its public headers (treegen/treegen.h, treegen/pbr.h) are plain C so Lucia targets stay C++20.
file(GLOB_RECURSE PROCTHREETREE_NATIVE_SRC CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/pbr/src/*.cpp")
if(APPLE)
    # Apple libc++ gates floating-point std::from_chars(..., double&) on macOS 26.0+.
    # Keep upstream-native/src/table.cpp verbatim and use a C-locale strtod_l shim on Apple.
    list(FILTER PROCTHREETREE_NATIVE_SRC EXCLUDE REGEX "upstream-native/src/table\\.cpp$")
    list(APPEND PROCTHREETREE_NATIVE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/Core/TreeGenTableCompat.cpp")
endif()
add_library(ProcThreeTreeUpstreamNative STATIC ${PROCTHREETREE_NATIVE_SRC})
set_target_properties(ProcThreeTreeUpstreamNative PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/procthreetree")
target_compile_features(ProcThreeTreeUpstreamNative PRIVATE cxx_std_23)
target_include_directories(ProcThreeTreeUpstreamNative
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/pbr/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/pbr/src")
target_compile_definitions(ProcThreeTreeUpstreamNative PUBLIC TG_BUILD TG_PBR_BUILD)
if(MSVC)
    target_compile_options(ProcThreeTreeUpstreamNative PRIVATE /permissive- /utf-8 /fp:precise /bigobj /W3 /WX-)
else()
    target_compile_options(ProcThreeTreeUpstreamNative PRIVATE -ffp-contract=off -Wno-error)
endif()

add_library(ProcThreeTreeCore STATIC
    Core/ProcThreeTreeComponent.h
    Core/ProcThreeTreeDataStore.cpp
    Core/ProcThreeTreeNativeBackend.cpp
    Core/ProcThreeTreeNativeBackend.h
    Core/ProcThreeTreeRuntime.cpp
    Core/ProcThreeTreeRuntime.h
    Core/ProcThreeTreeRuntimeMaterials.cpp
    Core/ProcThreeTreeRuntimeMaterials.h
    Core/ProcThreeTreeSceneSchema.cpp
    Core/ProcThreeTreeSceneSchema.h
    Core/ProcThreeTreeThumbnails.h
    Core/ProcThreeTreeTypes.h)
set_target_properties(ProcThreeTreeCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    FOLDER "Packages/procthreetree")
target_compile_features(ProcThreeTreeCore PUBLIC cxx_std_20)
target_include_directories(ProcThreeTreeCore
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/Core")
target_compile_definitions(ProcThreeTreeCore PUBLIC
    GE_PROCTHREETREE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
target_link_libraries(ProcThreeTreeCore
    PUBLIC
        Engine
        nlohmann_json::nlohmann_json
    PRIVATE
        ProcThreeTreeUpstreamNative)

if(NOT EMSCRIPTEN AND NOT GE_MOBILE AND TARGET ThreeJsRuntimeCore)
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_HAS_JS_RUNTIME=1)
    target_include_directories(ProcThreeTreeCore PUBLIC "${CMAKE_SOURCE_DIR}/Packages/threejs-runtime")
    target_link_libraries(ProcThreeTreeCore PUBLIC ThreeJsRuntimeCore)
else()
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_HAS_JS_RUNTIME=0)
endif()

if(NOT EMSCRIPTEN AND (BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE)))
    ge_add_engine_package_module(GePkgModule_ProcThreeTree
        PACKAGE procthreetree
        MODULE_NAME ProcThreeTree
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Core")
    target_link_libraries(GePkgModule_ProcThreeTree PRIVATE ProcThreeTreeCore)
endif()

if(NOT EMSCRIPTEN AND BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(ProcThreeTreeTests
        Tests/ProcThreeTreeTests.cpp
        Native/ProcThreeTreeService.cpp)
    set_target_properties(ProcThreeTreeTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_compile_features(ProcThreeTreeTests PRIVATE cxx_std_20)
    target_include_directories(ProcThreeTreeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(ProcThreeTreeTests PRIVATE
        Engine
        ProcThreeTreeCore
        GTest::gtest
        GTest::gtest_main)
    ge_set_output_tests(ProcThreeTreeTests)
    ge_stage_runtime_dependencies(ProcThreeTreeTests)
    if(APPLE)
        find_library(GE_PTT_JSC_FRAMEWORK JavaScriptCore)
        if(GE_PTT_JSC_FRAMEWORK)
            add_custom_command(TARGET ProcThreeTreeTests POST_BUILD
                COMMAND codesign -f -s - --entitlements "${CMAKE_SOURCE_DIR}/Packages/threejs-runtime/cmake/AllowJit.entitlements" "$<TARGET_FILE:ProcThreeTreeTests>"
                COMMENT "Signing ProcThreeTreeTests with allow-jit entitlement for JavaScriptCore JIT"
                VERBATIM)
        endif()
    endif()
    add_dependencies(ProcThreeTreeTests StageTestAssets)
    add_test(NAME ProcThreeTreeTests COMMAND $<TARGET_FILE:ProcThreeTreeTests>)
endif()
