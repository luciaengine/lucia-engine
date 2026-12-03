set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Android)
set(VCPKG_CMAKE_SYSTEM_VERSION 28)
set(VCPKG_MAKE_BUILD_TRIPLET "--host=aarch64-linux-android")
set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DANDROID_ABI=arm64-v8a)
# The engine exports the host CC and CXX to vcpkg (cmake/VcpkgHostCompiler.cmake),
# and an autotools port prefers an exported compiler to the NDK's. The host pair
# is for host packages only.
unset(ENV{CC})
unset(ENV{CXX})
