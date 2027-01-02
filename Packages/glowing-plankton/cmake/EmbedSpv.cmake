# Embeds compiled Glowing Plankton SPIR-V binaries as C++ constexpr uint8_t arrays.
if(NOT DEFINED SHADER_LIST OR NOT DEFINED SPV_DIR OR NOT DEFINED OUT_HEADER)
    message(FATAL_ERROR "EmbedSpv.cmake requires SHADER_LIST, SPV_DIR, and OUT_HEADER")
endif()

set(_arrays "")
foreach(_pair IN LISTS SHADER_LIST)
    string(REPLACE "=" ";" _parts "${_pair}")
    list(GET _parts 0 _symbol)
    list(GET _parts 1 _file)
    set(_spv_path "${SPV_DIR}/${_file}.spv")
    if(NOT EXISTS "${_spv_path}")
        message(FATAL_ERROR "Missing compiled SPIR-V file: ${_spv_path}")
    endif()
    file(READ "${_spv_path}" _hex HEX)
    string(LENGTH "${_hex}" _hex_len)
    math(EXPR _byte_count "${_hex_len} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _bytes "${_hex}")
    string(APPEND _arrays "inline constexpr std::uint8_t ${_symbol}[${_byte_count}] = {\n    ${_bytes}\n};\n")
endforeach()

get_filename_component(_out_dir "${OUT_HEADER}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")
file(WRITE "${OUT_HEADER}"
    "// Generated from Glowing Plankton Vulkan GLSL shaders. Do not edit.\n"
    "#pragma once\n"
    "#include <cstdint>\n"
    "namespace GameEngine::GlowingPlankton::EmbeddedShaders {\n"
    "${_arrays}"
    "} // namespace GameEngine::GlowingPlankton::EmbeddedShaders\n")
