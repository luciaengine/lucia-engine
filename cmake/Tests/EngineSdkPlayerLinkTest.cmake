# Usage: cmake -DSDK=<staged SDK dir> -DGENERATOR=<gen> -DCONFIG=<config> [-DMAKE_PROGRAM=<prog>] -DWORK=<dir> -P <this>
# Covered: the exported Player template configures and links SDK/lib/<CONFIG> with GAMEENGINE_VCPKG_INSTALLED unset;
# vcpkg headers come from SDK/vcpkg-include and Engine carries every vcpkg dependency.
foreach(_required SDK GENERATOR CONFIG WORK)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "EngineSdkPlayerLinkTest.cmake: SDK, GENERATOR, CONFIG and WORK are required")
    endif()
endforeach()

# GeneratedCMakeLists.txt.in defines only CMake's standard four configurations
# (PlayerBuildConfig.h). DebugFast shares Release's CRT flavor, so a DebugFast
# run compiles the Player in Release while linking SDK/lib/DebugFast.
if(CONFIG STREQUAL "DebugFast")
    set(_player_config "Release")
elseif(CONFIG STREQUAL "Debug" OR CONFIG STREQUAL "Release"
       OR CONFIG STREQUAL "RelWithDebInfo" OR CONFIG STREQUAL "MinSizeRel")
    set(_player_config "${CONFIG}")
else()
    message(FATAL_ERROR
        "EngineSdkPlayerLinkTest: unsupported CONFIG '${CONFIG}' "
        "(expected DebugFast, Debug, Release, RelWithDebInfo, or MinSizeRel)")
endif()

if(NOT EXISTS "${SDK}/templates/Player/GeneratedCMakeLists.txt.in")
    message(FATAL_ERROR "EngineSdkPlayerLinkTest: no Player template in '${SDK}/templates/Player'; build the Editor first")
endif()

if(NOT IS_DIRECTORY "${SDK}/lib/${CONFIG}")
    message(FATAL_ERROR
        "EngineSdkPlayerLinkTest: no staged SDK libraries for configuration '${CONFIG}' "
        "in '${SDK}/lib/${CONFIG}'; build the Editor in '${CONFIG}' first")
endif()

set(_make_program_arg "")
if(DEFINED MAKE_PROGRAM AND NOT "${MAKE_PROGRAM}" STREQUAL "")
    set(_make_program_arg "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

# On Linux the Player links against a copy of the SDK whose libEngine.so has no RUNPATH. A build tree's
# or a package's RUNPATH would resolve libEngine.so's dependencies and hide a missing -rpath-link. Links
# in WORK, the copy's parent, stand in for the Editor folder that -rpath-link names.
set(_sdk "${SDK}")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_sdk "${WORK}/sdk")
    file(COPY "${SDK}/" DESTINATION "${_sdk}")
    set(_engine_library "${_sdk}/lib/${CONFIG}/libEngine.so")
    if(NOT EXISTS "${_engine_library}")
        message(FATAL_ERROR "EngineSdkPlayerLinkTest: no libEngine.so under '${SDK}/lib/${CONFIG}'")
    endif()
    file(RPATH_REMOVE FILE "${_engine_library}")
    file(READ_ELF "${_engine_library}" RPATH _rpath RUNPATH _runpath)
    if(NOT "${_rpath}${_runpath}" STREQUAL "")
        message(FATAL_ERROR "EngineSdkPlayerLinkTest: '${_engine_library}' still searches '${_rpath}${_runpath}'")
    endif()
    get_filename_component(_editor_dir "${SDK}/.." ABSOLUTE)
    file(GLOB _editor_libraries "${_editor_dir}/*.so" "${_editor_dir}/*.so.*")
    foreach(_library IN LISTS _editor_libraries)
        get_filename_component(_name "${_library}" NAME)
        file(CREATE_LINK "${_library}" "${WORK}/${_name}" SYMBOLIC)
    endforeach()
endif()

set(_template_dir "${_sdk}/templates/Player")
file(STRINGS "${_template_dir}/DesktopSources.txt" _player_sources REGEX "^[^#].*[.]cpp$")
set(GE_DISCOVERED_SOURCES "")
foreach(_source IN LISTS _player_sources)
    string(APPEND GE_DISCOVERED_SOURCES "    \"${_template_dir}/${_source}\"\n")
endforeach()
# GameEngine::Engine makes a game store narrow literals as UTF-8 on any system code page: a universal
# character name compiles to its UTF-8 bytes, or the Player does not build.
file(WRITE "${WORK}/src/Utf8LiteralProbe.cpp" [=[
static_assert(sizeof("\U000000E9") == 3 && "\U000000E9"[0] == '\xC3' && "\U000000E9"[1] == '\xA9',
              "GameEngine::Engine does not make narrow literals UTF-8");
]=])
# The log macros use __VA_OPT__: GameEngine::Engine gives a game the preprocessor options that they need.
file(WRITE "${WORK}/src/LogMacroProbe.cpp" [=[
#include "Logger/LogChannel.h"
namespace SdkLinkProbe { GE_LOG_CHANNEL(ProbeLog, "SdkLinkProbe", Info) }
void SdkLinkProbeLogEveryForm(int count)
{
    GE_LOG(SdkLinkProbe::ProbeLog, Info, "no arguments");
    GE_LOG(SdkLinkProbe::ProbeLog, Warning, "{} arguments", count);
    LOG_INFO("no arguments");
    LOG_WARNING("{} of {} arguments", count, count);
}
]=])
# A UI control header reaches the text headers, which include <hb.h> from vcpkg-include/harfbuzz:
# GameEngine::Engine gives a game every include folder that the SDK manifest gives a native module.
file(WRITE "${WORK}/src/UiControlHeaderProbe.cpp" [=[
#include "UI/Controls/ProgressBar.h"
]=])
# GameEngine::Engine gives game code the engine's GLM clip-space depth range [0,1]. Without it,
# glm::perspective and glm::ortho in an exported game give a different result than in the editor.
file(WRITE "${WORK}/src/GlmDepthRangeProbe.cpp" [=[
#if !defined(GLM_FORCE_DEPTH_ZERO_TO_ONE)
#error "GameEngine::Engine does not give game code GLM_FORCE_DEPTH_ZERO_TO_ONE"
#endif
]=])
foreach(_probe IN ITEMS Utf8LiteralProbe.cpp LogMacroProbe.cpp UiControlHeaderProbe.cpp GlmDepthRangeProbe.cpp)
    string(APPEND GE_DISCOVERED_SOURCES "    \"${WORK}/src/${_probe}\"\n")
endforeach()
set(GE_GAME_NAME "SdkLinkProbe")
set(GE_FILE_SAFE_GAME_NAME "SdkLinkProbe")
set(GE_SDK_CMAKE_DIR "${_sdk}/cmake")
set(GE_USER_INCLUDE_DIRS "\"${_template_dir}\"")
set(GE_APP_ICON_SECTION "")
configure_file("${_template_dir}/GeneratedCMakeLists.txt.in" "${WORK}/CMakeLists.txt" @ONLY)

# Link the test run's own staged SDK configuration so sibling config folders
# cannot hide or break symbols; build the Player in its matching CRT configuration.
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}" -B "${WORK}/build" -G "${GENERATOR}" ${_make_program_arg}
            "-DGameEngine_DIR=${_sdk}/cmake"
            "-DGAMEENGINE_BUILD_CONFIG=${CONFIG}"
            "-DCMAKE_BUILD_TYPE=${_player_config}"
    RESULT_VARIABLE _configure_result
    OUTPUT_VARIABLE _configure_output
    ERROR_VARIABLE _configure_output)
if(NOT _configure_result EQUAL 0)
    message(FATAL_ERROR "EngineSdkPlayerLinkTest: the Player did not configure without "
                        "GAMEENGINE_VCPKG_INSTALLED:\n${_configure_output}")
endif()

if(NOT EXISTS "${WORK}/build/GameEngineLinkConfig.txt")
    message(FATAL_ERROR
        "EngineSdkPlayerLinkTest: configure did not write '${WORK}/build/GameEngineLinkConfig.txt'")
endif()
file(READ "${WORK}/build/GameEngineLinkConfig.txt" _selected_config)
string(STRIP "${_selected_config}" _selected_config)
if(NOT _selected_config STREQUAL "${CONFIG}")
    message(FATAL_ERROR
        "EngineSdkPlayerLinkTest: configure selected SDK configuration '${_selected_config}', "
        "expected '${CONFIG}' (SDK '${SDK}')")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${WORK}/build" --config "${_player_config}"
    RESULT_VARIABLE _build_result
    OUTPUT_VARIABLE _build_output
    ERROR_VARIABLE _build_output)
if(NOT _build_result EQUAL 0)
    message(FATAL_ERROR "EngineSdkPlayerLinkTest: the Player did not link without "
                        "GAMEENGINE_VCPKG_INSTALLED:\n${_build_output}")
endif()

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    file(READ_ELF "${WORK}/build/Player" RPATH _rpath RUNPATH _runpath)
    if(NOT "${_rpath}" STREQUAL "\$ORIGIN" OR _runpath)
        message(FATAL_ERROR "EngineSdkPlayerLinkTest: the Player searches '${_rpath}${_runpath}' for its "
                            "libraries; a packaged game carries them beside the executable (\$ORIGIN)")
    endif()
    set(_package "${WORK}/exported game")
    execute_process(COMMAND "${CMAKE_COMMAND}" --install "${WORK}/build" --config Release --prefix "${_package}"
                    COMMAND_ERROR_IS_FATAL ANY)
    foreach(_runtime Player libEngine.so libGameEngine.Native.so)
        if(NOT EXISTS "${_package}/${_runtime}")
            message(FATAL_ERROR "Linux Player export is missing '${_runtime}'")
        endif()
    endforeach()
    file(GLOB _host_runtime "${_package}/ld-linux*.so*" "${_package}/libc.so*")
    if(_host_runtime)
        message(FATAL_ERROR "Linux Player export includes host glibc: ${_host_runtime}")
    endif()

    file(READ "${WORK}/build/GameEngineLinkConfig.txt" _config)
    file(GLOB _libraries "${_package}/*.so" "${_package}/*.so.*")
    foreach(_library IN LISTS _libraries)
        get_filename_component(_name "${_library}" NAME)
        foreach(_source_dir IN ITEMS "${_sdk}/lib/${_config}" "${_editor_dir}")
            if(EXISTS "${_source_dir}/${_name}")
                file(SHA256 "${_source_dir}/${_name}" _expected)
                file(SHA256 "${_library}" _actual)
                if(NOT _actual STREQUAL _expected)
                    message(FATAL_ERROR "Linux export staged a different '${_name}' than '${_source_dir}/${_name}'")
                endif()
                break()
            endif()
        endforeach()
    endforeach()

    set(_relocated "${WORK}/relocated game")
    file(RENAME "${_package}" "${_relocated}")
    file(REMOVE_RECURSE "${_sdk}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=LD_LIBRARY_PATH LD_TRACE_LOADED_OBJECTS=1
                            "${_relocated}/Player"
                    OUTPUT_VARIABLE _imports COMMAND_ERROR_IS_FATAL ANY)
    if(_imports MATCHES "not found" OR NOT _imports MATCHES "libEngine[.]so =>")
        message(FATAL_ERROR "Relocated Player failed to resolve its packaged libraries:\n${_imports}")
    endif()
    string(REPLACE "\n" ";" _import_lines "${_imports}")
    foreach(_line IN LISTS _import_lines)
        if(_line MATCHES "^[ \t]*([^ ]+) => (.+) [(]")
            set(_packaged_import "${_relocated}/${CMAKE_MATCH_1}")
            if(EXISTS "${_packaged_import}" AND NOT CMAKE_MATCH_2 STREQUAL _packaged_import)
                message(FATAL_ERROR "Expected '${_packaged_import}' but the loader reported '${_line}'")
            endif()
        endif()
    endforeach()
endif()

file(REMOVE_RECURSE "${WORK}")
message(STATUS "EngineSdkPlayerLinkTest: passed (SDK libs: ${_selected_config}, Player config: ${_player_config})")
