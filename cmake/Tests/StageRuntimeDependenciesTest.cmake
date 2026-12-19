# Contract test for cmake/StageRuntimeDependencies.cmake, run by ctest as
#   cmake -DSCRIPT=<staging script> -DWORK=<scratch dir> -DGENERATOR=<generator> -P <this file>
# The staging step keeps the module that it scans: a file of the same name in a search dir never replaces it.
if(NOT DEFINED SCRIPT OR NOT DEFINED WORK)
    message(FATAL_ERROR "StageRuntimeDependenciesTest.cmake: SCRIPT and WORK are required")
endif()

set(_dest "${WORK}/dest")
set(_output "${WORK}/output")
set(_module "${_dest}/StagedModule.dll")

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${_dest}" "${_output}")

# The scanner follows imports only. A copy of cmake.exe does not import the
# fixture DLL, so build a real pair and give the staged copies different bytes.
file(WRITE "${WORK}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.25)
project(StagingFixture LANGUAGES CXX)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/output/$<0:>")
add_library(StagedDependency SHARED dependency.cpp)
add_library(StagedModule SHARED module.cpp)
target_link_libraries(StagedModule PRIVATE StagedDependency)
]=])
file(WRITE "${WORK}/dependency.cpp" "__declspec(dllexport) int Value() { return 1; }\n")
file(WRITE "${WORK}/module.cpp" [=[
__declspec(dllimport) int Value();
__declspec(dllexport) int ReadValue() { return Value(); }
]=])
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${WORK}" -B "${WORK}/build"
                -G "${GENERATOR}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK}/build" COMMAND_ERROR_IS_FATAL ANY)
file(COPY_FILE "${_output}/StagedModule.dll" "${_module}")
file(APPEND "${_output}/StagedModule.dll" "an older link of the module")
file(SHA256 "${_module}" _fresh_hash)

set(_dependency "${_dest}/StagedDependency.dll")
file(COPY_FILE "${_output}/StagedDependency.dll" "${_dependency}")
file(APPEND "${_output}/StagedDependency.dll" "a newer link of the dependency")
file(SHA256 "${_output}/StagedDependency.dll" _dependency_hash)

execute_process(
    COMMAND ${CMAKE_COMMAND}
        "-DGE_RUNTIME_DEPS_EXECUTABLE=${_module}"
        "-DGE_RUNTIME_DEPS_DEST_DIR=${_dest}"
        "-DGE_RUNTIME_DEPS_SEARCH_DIRS=${_output}"
        "-DGE_RUNTIME_DEPS_LOCK_DIR=${WORK}/locks"
        -P ${SCRIPT}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "the staging script failed (${_rc}):\n${_out}${_err}")
endif()

file(SHA256 "${_module}" _staged_hash)
if(NOT _staged_hash STREQUAL _fresh_hash)
    message(FATAL_ERROR
        "the staging step replaced the module that it scans with the older file of the same name in "
        "${_output}; the module must keep its fresh link")
endif()

file(SHA256 "${_dependency}" _refreshed_hash)
if(NOT _refreshed_hash STREQUAL _dependency_hash)
    message(FATAL_ERROR "the staging step did not refresh StagedDependency.dll from ${_output}")
endif()
