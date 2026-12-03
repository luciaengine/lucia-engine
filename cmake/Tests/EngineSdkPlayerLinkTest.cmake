# Contract test for the SDK's generated GameEngineConfig.cmake, run by ctest as
#   cmake -DSDK=<staged SDK dir> -DGENERATOR=<generator> -DWORK=<scratch> -P <this file>
# Covered: the Player an export compiles (the SDK's own template and sources)
# configures and links against the staged SDK with GAMEENGINE_VCPKG_INSTALLED
# unset, as an editor outside its build tree exports it. The vcpkg headers come
# from the SDK's staged vcpkg-include; Engine.dll carries every vcpkg dependency.
foreach(_required SDK GENERATOR WORK)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "EngineSdkPlayerLinkTest.cmake: SDK, GENERATOR and WORK are required")
    endif()
endforeach()

if(NOT EXISTS "${SDK}/templates/Player/GeneratedCMakeLists.txt.in")
    message(FATAL_ERROR "EngineSdkPlayerLinkTest: no Player template in '${SDK}/templates/Player'; build the Editor first")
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
    file(GLOB _engine_libraries "${_sdk}/lib/*/libEngine.so")
    if(NOT _engine_libraries)
        message(FATAL_ERROR "EngineSdkPlayerLinkTest: no libEngine.so under '${SDK}/lib'")
    endif()
    foreach(_library IN LISTS _engine_libraries)
        file(RPATH_REMOVE FILE "${_library}")
        file(READ_ELF "${_library}" RPATH _rpath RUNPATH _runpath)
        if(NOT "${_rpath}${_runpath}" STREQUAL "")
            message(FATAL_ERROR "EngineSdkPlayerLinkTest: '${_library}' still searches '${_rpath}${_runpath}'")
        endif()
    endforeach()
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
set(GE_GAME_NAME "SdkLinkProbe")
set(GE_SDK_CMAKE_DIR "${_sdk}/cmake")
set(GE_USER_INCLUDE_DIRS "\"${_template_dir}\"")
set(GE_APP_ICON_SECTION "")
configure_file("${_template_dir}/GeneratedCMakeLists.txt.in" "${WORK}/CMakeLists.txt" @ONLY)

# Release, the configuration a shipped game builds in; the SDK picks the staged
# libs of the matching CRT flavor.
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${WORK}" -B "${WORK}/build" -G "${GENERATOR}"
            "-DGameEngine_DIR=${_sdk}/cmake" -DGAMEENGINE_BUILD_CONFIG=Release -DCMAKE_BUILD_TYPE=Release
    RESULT_VARIABLE _configure_result
    OUTPUT_VARIABLE _configure_output
    ERROR_VARIABLE _configure_output)
if(NOT _configure_result EQUAL 0)
    message(FATAL_ERROR "EngineSdkPlayerLinkTest: the Player did not configure without "
                        "GAMEENGINE_VCPKG_INSTALLED:\n${_configure_output}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${WORK}/build" --config Release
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
message(STATUS "EngineSdkPlayerLinkTest: passed")
