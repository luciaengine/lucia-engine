include_guard(GLOBAL)

function(ge_stage_browser_shader_compiler target)
    set(glue "${GE_WEB_SHADER_COMPILER_DIR}/editor-compiler.js")
    target_link_options(${target} PRIVATE "SHELL:--extern-pre-js '${glue}'")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${glue}")
    foreach(tool glslc.wasm spirv-opt.wasm naga-browser.wasm)
        set(asset "${GE_WEB_SHADER_COMPILER_DIR}/${tool}")
        target_link_options(${target} PRIVATE "SHELL:--preload-file '${asset}@/WebShaderCompiler/${tool}'")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${asset}")
    endforeach()
endfunction()

# The Worker path loads the folder over HTTP: WorkerShaderCompiles resolves worker.mjs relative to
# the module script (Platform::Web::LocateBesideModule), so the folder must sit beside the module in
# the served tree. The preload assets above live in MEMFS instead.
function(ge_stage_browser_compiler_folder target)
    set(files worker.mjs compiler.mjs spirv.mjs glslc.mjs glslc.wasm spirv-opt.mjs spirv-opt.wasm
        naga-browser.wasm)
    set(sources)
    foreach(file ${files})
        list(APPEND sources "${GE_WEB_SHADER_COMPILER_DIR}/${file}")
    endforeach()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>/opengine-core-shader-compiler
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${sources}
            $<TARGET_FILE_DIR:${target}>/opengine-core-shader-compiler
        COMMENT "Staging the browser shader compiler beside ${target}")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${sources})
endfunction()
