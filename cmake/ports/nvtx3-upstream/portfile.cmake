# NVTX v3 is header-only: the headers dynamically resolve an injection library
# (Nsight Systems, nvtx-injection) at runtime, so there is nothing to build and
# nothing to link. Only the C headers are installed.
#
# There is no NVTX port in the upstream vcpkg registry, so this is a new port
# rather than an override of one.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO NVIDIA/NVTX
    REF v3.7.0
    SHA512 6d9553f51c6f48a471696f291b4349031e0388b7b84d2cb5c4b413bab4904776b39ec242a04e8342acd0ad22d8efba0dcf5f7d40df35774511f4140c0a075dea
)

# Installs the nvtx3 directory itself (not its contents), so consumers include
# <nvtx3/nvToolsExt.h> and the nvtxDetail/ implementation headers resolve
# relative to it exactly as upstream expects.
file(INSTALL "${SOURCE_PATH}/c/include/nvtx3"
    DESTINATION "${CURRENT_PACKAGES_DIR}/include")

file(WRITE "${CURRENT_PACKAGES_DIR}/share/${PORT}/NVTX3_UPSTREAM.json" [=[
{
  "name": "NVIDIA Tools Extension (NVTX) v3",
  "repository": "https://github.com/NVIDIA/NVTX.git",
  "tag": "v3.7.0",
  "license": "Apache-2.0 WITH LLVM-exception",
  "files": [
    "c/include/nvtx3/",
    "LICENSE.txt"
  ]
}
]=])

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE.txt")
