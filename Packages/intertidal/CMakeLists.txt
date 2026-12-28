# Standalone Intertidal Water package (MIT-licensed jeantimex/Intertidal WGSL shaders on wgpu-native).
if(EMSCRIPTEN OR GE_MOBILE)
    return()
endif()

find_path(GE_INTERTIDAL_WGPU_INCLUDE_DIR NAMES webgpu/webgpu.h)
find_library(GE_INTERTIDAL_WGPU_LIBRARY NAMES wgpu_native)

set(_intertidal_core_sources
    Native/IntertidalSettings.cpp
    Native/IntertidalSettings.h
    Native/IntertidalWaves.cpp
    Native/IntertidalWaves.h
    Native/IntertidalCamera.cpp
    Native/IntertidalCamera.h
    Native/IntertidalPace.cpp
    Native/IntertidalPace.h
    Native/IntertidalGpu.cpp
    Native/IntertidalGpu.h
    Native/IntertidalRockVolume.cpp
    Native/IntertidalRockVolume.h
    Native/IntertidalSim.cpp
    Native/IntertidalSim.h
    Native/IntertidalRenderer.cpp
    Native/IntertidalRenderer.h
    Native/IntertidalSession.cpp
    Native/IntertidalSession.h
    Native/IntertidalRenderFeature.cpp
    Native/IntertidalRenderFeature.h
    Native/IntertidalSystem.cpp
    Native/IntertidalSystem.h)

set(_intertidal_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_intertidal_scene_hdr "${_intertidal_gen_dir}/IntertidalSceneShaders.inl")
if(GLSLC_EXECUTABLE)
    set(_intertidal_vert_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_scene_composite.vert")
    set(_intertidal_frag_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_scene_composite.frag")
    set(_intertidal_ocean_vert_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_ocean_surface.vert")
    set(_intertidal_ocean_frag_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_ocean_surface.frag")
    set(_intertidal_uw_vert_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_ocean_underwater.vert")
    set(_intertidal_uw_frag_src "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/Scene/intertidal_ocean_underwater.frag")
    set(_intertidal_vert_spv "${_intertidal_gen_dir}/intertidal_scene_composite.vert.spv")
    set(_intertidal_frag_spv "${_intertidal_gen_dir}/intertidal_scene_composite.frag.spv")
    set(_intertidal_ocean_vert_spv "${_intertidal_gen_dir}/intertidal_ocean_surface.vert.spv")
    set(_intertidal_ocean_frag_spv "${_intertidal_gen_dir}/intertidal_ocean_surface.frag.spv")
    set(_intertidal_uw_vert_spv "${_intertidal_gen_dir}/intertidal_ocean_underwater.vert.spv")
    set(_intertidal_uw_frag_spv "${_intertidal_gen_dir}/intertidal_ocean_underwater.frag.spv")
    add_custom_command(
        OUTPUT
            "${_intertidal_vert_spv}" "${_intertidal_frag_spv}"
            "${_intertidal_ocean_vert_spv}" "${_intertidal_ocean_frag_spv}"
            "${_intertidal_uw_vert_spv}" "${_intertidal_uw_frag_spv}"
            "${_intertidal_scene_hdr}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_intertidal_gen_dir}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=vert --target-env=vulkan1.2 -O -o "${_intertidal_vert_spv}" "${_intertidal_vert_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=frag --target-env=vulkan1.2 -O -o "${_intertidal_frag_spv}" "${_intertidal_frag_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=vert --target-env=vulkan1.2 -O -o "${_intertidal_ocean_vert_spv}" "${_intertidal_ocean_vert_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=frag --target-env=vulkan1.2 -O -o "${_intertidal_ocean_frag_spv}" "${_intertidal_ocean_frag_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=vert --target-env=vulkan1.2 -O -o "${_intertidal_uw_vert_spv}" "${_intertidal_uw_vert_src}"
        COMMAND "${GLSLC_EXECUTABLE}" -fshader-stage=frag --target-env=vulkan1.2 -O -o "${_intertidal_uw_frag_spv}" "${_intertidal_uw_frag_src}"
        COMMAND "${CMAKE_COMMAND}"
            -DVERT_SPV=${_intertidal_vert_spv}
            -DFRAG_SPV=${_intertidal_frag_spv}
            -DOCEAN_VERT_SPV=${_intertidal_ocean_vert_spv}
            -DOCEAN_FRAG_SPV=${_intertidal_ocean_frag_spv}
            -DUNDERWATER_VERT_SPV=${_intertidal_uw_vert_spv}
            -DUNDERWATER_FRAG_SPV=${_intertidal_uw_frag_spv}
            -DOUT_HEADER=${_intertidal_scene_hdr}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
        DEPENDS
            "${_intertidal_vert_src}"
            "${_intertidal_frag_src}"
            "${_intertidal_ocean_vert_src}"
            "${_intertidal_ocean_frag_src}"
            "${_intertidal_uw_vert_src}"
            "${_intertidal_uw_frag_src}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
            "${GLSLC_EXECUTABLE}"
        COMMENT "Compiling and embedding Intertidal scene and ocean SPIR-V shaders"
        VERBATIM)
    add_custom_target(IntertidalSceneShaders DEPENDS "${_intertidal_scene_hdr}")
    set(_intertidal_has_scene_shaders 1)
else()
    set(_intertidal_has_scene_shaders 0)
    message(WARNING "Packages/intertidal: glslc not found; 3D scene composite disabled.")
endif()

add_library(IntertidalCore STATIC ${_intertidal_core_sources})
set_target_properties(IntertidalCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/intertidal")
target_compile_features(IntertidalCore PUBLIC cxx_std_20)
target_include_directories(IntertidalCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Native")
target_include_directories(IntertidalCore PRIVATE "${_intertidal_gen_dir}")
target_link_libraries(IntertidalCore PUBLIC Engine)
target_compile_definitions(IntertidalCore PUBLIC
    GE_INTERTIDAL_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders"
    GE_INTERTIDAL_HAS_SCENE_SHADERS=${_intertidal_has_scene_shaders})
if(TARGET IntertidalSceneShaders)
    add_dependencies(IntertidalCore IntertidalSceneShaders)
endif()
if(GE_INTERTIDAL_WGPU_INCLUDE_DIR AND GE_INTERTIDAL_WGPU_LIBRARY)
    target_compile_definitions(IntertidalCore PUBLIC GE_INTERTIDAL_HAS_WGPU=1)
    target_include_directories(IntertidalCore PUBLIC "${GE_INTERTIDAL_WGPU_INCLUDE_DIR}")
    target_link_libraries(IntertidalCore PUBLIC "${GE_INTERTIDAL_WGPU_LIBRARY}")
    if(WIN32)
        target_link_libraries(IntertidalCore PUBLIC ntdll userenv ws2_32)
    endif()
else()
    message(STATUS "Packages/intertidal: wgpu-native not found; building CPU-only stub.")
endif()
if(MSVC)
    target_compile_options(IntertidalCore PRIVATE /W4)
else()
    target_compile_options(IntertidalCore PRIVATE -Wall -Wextra)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_Intertidal
        PACKAGE intertidal
        MODULE_NAME Intertidal
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_compile_definitions(GePkgModule_Intertidal PRIVATE
        GE_INTERTIDAL_SHADERS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders"
        GE_INTERTIDAL_HAS_SCENE_SHADERS=${_intertidal_has_scene_shaders})
    target_include_directories(GePkgModule_Intertidal PRIVATE "${_intertidal_gen_dir}")
    if(TARGET IntertidalSceneShaders)
        add_dependencies(GePkgModule_Intertidal IntertidalSceneShaders)
    endif()
    if(GE_INTERTIDAL_WGPU_INCLUDE_DIR AND GE_INTERTIDAL_WGPU_LIBRARY)
        target_compile_definitions(GePkgModule_Intertidal PRIVATE GE_INTERTIDAL_HAS_WGPU=1)
        target_include_directories(GePkgModule_Intertidal PRIVATE "${GE_INTERTIDAL_WGPU_INCLUDE_DIR}")
        target_link_libraries(GePkgModule_Intertidal PRIVATE "${GE_INTERTIDAL_WGPU_LIBRARY}")
        if(WIN32)
            target_link_libraries(GePkgModule_Intertidal PRIVATE ntdll userenv ws2_32)
        endif()
    endif()
    if(MSVC)
        target_compile_options(GePkgModule_Intertidal PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_Intertidal PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_IntertidalEditor
        PACKAGE intertidal
        MODULE_NAME Intertidal.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(GePkgModule_IntertidalEditor PRIVATE IntertidalCore)
    if(MSVC)
        target_compile_options(GePkgModule_IntertidalEditor PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_IntertidalEditor PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(IntertidalTests
        Tests/IntertidalTests.cpp
        Native/IntertidalSceneSchema.cpp)
    set_target_properties(IntertidalTests PROPERTIES
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Tests/Packages")
    target_compile_features(IntertidalTests PRIVATE cxx_std_20)
    target_include_directories(IntertidalTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(IntertidalTests PRIVATE
        Engine
        IntertidalCore
        GTest::gtest
        GTest::gtest_main)
    if(MSVC)
        target_compile_options(IntertidalTests PRIVATE /W4)
    else()
        target_compile_options(IntertidalTests PRIVATE -Wall -Wextra)
    endif()
    ge_set_output_tests(IntertidalTests)
    ge_stage_runtime_dependencies(IntertidalTests)
    add_dependencies(IntertidalTests StageTestAssets)
    add_test(NAME IntertidalTests COMMAND $<TARGET_FILE:IntertidalTests>)
endif()
