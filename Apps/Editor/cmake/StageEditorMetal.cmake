# Tracing pipelines can take tens of seconds to specialize on first use.
# Build the native libraries and pipelines before signing the editor. Development
# builds without the offline compiler keep the runtime fallback.
set(GE_EDITOR_METAL_ARCHITECTURE "native" CACHE STRING
    "Editor pipeline target: native, a Metal GPU architecture, all for distribution, or off")
set(_ge_metal_work "${CMAKE_BINARY_DIR}/EditorMetal/$<CONFIG>")
set(_ge_metal_dir "${CMAKE_BINARY_DIR}/bin/$<CONFIG>/Apps/Editor/Editor.app/Contents/Resources/EditorMetal")
set(_ge_metal_files "${_ge_metal_dir}/MetalLibraries.bin" "${_ge_metal_dir}/MetalPipelines.metallib")
execute_process(COMMAND xcrun -sdk macosx metal-tt -version
    RESULT_VARIABLE _ge_metal_tt OUTPUT_VARIABLE _ge_metal_version ERROR_QUIET)
file(GENERATE OUTPUT "${_ge_metal_work}/Settings.txt"
    CONTENT "${GE_EDITOR_METAL_ARCHITECTURE} ${_ge_metal_tt} ${_ge_metal_version} ${CMAKE_OSX_DEPLOYMENT_TARGET} ${CMAKE_OSX_SYSROOT} ${RENDERING_BUILD_METAL}\n")

if(RENDERING_BUILD_METAL AND TARGET CompileShaderPkgs AND _ge_metal_tt EQUAL 0 AND GE_EDITOR_METAL_ARCHITECTURE)
    set(_ge_metal_source "${CMAKE_SOURCE_DIR}/Tools/MetalEditorCook/MetalEditorCook.cpp")
    add_executable(MetalEditorCook "${_ge_metal_source}")
    set_target_properties(MetalEditorCook PROPERTIES FOLDER "Tools")
    target_compile_features(MetalEditorCook PRIVATE cxx_std_20)
    set(_ge_trace_dir "${CMAKE_SOURCE_DIR}/Engine/Source/Engine/Rendering")
    target_include_directories(MetalEditorCook PRIVATE "${_ge_trace_dir}")
    target_include_directories(MetalEditorCook SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/ThirdParty/metal-cpp")
    target_link_libraries(MetalEditorCook PRIVATE Engine "-framework Metal" "-framework Foundation" objc)
    ge_set_output_tools(MetalEditorCook)
    ge_stage_runtime_dependencies(MetalEditorCook)

    # Put the small kernel first for the compiler's architecture probe. Track
    # the translation and layout inputs without recooking on every engine link.
    set(_ge_metal_inputs)
    foreach(_stage IN ITEMS cache_decay wf_prep wf_resolve wf_raygen_direct_opaque wf_raygen_direct
        wf_diffuse_opaque wf_diffuse wf_glossy_opaque wf_glossy wf_delta env_cdf denoise)
        list(APPEND _ge_metal_inputs "${CMAKE_BINARY_DIR}/Shaders/path_trace_${_stage}.shaderpkg")
    endforeach()
    list(APPEND _ge_metal_inputs "${CMAKE_BINARY_DIR}/Shaders/path_trace.shaderpkg")
    set(_ge_rendering "${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering")
    add_custom_command(OUTPUT ${_ge_metal_files}
        COMMAND MetalEditorCook "${_ge_metal_work}" "${_ge_metal_dir}" "${GE_EDITOR_METAL_ARCHITECTURE}" ${_ge_metal_inputs}
        DEPENDS ${_ge_metal_inputs} "${_ge_metal_source}" "${_ge_metal_work}/Settings.txt"
            "${_ge_trace_dir}/TextureService.cpp" "${_ge_trace_dir}/PathTracingSpecialization.h"
            "${_ge_rendering}/Include/Rendering/ShaderCache/MetalLibraryArchive.h"
            "${_ge_rendering}/Source/Materials/MaterialBuilder.cpp"
            "${_ge_rendering}/Source/ShaderCache/ShaderStage/ShaderStageRecord.cpp"
            "${_ge_rendering}/Source/ShaderCache/MetalLibraryArchive.cpp"
            "${_ge_rendering}/Source/Metal/MetalLibraryBake.cpp"
            "${_ge_rendering}/Source/Metal/MetalShaderTranslator.cpp"
            "${_ge_rendering}/Source/Metal/MetalPipeline/MetalPipelineArchiveBake.cpp"
            "${_ge_rendering}/Source/Metal/MetalPipeline/MetalPipelineRecord.cpp"
        COMMENT "Compiling native editor path tracing pipelines"
        VERBATIM)
    add_custom_target(StageEditorMetal DEPENDS ${_ge_metal_files})
    add_dependencies(StageEditorMetal CompileShaderPkgs)
else()
    if(GE_EDITOR_METAL_ARCHITECTURE STREQUAL "all" AND RENDERING_BUILD_METAL)
        message(FATAL_ERROR "The distribution editor requires compiled shaders and the offline Metal toolchain.")
    endif()
    # Disabling the cooker must also retire archives in an existing bundle.
    add_custom_command(OUTPUT "${_ge_metal_work}/Disabled.stamp"
        COMMAND "${CMAKE_COMMAND}" -E rm -f ${_ge_metal_files}
        COMMAND "${CMAKE_COMMAND}" -E touch "${_ge_metal_work}/Disabled.stamp"
        DEPENDS "${_ge_metal_work}/Settings.txt" VERBATIM)
    set(_ge_metal_files "${_ge_metal_work}/Disabled.stamp")
    add_custom_target(StageEditorMetal DEPENDS ${_ge_metal_files})
endif()
set_target_properties(StageEditorMetal PROPERTIES FOLDER "Apps/Editor")
add_dependencies(Editor StageEditorMetal)
set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS ${_ge_metal_files})
