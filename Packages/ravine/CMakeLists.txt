# Standalone Ravine Procedural Gorge package (MIT-licensed Rust + wgpu 30 + 41 WGSL shaders).
if(EMSCRIPTEN OR GE_MOBILE)
    return()
endif()

find_program(GE_CARGO_EXECUTABLE cargo
    HINTS "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")

set(_ravine_has_rust OFF)
if(GE_CARGO_EXECUTABLE)
    set(_ravine_cargo_target_dir "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
    set(_ravine_static_lib
        "${_ravine_cargo_target_dir}/release/${CMAKE_STATIC_LIBRARY_PREFIX}ravine_ffi${CMAKE_STATIC_LIBRARY_SUFFIX}")
    file(GLOB_RECURSE _ravine_rust_sources CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Rust/ravine/src/*.rs"
        "${CMAKE_CURRENT_SOURCE_DIR}/Rust/ravine/shaders/*.wgsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/Rust/ravine-ffi/src/*.rs")
    add_custom_command(
        OUTPUT "${_ravine_static_lib}"
        COMMAND "${GE_CARGO_EXECUTABLE}" build --release --package ravine-ffi
                --manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                --target-dir "${_ravine_cargo_target_dir}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.toml"
                "${CMAKE_CURRENT_SOURCE_DIR}/Rust/Cargo.lock"
                "${CMAKE_CURRENT_SOURCE_DIR}/Rust/ravine/Cargo.toml"
                "${CMAKE_CURRENT_SOURCE_DIR}/Rust/ravine-ffi/Cargo.toml"
                ${_ravine_rust_sources}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Rust"
        COMMENT "Building Rust ravine-ffi static library"
        VERBATIM)
    add_custom_target(RavineFFIBuild DEPENDS "${_ravine_static_lib}")

    add_library(RavineFFI STATIC IMPORTED GLOBAL)
    set_target_properties(RavineFFI PROPERTIES
        IMPORTED_LOCATION "${_ravine_static_lib}")
    if(APPLE)
        set_target_properties(RavineFFI PROPERTIES
            INTERFACE_LINK_LIBRARIES
            "-framework Metal;-framework QuartzCore;-framework Foundation;-framework CoreGraphics;-framework AppKit;-framework IOSurface")
    elseif(WIN32)
        set_target_properties(RavineFFI PROPERTIES
            INTERFACE_LINK_LIBRARIES "ws2_32;userenv;bcrypt;ntdll;advapi32;d3d12;dxgi;d3dcompiler;gdi32;user32;ole32")
    elseif(UNIX)
        set_target_properties(RavineFFI PROPERTIES
            INTERFACE_LINK_LIBRARIES "pthread;dl;m")
    endif()
    set(_ravine_has_rust ON)
else()
    message(STATUS "Packages/ravine: cargo not found; building Ravine module without Rust FFI backend.")
endif()

set(_ravine_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_ravine_scene_hdr "${_ravine_gen_dir}/RavineSceneShaders.inl")
if(GLSLC_EXECUTABLE)
    set(_ravine_vert_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/ravine_scene_composite.vert")
    set(_ravine_frag_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/ravine_scene_composite.frag")
    set(_ravine_vert_spv "${_ravine_gen_dir}/ravine_scene_composite.vert.spv")
    set(_ravine_frag_spv "${_ravine_gen_dir}/ravine_scene_composite.frag.spv")
    add_custom_command(
        OUTPUT "${_ravine_vert_spv}" "${_ravine_frag_spv}" "${_ravine_scene_hdr}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ravine_gen_dir}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=vert --target-env=vulkan1.2 -O -o "${_ravine_vert_spv}" "${_ravine_vert_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=frag --target-env=vulkan1.2 -O -o "${_ravine_frag_spv}" "${_ravine_frag_src}"
        COMMAND "${CMAKE_COMMAND}"
            -DVERT_SPV=${_ravine_vert_spv}
            -DFRAG_SPV=${_ravine_frag_spv}
            -DOUT_HEADER=${_ravine_scene_hdr}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
        DEPENDS
            "${_ravine_vert_src}"
            "${_ravine_frag_src}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
            "${GLSLC_EXECUTABLE}"
        COMMENT "Compiling and embedding Ravine scene composite SPIR-V shaders"
        VERBATIM)
    add_custom_target(RavineSceneShaders DEPENDS "${_ravine_scene_hdr}")
    set(_ravine_has_scene_shaders 1)
else()
    set(_ravine_has_scene_shaders 0)
    message(WARNING "Packages/ravine: glslc not found; 3D scene composite disabled.")
endif()

add_library(RavineCore STATIC
    Native/RavineCamera.cpp
    Native/RavineCamera.h
    Native/RavineComponent.h
    Native/RavineFfi.h
    Native/RavineRenderFeature.cpp
    Native/RavineRenderFeature.h
    Native/RavineSceneSchema.cpp
    Native/RavineSceneSchema.h
    Native/RavineSession.cpp
    Native/RavineSession.h
    Native/RavineSystem.cpp
    Native/RavineSystem.h)
set_target_properties(RavineCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/ravine")
target_compile_features(RavineCore PUBLIC cxx_std_20)
target_include_directories(RavineCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Native")
target_include_directories(RavineCore PRIVATE "${_ravine_gen_dir}")
target_link_libraries(RavineCore PUBLIC Engine)
target_compile_definitions(RavineCore PUBLIC GE_RAVINE_HAS_SCENE_SHADERS=${_ravine_has_scene_shaders})
if(TARGET RavineSceneShaders)
    add_dependencies(RavineCore RavineSceneShaders)
endif()
if(_ravine_has_rust)
    add_dependencies(RavineCore RavineFFIBuild)
    target_link_libraries(RavineCore PRIVATE RavineFFI)
    target_compile_definitions(RavineCore PUBLIC GE_RAVINE_HAS_RUST=1)
else()
    target_compile_definitions(RavineCore PUBLIC GE_RAVINE_HAS_RUST=0)
endif()
if(MSVC)
    target_compile_options(RavineCore PRIVATE /W4)
else()
    target_compile_options(RavineCore PRIVATE -Wall -Wextra)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_Ravine
        PACKAGE ravine
        MODULE_NAME Ravine
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_compile_definitions(GePkgModule_Ravine PRIVATE GE_RAVINE_HAS_SCENE_SHADERS=${_ravine_has_scene_shaders})
    target_include_directories(GePkgModule_Ravine PRIVATE "${_ravine_gen_dir}")
    if(TARGET RavineSceneShaders)
        add_dependencies(GePkgModule_Ravine RavineSceneShaders)
    endif()
    if(_ravine_has_rust)
        add_dependencies(GePkgModule_Ravine RavineFFIBuild)
        target_link_libraries(GePkgModule_Ravine PRIVATE RavineFFI)
        target_compile_definitions(GePkgModule_Ravine PRIVATE GE_RAVINE_HAS_RUST=1)
    else()
        target_compile_definitions(GePkgModule_Ravine PRIVATE GE_RAVINE_HAS_RUST=0)
    endif()
    if(MSVC)
        target_compile_options(GePkgModule_Ravine PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_Ravine PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_RavineEditor
        PACKAGE ravine
        MODULE_NAME Ravine.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(GePkgModule_RavineEditor PRIVATE RavineCore)
    if(MSVC)
        target_compile_options(GePkgModule_RavineEditor PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_RavineEditor PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(RavineTests Tests/RavineTests.cpp)
    set_target_properties(RavineTests PROPERTIES
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Tests/Packages")
    target_compile_features(RavineTests PRIVATE cxx_std_20)
    target_include_directories(RavineTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(RavineTests PRIVATE
        Engine
        RavineCore
        GTest::gtest
        GTest::gtest_main)
    if(MSVC)
        target_compile_options(RavineTests PRIVATE /W4)
    else()
        target_compile_options(RavineTests PRIVATE -Wall -Wextra)
    endif()
    ge_set_output_tests(RavineTests)
    ge_stage_runtime_dependencies(RavineTests)
    add_dependencies(RavineTests StageTestAssets)
    add_test(NAME RavineTests COMMAND $<TARGET_FILE:RavineTests>)
endif()
