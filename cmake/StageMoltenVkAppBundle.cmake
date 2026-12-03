# StageMoltenVkAppBundle.cmake
#
# Build-time helper to stage MoltenVK into a macOS .app bundle so Vulkan works
# when launched from Finder/Dock (clean environment).
#
# Required (via -D on cmake -P):
# - GE_APP_EXE: full path to Contents/MacOS/<exe>
#
# Optional:
# - GE_REQUIRE_MOLTENVK: ON/OFF (default ON) - fail if MoltenVK cannot be found
# - GE_MOLTENVK_VERBOSE: ON/OFF (default OFF)
# - GE_MOLTENVK_SOURCE_LIB: explicit libMoltenVK.dylib to stage before auto-detected copies
# - GE_MOLTENVK_SOURCE_ICD: explicit MoltenVK_icd.json to use as the source manifest
# - VCPKG_INSTALLED_DIR / VCPKG_TARGET_TRIPLET: passed through when available
#

if(NOT APPLE)
  return()
endif()

if(NOT DEFINED GE_APP_EXE OR GE_APP_EXE STREQUAL "")
  message(FATAL_ERROR "StageMoltenVkAppBundle: GE_APP_EXE must be set (path to Contents/MacOS/<exe>)")
endif()
if(NOT EXISTS "${GE_APP_EXE}")
  message(FATAL_ERROR "StageMoltenVkAppBundle: executable not found: ${GE_APP_EXE}")
endif()

set(_require ON)
if(DEFINED GE_REQUIRE_MOLTENVK)
  set(_require "${GE_REQUIRE_MOLTENVK}")
endif()
set(_verbose OFF)
if(DEFINED GE_MOLTENVK_VERBOSE)
  set(_verbose "${GE_MOLTENVK_VERBOSE}")
endif()

get_filename_component(_macos_dir "${GE_APP_EXE}" DIRECTORY)        # .../Contents/MacOS
get_filename_component(_contents_dir "${_macos_dir}" DIRECTORY)     # .../Contents
get_filename_component(_app_dir "${_contents_dir}" DIRECTORY)       # .../*.app

set(_icd_dir "${_contents_dir}/Resources/vulkan/icd.d")
set(_dst_lib "${_icd_dir}/libMoltenVK.dylib")
set(_dst_json "${_icd_dir}/MoltenVK_icd.json")

function(_ge_exists_first _outVar)
  set(_found "")
  foreach(_p IN LISTS ARGN)
    if(NOT _found AND _p AND EXISTS "${_p}")
      set(_found "${_p}")
    endif()
  endforeach()
  set(${_outVar} "${_found}" PARENT_SCOPE)
endfunction()

set(_lib_cands "")

# Explicit override, useful for local MoltenVK PR builds.
if(DEFINED GE_MOLTENVK_SOURCE_LIB AND NOT "${GE_MOLTENVK_SOURCE_LIB}" STREQUAL "")
  list(APPEND _lib_cands "${GE_MOLTENVK_SOURCE_LIB}")
endif()

# Common Homebrew/system locations.
list(APPEND _lib_cands
  "/opt/homebrew/lib/libMoltenVK.dylib"
  "/usr/local/lib/libMoltenVK.dylib"
)

# Vulkan SDK (if present in this build environment).
if(DEFINED ENV{VULKAN_SDK} AND NOT "$ENV{VULKAN_SDK}" STREQUAL "")
  list(APPEND _lib_cands
    "$ENV{VULKAN_SDK}/lib/libMoltenVK.dylib"
    "$ENV{VULKAN_SDK}/MoltenVK/dylib/macOS/libMoltenVK.dylib"
  )
endif()

# Default LunarG user install: ~/VulkanSDK/<version>/macOS/...
if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
  file(GLOB _home_vk_libs
    "$ENV{HOME}/VulkanSDK/*/macOS/lib/libMoltenVK.dylib"
    "$ENV{HOME}/VulkanSDK/*/macOS/MoltenVK/dylib/macOS/libMoltenVK.dylib"
  )
  list(APPEND _lib_cands ${_home_vk_libs})
endif()

# vcpkg-provided MoltenVK (when installed).
if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
  list(APPEND _lib_cands
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib/libMoltenVK.dylib"
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib/libMoltenVK.dylib"
  )
endif()

list(REMOVE_DUPLICATES _lib_cands)

_ge_exists_first(_src_lib ${_lib_cands})

if(_verbose)
  message(STATUS "StageMoltenVkAppBundle: app=${_app_dir}")
  message(STATUS "StageMoltenVkAppBundle: exe=${GE_APP_EXE}")
  message(STATUS "StageMoltenVkAppBundle: icd_dir=${_icd_dir}")
  if(_src_lib)
    message(STATUS "StageMoltenVkAppBundle: using libMoltenVK from: ${_src_lib}")
  else()
    message(STATUS "StageMoltenVkAppBundle: libMoltenVK not found in candidates")
  endif()
endif()

if(NOT _src_lib)
  if(_require)
    message(FATAL_ERROR
      "StageMoltenVkAppBundle: libMoltenVK.dylib not found. "
      "Install the Vulkan SDK or Homebrew MoltenVK, or add MoltenVK via vcpkg, then rebuild.")
  else()
    message(STATUS "StageMoltenVkAppBundle: skipping (libMoltenVK.dylib not found)")
    return()
  endif()
endif()

# Resolve the manifest from the selected driver installation. Homebrew puts it
# under etc; LunarG and vcpkg use share or the MoltenVK SDK's icd directory.
if(GE_MOLTENVK_SOURCE_ICD)
  set(_src_icd "${GE_MOLTENVK_SOURCE_ICD}")
else()
  file(REAL_PATH "${_src_lib}" _real_lib)
  foreach(_library IN ITEMS "${_real_lib}" "${_src_lib}")
    get_filename_component(_lib_dir "${_library}" DIRECTORY)
    get_filename_component(_prefix "${_lib_dir}" DIRECTORY)
    _ge_exists_first(_src_icd
      "${_lib_dir}/MoltenVK_icd.json"
      "${_prefix}/etc/vulkan/icd.d/MoltenVK_icd.json"
      "${_prefix}/share/vulkan/icd.d/MoltenVK_icd.json"
      "${_prefix}/MoltenVK/icd/MoltenVK_icd.json")
    if(NOT _src_icd AND _prefix MATCHES "/MoltenVK/dylib$")
      _ge_exists_first(_src_icd "${_prefix}/../icd/MoltenVK_icd.json")
    elseif(NOT _src_icd AND _prefix MATCHES "/debug$")
      _ge_exists_first(_src_icd "${_prefix}/../share/vulkan/icd.d/MoltenVK_icd.json")
    endif()
    if(_src_icd)
      break()
    endif()
  endforeach()
endif()
if(NOT _src_icd OR NOT EXISTS "${_src_icd}")
  if(NOT _require)
    message(STATUS "StageMoltenVkAppBundle: skipping (no ICD manifest for '${_src_lib}')")
    return()
  endif()
  message(FATAL_ERROR "No MoltenVK ICD manifest for '${_src_lib}'. Set GE_MOLTENVK_SOURCE_ICD to its manifest.")
endif()
if(_verbose)
  message(STATUS "StageMoltenVkAppBundle: using manifest: ${_src_icd}")
endif()
file(READ "${_src_icd}" _source_manifest)
string(JSON _manifest SET "${_source_manifest}" ICD library_path "\"./libMoltenVK.dylib\"")

file(MAKE_DIRECTORY "${_icd_dir}")
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_src_lib}" "${_dst_lib}"
  RESULT_VARIABLE _rc_copy
)
if(NOT _rc_copy EQUAL 0)
  message(FATAL_ERROR "StageMoltenVkAppBundle: failed copying '${_src_lib}' -> '${_dst_lib}' (rc=${_rc_copy})")
endif()

file(WRITE "${_dst_json}" "${_manifest}\n")
message(STATUS "StageMoltenVkAppBundle: OK (${_app_dir})")
