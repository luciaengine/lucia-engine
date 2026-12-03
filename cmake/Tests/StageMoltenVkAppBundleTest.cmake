if(NOT DEFINED SCRIPT OR NOT DEFINED WORK)
  message(FATAL_ERROR "StageMoltenVkAppBundleTest requires SCRIPT and WORK")
endif()

set(_prefix "${WORK}/package prefix")
set(_exe "${WORK}/Demo.app/Contents/MacOS/Demo")
set(_manifest "${_prefix}/etc/vulkan/icd.d/MoltenVK_icd.json")
set(_library "${_prefix}/lib/libMoltenVK.dylib")
file(WRITE "${_exe}" "")
file(WRITE "${_library}" "driver fixture")
file(WRITE "${_manifest}" [=[{
  "file_format_version": "1.0.1",
  "ICD": {
    "library_path": "../../../lib/libMoltenVK.dylib",
    "api_version": "1.4.0",
    "is_portability_driver": true
  }
}]=])
execute_process(COMMAND "${CMAKE_COMMAND}" "-DGE_APP_EXE=${_exe}" "-DGE_MOLTENVK_SOURCE_LIB=${_library}"
  -P "${SCRIPT}" COMMAND_ERROR_IS_FATAL ANY)
file(READ "${WORK}/Demo.app/Contents/Resources/vulkan/icd.d/MoltenVK_icd.json" actual)
file(READ "${_manifest}" source)
string(JSON expected SET "${source}" ICD library_path "\"./libMoltenVK.dylib\"")
string(JSON equal EQUAL "${expected}" "${actual}")
if(NOT equal)
  message(FATAL_ERROR "Staged ICD must preserve driver metadata: ${actual}")
endif()
