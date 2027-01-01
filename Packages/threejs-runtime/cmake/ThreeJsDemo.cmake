# Build the demo in the binary tree. The installed editor only needs the JS
# files, never npm, a writable project, or access to the build machine.
find_program(GE_NPM_EXECUTABLE NAMES npm.cmd npm)
if(NOT GE_NPM_EXECUTABLE)
    message(WARNING "npm unavailable. The built-in Three.js demo will not be packaged.")
    return()
endif()

set(_demo_source "${CMAKE_SOURCE_DIR}/Apps/WebLibrary")
set(_demo_work "${CMAKE_CURRENT_BINARY_DIR}/ThreeJsDemo/$<CONFIG>")
set(_demo_bundle "${_demo_work}/bundle")
set(_demo_install "$<TARGET_FILE_DIR:Editor>/Tools/ThreeJsDemo")
if(APPLE)
    set(_demo_install "$<TARGET_FILE_DIR:Editor>/../Resources/Tools/ThreeJsDemo")
endif()

set(_demo_manifests "${_demo_source}/ts/package.json" "${_demo_source}/ts/package-lock.json")
add_custom_command(
    OUTPUT "${_demo_work}/installed.stamp"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_demo_work}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_demo_manifests} "${_demo_work}"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${_demo_work}" "${GE_NPM_EXECUTABLE}" ci
        --ignore-scripts --include=dev --no-audit --no-fund --prefer-offline
    COMMAND "${CMAKE_COMMAND}" -E touch "${_demo_work}/installed.stamp"
    DEPENDS ${_demo_manifests}
    COMMENT "Installing pinned Three.js demo build dependencies"
    VERBATIM)

file(GLOB_RECURSE _demo_sources CONFIGURE_DEPENDS "${_demo_source}/ts/src/*.ts")
set(_demo_config "${_demo_source}/ts/tsconfig.json" "${_demo_source}/ts/tsconfig.build.json")
list(APPEND _demo_config "${_demo_source}/ts/lucia.d.ts" "${_demo_source}/ts/components.d.ts" "${_demo_source}/ts/three-webgpu.d.ts")
set(_demo_entry "${_demo_source}/examples/three/main.js")
add_custom_command(
    OUTPUT "${_demo_work}/built.stamp"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${_demo_work}/src" "${_demo_work}/dist" "${_demo_bundle}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_demo_source}/ts/src" "${_demo_work}/src"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_demo_config} "${_demo_work}"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${_demo_work}" "${GE_NPM_EXECUTABLE}" exec --offline --
        tsc -p tsconfig.build.json --sourceMap false
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_demo_work}/dist/src" "${_demo_bundle}/web"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_demo_work}/node_modules/three" "${_demo_bundle}/three"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_demo_entry}" "${_demo_bundle}/main.js"
    COMMAND "${CMAKE_COMMAND}" -E touch "${_demo_work}/built.stamp"
    DEPENDS "${_demo_work}/installed.stamp" ${_demo_sources} ${_demo_config} "${_demo_entry}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Building the offline Three.js demo and web runtime"
    VERBATIM)

add_custom_target(ThreeJsDemo DEPENDS "${_demo_work}/built.stamp")
add_dependencies(Editor ThreeJsDemo)
set_property(TARGET Editor APPEND PROPERTY LINK_DEPENDS "${_demo_work}/built.stamp")
add_custom_command(TARGET Editor POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_demo_bundle}" "${_demo_install}"
    COMMENT "Staging the built-in Three.js demo"
    VERBATIM)
