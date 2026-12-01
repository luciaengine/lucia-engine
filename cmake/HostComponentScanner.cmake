# The ComponentScanner for the build host, built inside a cross-compiling tree
# whose target binaries the host cannot run and has no emulator for (Android,
# iOS). The Engine's code generation runs it.

# Builds the host scanner during configure and sets ${outVar} to the executable.
# The scanner's sources are configure dependencies: an edit reconfigures, which
# rebuilds the scanner, and the new executable re-runs every command that
# depends on it.
function(ge_build_host_component_scanner outVar)
    set(sourceDir "${CMAKE_SOURCE_DIR}/Tools/ComponentScanner")
    set(hostDir "${CMAKE_BINARY_DIR}/HostTools/ComponentScanner")
    set(scanner "${hostDir}/bin/ComponentScanner")
    if(CMAKE_HOST_WIN32)
        string(APPEND scanner ".exe")
    endif()
    file(GLOB sources CONFIGURE_DEPENDS
        "${sourceDir}/*.cpp" "${sourceDir}/*.h" "${sourceDir}/CMakeLists.txt")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${sources}
        "${CMAKE_SOURCE_DIR}/Engine/Modules/Types/Include/Types/Fnv1a.h"
        "${CMAKE_SOURCE_DIR}/Engine/Modules/Types/Include/Types/ParseNumber.h")

    # The cross build's environment names the target SDK and compilers. The
    # host build must resolve its own.
    set(hostEnvironment ${CMAKE_COMMAND} -E env --unset=SDKROOT --unset=IPHONEOS_DEPLOYMENT_TARGET
        --unset=CC --unset=CXX --unset=CFLAGS --unset=CXXFLAGS --unset=LDFLAGS)
    set(hostArguments
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${hostDir}/bin"
        "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE=${hostDir}/bin")
    if(CMAKE_HOST_APPLE)
        list(APPEND hostArguments -DCMAKE_OSX_SYSROOT=macosx)
    endif()

    execute_process(
        COMMAND ${hostEnvironment} ${CMAKE_COMMAND} -S "${sourceDir}" -B "${hostDir}" ${hostArguments}
        COMMAND_ERROR_IS_FATAL ANY
        OUTPUT_QUIET)
    execute_process(
        COMMAND ${hostEnvironment} ${CMAKE_COMMAND} --build "${hostDir}" --config Release --target ComponentScanner
        COMMAND_ERROR_IS_FATAL ANY
        OUTPUT_QUIET)
    if(NOT EXISTS "${scanner}")
        message(FATAL_ERROR
            "The host ComponentScanner build did not produce ${scanner}. "
            "Build Tools/ComponentScanner for this machine and pass it as GE_COMPONENT_SCANNER_EXECUTABLE.")
    endif()
    message(STATUS "Built the host ComponentScanner for codegen: ${scanner}")
    set(${outVar} "${scanner}" PARENT_SCOPE)
endfunction()
