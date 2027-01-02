# Glowing Plankton package (MIT-licensed Aureliengmz/Glowing-plankton ported to native Vulkan/RenderGraph).
if(EMSCRIPTEN OR GE_MOBILE)
    return()
endif()

if(NOT GLSLC_EXECUTABLE)
    message(STATUS "Packages/glowing-plankton: glslc not found; skipping Glowing Plankton package.")
    return()
endif()

set(_gp_shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders")
set(_gp_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_gp_spv_dir "${_gp_gen_dir}/spv")
set(_gp_shader_hdr "${_gp_gen_dir}/GlowingPlanktonShaders.inl")

set(_gp_shader_pairs
    "kFullscreenVertSpv=gp_fullscreen.vert"
    "kSpecFragSpv=gp_spec.frag"
    "kFftFragSpv=gp_fft.frag"
    "kResolveFragSpv=gp_resolve.frag"
    "kRlowFragSpv=gp_rlow.frag"
    "kRippleFragSpv=gp_ripple.frag"
    "kRipnFragSpv=gp_ripn.frag"
    "kAdvFragSpv=gp_adv.frag"
    "kDivFragSpv=gp_div.frag"
    "kJacFragSpv=gp_jac.frag"
    "kGradFragSpv=gp_grad.frag"
    "kPlkFragSpv=gp_plk.frag"
    "kPartFragSpv=gp_part.frag"
    "kSkyBakeFragSpv=gp_skybake.frag"
    "kRockVertSpv=gp_rock.vert"
    "kRockFragSpv=gp_rock.frag"
    "kWaterFragSpv=gp_water.frag"
    "kStarVertSpv=gp_star.vert"
    "kStarFragSpv=gp_star.frag"
    "kPartDVertSpv=gp_partd.vert"
    "kPartDFragSpv=gp_partd.frag"
    "kDropVertSpv=gp_drop.vert"
    "kDropFragSpv=gp_drop.frag"
    "kDownFragSpv=gp_down.frag"
    "kUpFragSpv=gp_up.frag"
    "kCompositeVertSpv=gp_composite.vert"
    "kCompositeFragSpv=gp_composite.frag")

set(_gp_spv_outputs "")
set(_gp_compile_cmds "")
foreach(_pair IN LISTS _gp_shader_pairs)
    string(REPLACE "=" ";" _parts "${_pair}")
    list(GET _parts 1 _src_name)
    set(_src_path "${_gp_shader_dir}/${_src_name}")
    set(_out_spv "${_gp_spv_dir}/${_src_name}.spv")
    list(APPEND _gp_spv_outputs "${_out_spv}")
    list(APPEND _gp_compile_cmds
        COMMAND "${GLSLC_EXECUTABLE}" -I "${_gp_shader_dir}" --target-env=vulkan1.2 -O -o "${_out_spv}" "${_src_path}")
endforeach()

set(_gp_shader_deps
    "${_gp_shader_dir}/gp_common.glsl"
    "${_gp_shader_dir}/gp_sky.glsl"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
    "${GLSLC_EXECUTABLE}")
foreach(_pair IN LISTS _gp_shader_pairs)
    string(REPLACE "=" ";" _parts "${_pair}")
    list(GET _parts 1 _src_name)
    list(APPEND _gp_shader_deps "${_gp_shader_dir}/${_src_name}")
endforeach()

add_custom_command(
    OUTPUT ${_gp_spv_outputs} "${_gp_shader_hdr}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gp_spv_dir}"
    ${_gp_compile_cmds}
    COMMAND "${CMAKE_COMMAND}"
        "-DSHADER_LIST=${_gp_shader_pairs}"
        "-DSPV_DIR=${_gp_spv_dir}"
        "-DOUT_HEADER=${_gp_shader_hdr}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedSpv.cmake"
    DEPENDS ${_gp_shader_deps}
    COMMENT "Compiling and embedding Glowing Plankton Vulkan SPIR-V shaders"
    VERBATIM)
add_custom_target(GlowingPlanktonShaders DEPENDS "${_gp_shader_hdr}")

add_library(GlowingPlanktonCore STATIC
    Native/GlowingPlanktonAssets.cpp
    Native/GlowingPlanktonAssets.h
    Native/GlowingPlanktonAudio.cpp
    Native/GlowingPlanktonAudio.h
    Native/GlowingPlanktonComponent.h
    Native/GlowingPlanktonSim.cpp
    Native/GlowingPlanktonSim.h
    Native/GlowingPlanktonSceneSchema.cpp
    Native/GlowingPlanktonSceneSchema.h)
set_target_properties(GlowingPlanktonCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    UNITY_BUILD OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/glowing-plankton")
target_compile_features(GlowingPlanktonCore PUBLIC cxx_std_20)
target_include_directories(GlowingPlanktonCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Native")
target_link_libraries(GlowingPlanktonCore PUBLIC Engine)
target_compile_definitions(GlowingPlanktonCore PUBLIC
    GE_GLOWING_PLANKTON_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Data")
if(MSVC)
    target_compile_options(GlowingPlanktonCore PRIVATE /W4)
else()
    target_compile_options(GlowingPlanktonCore PRIVATE -Wall -Wextra)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_GlowingPlankton
        PACKAGE glowing-plankton
        MODULE_NAME GlowingPlankton
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_include_directories(GePkgModule_GlowingPlankton PRIVATE "${_gp_gen_dir}")
    target_compile_definitions(GePkgModule_GlowingPlankton PRIVATE
        GE_GLOWING_PLANKTON_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Assets/Data")
    add_dependencies(GePkgModule_GlowingPlankton GlowingPlanktonShaders)
    if(MSVC)
        target_compile_options(GePkgModule_GlowingPlankton PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_GlowingPlankton PRIVATE -Wall -Wextra)
    endif()
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_GlowingPlanktonEditor
        PACKAGE glowing-plankton
        MODULE_NAME GlowingPlankton.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    if(MSVC)
        target_compile_options(GePkgModule_GlowingPlanktonEditor PRIVATE /W4)
    else()
        target_compile_options(GePkgModule_GlowingPlanktonEditor PRIVATE -Wall -Wextra)
    endif()
endif()

function(glowing_plankton_stage_on_change)
    if(TARGET Editor)
        set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS
            "$<TARGET_FILE:GePkgModule_GlowingPlankton>" "$<TARGET_FILE:GePkgModule_GlowingPlanktonEditor>")
    endif()
    if(TARGET Player)
        set_property(TARGET Player APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:GePkgModule_GlowingPlankton>")
    endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL glowing_plankton_stage_on_change)

if(BUILD_TESTING AND (GTest_FOUND OR TARGET GTest::gtest))
    find_package(GTest REQUIRED)
    add_executable(GlowingPlanktonTests
        Tests/GlowingPlanktonTests.cpp)
    set_target_properties(GlowingPlanktonTests PROPERTIES
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Tests/Packages")
    target_compile_features(GlowingPlanktonTests PRIVATE cxx_std_20)
    target_include_directories(GlowingPlanktonTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Engine/Tests"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(GlowingPlanktonTests PRIVATE
        Engine
        GlowingPlanktonCore
        GTest::gtest
        GTest::gtest_main)
    if(MSVC)
        target_compile_options(GlowingPlanktonTests PRIVATE /W4)
    else()
        target_compile_options(GlowingPlanktonTests PRIVATE -Wall -Wextra)
    endif()
    ge_set_output_tests(GlowingPlanktonTests)
    ge_stage_runtime_dependencies(GlowingPlanktonTests)
    add_dependencies(GlowingPlanktonTests StageTestAssets)
    add_test(NAME GlowingPlanktonTests COMMAND $<TARGET_FILE:GlowingPlanktonTests>)
endif()
