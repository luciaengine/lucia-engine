# Mimalloc.cmake
#
# Wires mimalloc (with its official override feature) into Release builds of the
# host executables (Editor and Player) only. Engine, EditorSDK, GameEngine.Native,
# package modules, and test executables must never link mimalloc directly so every
# desktop platform routes allocations through one process-wide allocator instance
# without conflicting with Debug/DebugFast allocation hooks or sanitizers.

function(ge_enable_release_mimalloc target_name)
    set(_ge_mimalloc_bootstrap "${CMAKE_SOURCE_DIR}/Engine/Modules/Memory/Source/MimallocBootstrap.cpp")
    target_sources(${target_name} PRIVATE "${_ge_mimalloc_bootstrap}")
    set_source_files_properties("${_ge_mimalloc_bootstrap}"
        TARGET_DIRECTORY ${target_name}
        PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    target_include_directories(${target_name} PRIVATE "${CMAKE_SOURCE_DIR}/Engine/Modules/Memory/Include")

    if(ENABLE_MIMALLOC AND NOT EMSCRIPTEN AND NOT GE_MOBILE AND NOT ENABLE_ASAN AND NOT ENABLE_TSAN)
        find_package(mimalloc CONFIG REQUIRED)
        if(TARGET mimalloc)
            set(_ge_mimalloc_target mimalloc)
        elseif(TARGET mimalloc-static)
            set(_ge_mimalloc_target mimalloc-static)
        else()
            message(FATAL_ERROR "Mimalloc.cmake: find_package(mimalloc) succeeded but neither 'mimalloc' nor 'mimalloc-static' target exists")
        endif()

        # Link in Release only so Debug/DebugFast/RelWithDebInfo keep the system allocator
        # and GE_DEBUG_INSTRUMENTATION allocation hooks remain uncontested.
        target_link_libraries(${target_name} PRIVATE "$<$<CONFIG:Release>:${_ge_mimalloc_target}>")
        target_compile_definitions(${target_name} PRIVATE "GE_ENABLE_MIMALLOC=$<IF:$<CONFIG:Release>,1,0>")
    else()
        target_compile_definitions(${target_name} PRIVATE GE_ENABLE_MIMALLOC=0)
    endif()
endfunction()
