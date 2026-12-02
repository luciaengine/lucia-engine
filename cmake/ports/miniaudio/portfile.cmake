# Header-only library
vcpkg_from_github(
  OUT_SOURCE_PATH SOURCE_PATH
  REPO mackron/miniaudio
  REF "${VERSION}"
  SHA512 5b5031bc41e57c8f46a3a27c240bc69a7e2e3180d914329c0b73122ad7d678a77dfb5e5018042ef36ccd25bf00151802908dc8166c906edbf739029bf6017c29
  HEAD_REF master
)

file(INSTALL "${SOURCE_PATH}/miniaudio.h" DESTINATION "${CURRENT_PACKAGES_DIR}/include")

# The libvorbis decoding backend, beside miniaudio.h: its header reaches miniaudio.h by a path
# relative to the repository layout, which the installed layout does not have.
set(_ge_libvorbis_dir "${SOURCE_PATH}/extras/decoders/libvorbis")
vcpkg_replace_string("${_ge_libvorbis_dir}/miniaudio_libvorbis.h"
    [[#include "../../../miniaudio.h"]] [[#include "miniaudio.h"]])
file(INSTALL "${_ge_libvorbis_dir}/miniaudio_libvorbis.h" "${_ge_libvorbis_dir}/miniaudio_libvorbis.c"
    DESTINATION "${CURRENT_PACKAGES_DIR}/include")

# Handle copyright
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
