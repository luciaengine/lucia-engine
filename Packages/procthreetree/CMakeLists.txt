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
    # Keep upstream-native sources verbatim and use C-locale strtod_l shims on Apple.
    list(FILTER PROCTHREETREE_NATIVE_SRC EXCLUDE REGEX "upstream-native/src/table\\.cpp$")
    list(APPEND PROCTHREETREE_NATIVE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/Core/TreeGenTableCompat.cpp")

    set(_procthreetree_wild_plan_src "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/src/plants/wild_plan.cpp")
    set(_procthreetree_wild_plan_compat "${CMAKE_CURRENT_BINARY_DIR}/TreeGenWildPlanCompat.cpp")
    file(READ "${_procthreetree_wild_plan_src}" _procthreetree_wild_plan_text)
    string(FIND "${_procthreetree_wild_plan_text}" "std::from_chars(at, end, value)" _procthreetree_wp_pos)
    if(_procthreetree_wp_pos EQUAL -1)
        message(FATAL_ERROR "Expected std::from_chars(at, end, value) in ${_procthreetree_wild_plan_src}")
    endif()
    string(REPLACE "std::from_chars(at, end, value)"
                   "treegen_apple_compat::FromCharsDouble(at, end, value)"
                   _procthreetree_wild_plan_patched
                   "${_procthreetree_wild_plan_text}")
    set(_procthreetree_wild_plan_out "#include \"TreeGenAppleFromChars.hpp\"\n${_procthreetree_wild_plan_patched}")
    set(_procthreetree_wild_plan_write TRUE)
    if(EXISTS "${_procthreetree_wild_plan_compat}")
        file(READ "${_procthreetree_wild_plan_compat}" _procthreetree_wild_plan_existing)
        if(_procthreetree_wild_plan_existing STREQUAL _procthreetree_wild_plan_out)
            set(_procthreetree_wild_plan_write FALSE)
        endif()
    endif()
    if(_procthreetree_wild_plan_write)
        file(WRITE "${_procthreetree_wild_plan_compat}" "${_procthreetree_wild_plan_out}")
    endif()
    list(FILTER PROCTHREETREE_NATIVE_SRC EXCLUDE REGEX "upstream-native/src/plants/wild_plan\\.cpp$")
    list(APPEND PROCTHREETREE_NATIVE_SRC "${_procthreetree_wild_plan_compat}")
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
if(EMSCRIPTEN)
    # The C API catches missing optional recipe fields (e.g. "variant") and
    # returns TG_ERROR_NOT_FOUND. Without these handlers Emscripten unwinds
    # the preview worker instead. Keep catch instrumentation local to the two
    # translation units implementing the error-code boundary.
    set_property(SOURCE upstream-native/src/api.cpp upstream-native/pbr/src/api.cpp
        APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
    target_link_options(ProcThreeTreeUpstreamNative INTERFACE -fexceptions)
endif()
target_include_directories(ProcThreeTreeUpstreamNative
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/pbr/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/upstream-native/pbr/src")
if(APPLE)
    target_include_directories(ProcThreeTreeUpstreamNative PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Core")
endif()
target_compile_definitions(ProcThreeTreeUpstreamNative PUBLIC TG_BUILD TG_PBR_BUILD)
if(MSVC)
    target_compile_options(ProcThreeTreeUpstreamNative PRIVATE /permissive- /utf-8 /fp:precise /bigobj /W3 /WX-)
else()
    target_compile_options(ProcThreeTreeUpstreamNative PRIVATE -ffp-contract=off -Wno-error)
endif()

add_library(ProcThreeTreeCore STATIC
    Core/Stylized/AncientOak.cpp
    Core/Stylized/Canopy.cpp
    Core/Stylized/CherryGrove.cpp
    Core/Stylized/GiantSequoia.cpp
    Core/Stylized/FloweringCherry.cpp
    Core/Stylized/ConceptColor.h
    Core/Stylized/ConceptRules.h
    Core/Stylized/MaterialStudy.cpp
    Core/Stylized/MaterialStudy.h
    Core/Stylized/PlantLighting.cpp
    Core/Stylized/PlantBuilder.cpp
    Core/Stylized/PlantBuilder.h
    Core/Stylized/PlantCycle.h
    Core/Stylized/PlantIllustration.cpp
    Core/Stylized/PlantIllustration.h
    Core/Stylized/Rock.cpp
    Core/Stylized/Understory.cpp
    Core/Stylized/VegetationSheet.cpp
    Core/Stylized/Vegetation.cpp
    Core/Stylized/Vegetation.h
    Core/Stylized/VegetationPaint.cpp
    Core/Stylized/VegetationPaint.h
    Core/Stylized/VegetationStyle.cpp
    Core/ProcThreeTreeBranchWelder.cpp
    Core/ProcThreeTreeBranchWelder.h
    Core/ProcThreeTreeComponent.h
    Core/ProcThreeTreeDataStore.cpp
    Core/ProcThreeTreeGlbExporter.cpp
    Core/ProcThreeTreeGlbExporter.h
    Core/ProcThreeTreeMatsynth.cpp
    Core/ProcThreeTreeMatsynth.h
    Core/ProcThreeTreeMatsynthFFI.h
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
# Web exports resolve the catalog atlas under the preloaded /Packages mount.
if(EMSCRIPTEN)
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_SOURCE_ROOT="/")
else()
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
endif()
target_link_libraries(ProcThreeTreeCore
    PUBLIC
        Engine
        nlohmann_json::nlohmann_json
    PRIVATE
        Image
        Noise
        ProcThreeTreeUpstreamNative)

# Optional Rust matsynth-ffi static library (MPL-2.0, isolated under Rust/).
set(_procthreetree_has_matsynth OFF)
if(NOT EMSCRIPTEN AND NOT GE_MOBILE)
    find_program(GE_CARGO_EXECUTABLE cargo
        HINTS "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")
    if(GE_CARGO_EXECUTABLE)
        set(_matsynth_cargo_target_dir "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
        set(_matsynth_static_lib
            "${_matsynth_cargo_target_dir}/release/${CMAKE_STATIC_LIBRARY_PREFIX}matsynth_ffi${CMAKE_STATIC_LIBRARY_SUFFIX}")
        file(GLOB_RECURSE _matsynth_rust_sources CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/src/*.rs"
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/src/shaders/*.wgsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/presets/*.preset"
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/fits/*.calib"
            "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth-ffi/src/*.rs")
        add_custom_command(
            OUTPUT "${_matsynth_static_lib}"
            COMMAND "${GE_CARGO_EXECUTABLE}" build --release --package matsynth-ffi
                    --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                    --target-dir "${_matsynth_cargo_target_dir}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.lock"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/Cargo.toml"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth/build.rs"
                    "${CMAKE_CURRENT_SOURCE_DIR}/Rust/matsynth-ffi/Cargo.toml"
                    ${_matsynth_rust_sources}
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Rust"
            COMMENT "Building Rust matsynth-ffi static library"
            VERBATIM)
        add_custom_target(MatsynthFFIBuild DEPENDS "${_matsynth_static_lib}")

        add_library(MatsynthFFI STATIC IMPORTED GLOBAL)
        set_target_properties(MatsynthFFI PROPERTIES
            IMPORTED_LOCATION "${_matsynth_static_lib}")
        if(WIN32)
            set_target_properties(MatsynthFFI PROPERTIES
                INTERFACE_LINK_LIBRARIES "ws2_32;userenv;bcrypt;ntdll;advapi32;synchronization")
        elseif(UNIX AND NOT APPLE)
            set_target_properties(MatsynthFFI PROPERTIES
                INTERFACE_LINK_LIBRARIES "pthread;dl;m")
        endif()
        add_dependencies(ProcThreeTreeCore MatsynthFFIBuild)
        target_link_libraries(ProcThreeTreeCore PRIVATE MatsynthFFI)
        set(_procthreetree_has_matsynth ON)
    else()
        message(STATUS "Packages/procthreetree: cargo not found; building without Matsynth Rust FFI backend.")
    endif()
endif()
if(_procthreetree_has_matsynth)
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_HAS_MATSYNTH=1)
else()
    target_compile_definitions(ProcThreeTreeCore PUBLIC GE_PROCTHREETREE_HAS_MATSYNTH=0)
endif()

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
        MODULE_NAME Procthreetree
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Core")
    target_link_libraries(GePkgModule_ProcThreeTree PRIVATE ProcThreeTreeCore)
endif()

if(NOT EMSCRIPTEN AND BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    add_executable(ProcThreeTreeTests
        Tests/ProcThreeTreeTests.cpp
        Tests/StylizedVegetationTests.cpp
        Native/ProcThreeTreeService.cpp)
    set_target_properties(ProcThreeTreeTests PROPERTIES
        UNITY_BUILD OFF
        FOLDER "Tests/Packages")
    target_compile_features(ProcThreeTreeTests PRIVATE cxx_std_20)
    target_include_directories(ProcThreeTreeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Native" "${CMAKE_SOURCE_DIR}/Tests")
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
