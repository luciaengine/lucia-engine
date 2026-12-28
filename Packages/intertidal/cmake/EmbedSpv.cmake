# Embeds compiled SPIR-V binaries as C++ constexpr uint8_t arrays.
if(NOT DEFINED VERT_SPV OR NOT DEFINED FRAG_SPV OR NOT DEFINED OUT_HEADER)
    message(FATAL_ERROR "EmbedSpv.cmake requires VERT_SPV, FRAG_SPV, and OUT_HEADER")
endif()

function(_embed_spv_array INPUT_PATH SYMBOL_NAME OUT_VAR)
    file(READ "${INPUT_PATH}" _hex HEX)
    string(LENGTH "${_hex}" _hex_len)
    math(EXPR _byte_count "${_hex_len} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " _bytes "${_hex}")
    set(${OUT_VAR}
        "inline constexpr std::uint8_t ${SYMBOL_NAME}[${_byte_count}] = {\n    ${_bytes}\n};\n"
        PARENT_SCOPE)
endfunction()

_embed_spv_array("${VERT_SPV}" "kIntertidalSceneCompositeVertSpv" _vert_arr)
_embed_spv_array("${FRAG_SPV}" "kIntertidalSceneCompositeFragSpv" _frag_arr)

set(_extra_arrays "")
if(DEFINED OCEAN_VERT_SPV AND DEFINED OCEAN_FRAG_SPV)
    _embed_spv_array("${OCEAN_VERT_SPV}" "kIntertidalOceanSurfaceVertSpv" _ocean_vert_arr)
    _embed_spv_array("${OCEAN_FRAG_SPV}" "kIntertidalOceanSurfaceFragSpv" _ocean_frag_arr)
    string(APPEND _extra_arrays "${_ocean_vert_arr}${_ocean_frag_arr}")
endif()
if(DEFINED UNDERWATER_VERT_SPV AND DEFINED UNDERWATER_FRAG_SPV)
    _embed_spv_array("${UNDERWATER_VERT_SPV}" "kIntertidalOceanUnderwaterVertSpv" _uw_vert_arr)
    _embed_spv_array("${UNDERWATER_FRAG_SPV}" "kIntertidalOceanUnderwaterFragSpv" _uw_frag_arr)
    string(APPEND _extra_arrays "${_uw_vert_arr}${_uw_frag_arr}")
endif()

get_filename_component(_out_dir "${OUT_HEADER}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")
file(WRITE "${OUT_HEADER}"
    "// Generated from Intertidal scene composite shaders. Do not edit.\n"
    "#pragma once\n"
    "#include <cstdint>\n"
    "namespace GameEngine::Intertidal::EmbeddedShaders {\n"
    "${_vert_arr}"
    "${_frag_arr}"
    "${_extra_arrays}"
    "} // namespace GameEngine::Intertidal::EmbeddedShaders\n")
