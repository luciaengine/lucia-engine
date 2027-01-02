# NeDO Cloth Baker package: Apache-2.0 sibling baker to tinynedo (adapted from uraimo/NeDO.cpp v0.7.1).
find_path(GE_NEDO_WGPU_INCLUDE_DIR webgpu/webgpu.h
    PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/include")
find_library(GE_NEDO_WGPU_LIBRARY wgpu_native
    PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/lib"
          "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/lib")

# Embed all 44 WGSL compute shaders and 4 Apache-2.0 checkpoints with SHA-256 verification.
file(GLOB _nedo_shaders CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Shaders/*.wgsl")
set(_nedo_resources "#include \"Upstream/core.hpp\"\nnamespace GameEngine::NedoBaker::Upstream {\nconst std::map<string, const char*> shaders = {\n")
foreach(_shader IN LISTS _nedo_shaders)
    get_filename_component(_name "${_shader}" NAME_WE)
    file(READ "${_shader}" _code)
    string(APPEND _nedo_resources "  {\"${_name}\", R\"wgsl(${_code})wgsl\"},\n")
endforeach()
string(APPEND _nedo_resources "};\n")

macro(_nedo_embed_checkpoint day precision expected)
    set(_model "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Weights/nedo-2026-12-${day}.${precision}.nedw")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_model}")
    file(SHA256 "${_model}" _checksum)
    if(NOT _checksum STREQUAL "${expected}")
        message(FATAL_ERROR "Packages/nedo-baker: unexpected checkpoint digest for ${_model}: ${_checksum}")
    endif()
    file(READ "${_model}" _data HEX)
    string(REGEX REPLACE "(..)" "0x\\1," _binary "${_data}")
    string(APPEND _nedo_resources "const unsigned char model${day}${precision}[] = {${_binary}};\nconst char digest${day}${precision}[] = \"${_checksum}\";\n")
endmacro()
_nedo_embed_checkpoint(05 fp16 4abacab7f3881456889c120e1a82a10215efbe62d7afbac4c0825a16bace48c2)
_nedo_embed_checkpoint(08 fp16 2300b6381abe72ceb1db31f6875d8fbd740d610b65dc0aecef6abeb5b70cee8c)
_nedo_embed_checkpoint(05 fp32 3e6d141a712e698187c412a0b49b60dcc3007f7c4baed737f2a97cc9f780df56)
_nedo_embed_checkpoint(08 fp32 722d023992e29fbc9c9500164a5200ae0ac21ea6a4576c8d4cf8fc1e8e9f2112)
string(APPEND _nedo_resources "} // namespace GameEngine::NedoBaker::Upstream\n")

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_nedo_shaders})
set(_nedo_resources_cpp "${CMAKE_CURRENT_BINARY_DIR}/nedo_resources.cpp")
file(WRITE "${_nedo_resources_cpp}" "${_nedo_resources}")

set(NEDO_BAKER_CORE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/input.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/scene.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/bvh.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/bake.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/analysis.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/export.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream/rollout.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/NedoGpu.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/NedoBakerService.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/NedoBakerSceneSchema.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/NedoBakerExtractionSystem.cpp"
    "${_nedo_resources_cpp}")

add_library(NedoBakerCore STATIC ${NEDO_BAKER_CORE_SOURCES})
set_target_properties(NedoBakerCore PROPERTIES
    UNITY_BUILD OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    FOLDER "Packages/nedo-baker")
target_compile_features(NedoBakerCore PUBLIC cxx_std_20)
target_include_directories(NedoBakerCore PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/Native"
    "${CMAKE_CURRENT_SOURCE_DIR}/Native/Upstream")
target_link_libraries(NedoBakerCore PUBLIC Engine)
target_compile_definitions(NedoBakerCore PUBLIC
    GE_NEDO_PACKAGE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(GE_NEDO_WGPU_INCLUDE_DIR AND GE_NEDO_WGPU_LIBRARY)
    target_compile_definitions(NedoBakerCore PUBLIC GE_NEDO_HAS_WGPU=1)
    target_include_directories(NedoBakerCore PUBLIC "${GE_NEDO_WGPU_INCLUDE_DIR}")
    target_link_libraries(NedoBakerCore PUBLIC "${GE_NEDO_WGPU_LIBRARY}")
    if(WIN32)
        target_link_libraries(NedoBakerCore PUBLIC ntdll userenv ws2_32)
    endif()
endif()
if(NOT MSVC)
    target_compile_options(NedoBakerCore PRIVATE -ffp-contract=off -Wno-sign-compare -Wno-missing-field-initializers)
endif()

if(BUILD_EDITOR OR (BUILD_PLAYER AND NOT GE_MOBILE))
    ge_add_engine_package_module(GePkgModule_NedoBaker
        PACKAGE nedo-baker
        MODULE_NAME NedoBaker
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        KIND runtime
        PREBUILT_SUBDIR Binaries/Runtime)
    target_link_libraries(GePkgModule_NedoBaker PRIVATE NedoBakerCore)
endif()

if(BUILD_EDITOR)
    ge_add_engine_package_module(GePkgModule_NedoBakerEditor
        PACKAGE nedo-baker
        MODULE_NAME NedoBaker.Editor
        SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
        KIND editor
        PREBUILT_SUBDIR Binaries/Editor
        EXTRA_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}/Native")
    target_link_libraries(GePkgModule_NedoBakerEditor PRIVATE NedoBakerCore)
endif()

if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    add_executable(NedoBakerTests Tests/NedoBakerTests.cpp)
    set_target_properties(NedoBakerTests PROPERTIES
        UNITY_BUILD OFF
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        FOLDER "Tests/Packages")
    target_include_directories(NedoBakerTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Native"
        "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(NedoBakerTests PRIVATE Engine NedoBakerCore GTest::gtest GTest::gtest_main)
    ge_set_output_tests(NedoBakerTests)
    ge_stage_runtime_dependencies(NedoBakerTests)
    add_dependencies(NedoBakerTests StageTestAssets)
    add_test(NAME NedoBakerTests COMMAND $<TARGET_FILE:NedoBakerTests>)
endif()
