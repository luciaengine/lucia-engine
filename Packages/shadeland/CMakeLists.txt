if(NOT GLSLC_EXECUTABLE)
    message(STATUS "Shadeland desktop module requires glslc")
    return()
endif()
find_program(GE_NODE_EXECUTABLE NAMES node nodejs)
if(NOT GE_NODE_EXECUTABLE)
    message(STATUS "Shadeland desktop module requires Node.js at build time. Skipping the module.")
    return()
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
file(GLOB_RECURSE island_scripts CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.js")
find_program(SHADELAND_CROSS NAMES spirv-cross HINTS
    "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/spirv-cross"
    "${_VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/spirv-cross"
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/spirv-cross"
    "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/spirv-cross" REQUIRED)
set(cooked "${CMAKE_CURRENT_BINARY_DIR}")
set(island_shaders "${CMAKE_SOURCE_DIR}/Engine/Modules/Rendering/Shaders")
add_custom_command(OUTPUT "${cooked}/Island.json" "${cooked}/Island.bin" "${cooked}/Composite.inl"
    COMMAND "${GLSLC_EXECUTABLE}" -O -o Vertex.spv "${CMAKE_CURRENT_SOURCE_DIR}/Composite.vert"
    COMMAND "${GLSLC_EXECUTABLE}" -I "${island_shaders}" -MD -MT "${cooked}/Island.json" -MF Composite.d -O -o Fragment.spv "${CMAKE_CURRENT_SOURCE_DIR}/Composite.frag"
    COMMAND "${GE_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Cook/IslandAssets.mjs" "${cooked}/gl"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Cook/Compile.py" "${cooked}" "${GLSLC_EXECUTABLE}" "${SHADELAND_CROSS}" "${island_shaders}"
    DEPFILE "${cooked}/Composite.d"
    DEPENDS "${island_shaders}/Includes/octahedral_normal.glsl" ${island_scripts} Cook/IslandAssets.mjs Cook/InlandWater.mjs Cook/Compile.py Composite.vert Composite.frag Resolve.frag VERBATIM)
add_custom_target(ShadelandAssets DEPENDS "${cooked}/Island.json" "${cooked}/Island.bin" "${cooked}/Composite.inl")

if(BUILD_EDITOR OR BUILD_PLAYER)
    ge_add_engine_package_module(GePkgModule_Shadeland PACKAGE shadeland MODULE_NAME Shadeland
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native" KIND runtime PREBUILT_SUBDIR Binaries/Runtime)
    target_include_directories(GePkgModule_Shadeland PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    # Game export copies the native library on its own. Carry its materials
    # and geometry with it, including when a project changes mount aliases.
    if(WIN32)
        add_custom_command(OUTPUT "${cooked}/IslandData.rc"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Cook/Pack.py" --rc "${cooked}"
            DEPENDS "${cooked}/Island.bin" "${cooked}/Island.json" Cook/Pack.py VERBATIM)
        add_custom_target(ShadelandNativeData DEPENDS "${cooked}/IslandData.rc")
        set_source_files_properties("${cooked}/IslandData.rc" PROPERTIES
            GENERATED TRUE
            OBJECT_DEPENDS "${cooked}/Island.json;${cooked}/Island.bin")
        target_sources(GePkgModule_Shadeland PRIVATE "${cooked}/IslandData.rc")
        target_compile_definitions(GePkgModule_Shadeland PRIVATE GE_SHADELAND_WIN32_RCDATA=1)
    else()
        add_custom_command(OUTPUT "${cooked}/IslandData.inl"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Cook/Pack.py" "${cooked}"
            DEPENDS "${cooked}/Island.bin" "${cooked}/Island.json" Cook/Pack.py VERBATIM)
        add_custom_target(ShadelandNativeData DEPENDS "${cooked}/IslandData.inl")
    endif()
    add_dependencies(ShadelandNativeData ShadelandAssets)
    add_dependencies(GePkgModule_Shadeland ShadelandNativeData)
endif()
if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_ShadelandEditor PACKAGE shadeland MODULE_NAME Shadeland.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor" KIND editor PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
endif()

# The host stages package binaries and data in its post-link step. A module
# rebuild alone would leave the previous shaders and geometry in the app.
function(shadeland_stage_on_change)
    if(TARGET Editor)
        set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS
            "$<TARGET_FILE:GePkgModule_Shadeland>" "$<TARGET_FILE:GePkgModule_ShadelandEditor>")
    endif()
    if(TARGET Player)
        set_property(TARGET Player APPEND PROPERTY LINK_DEPENDS "$<TARGET_FILE:GePkgModule_Shadeland>")
    endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL shadeland_stage_on_change)

# The original WebGL bridge only runs in reference comparison tests.
if(BUILD_TESTING AND TARGET ThreeJsRuntimeCore)
    set(embedded "${cooked}/Island.inl")
    add_custom_command(OUTPUT "${embedded}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py" "${embedded}" Vertex.spv Fragment.spv
        DEPENDS ${island_scripts} embed.py ShadelandAssets VERBATIM)
    find_package(GTest REQUIRED)
    add_executable(ShadelandTests Tests/ShadelandTests.cpp Tests/IslandSession.cpp "${embedded}" Native/IslandScene.cpp)
    target_include_directories(ShadelandTests PRIVATE Native "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(ShadelandTests PRIVATE ThreeJsRuntimeCore GTest::gtest_main)
    ge_set_output_tests(ShadelandTests)
    ge_stage_runtime_dependencies(ShadelandTests)
    add_dependencies(ShadelandTests ShadelandAssets StageTestAssets)
    add_test(NAME ShadelandTests COMMAND $<TARGET_FILE:ShadelandTests>)
endif()
