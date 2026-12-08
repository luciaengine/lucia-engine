# arm64-osx with every port compiled with AddressSanitizer, for the macos-arm64-local-asan tree.
# dyld binds a weak template instantiation (std::vector code) to the copy in the main executable.
# A port without ASan in a test executable then replaces the annotated container code of Engine.dylib,
# and ASan reports a false container-overflow. With every port instrumented, all copies agree.
include("${CMAKE_CURRENT_LIST_DIR}/arm64-osx.cmake")

string(APPEND VCPKG_C_FLAGS " -fsanitize=address -fno-omit-frame-pointer")
string(APPEND VCPKG_CXX_FLAGS " -fsanitize=address -fno-omit-frame-pointer")
string(APPEND VCPKG_LINKER_FLAGS " -fsanitize=address")

# Port tools such as glslc run during the engine build. The clang driver gives them an rpath to the
# ASan runtime; the Mach-O rpath fixup deletes it. All ports link statically, so the fixup has no work.
set(VCPKG_FIXUP_MACHO_RPATH OFF)
