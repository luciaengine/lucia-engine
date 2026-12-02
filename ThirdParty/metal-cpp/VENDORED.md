# metal-cpp (vendored)

- Source: https://developer.apple.com/metal/cpp/ (`metal-cpp_26.4.zip`, SHA-256 `4e7587c0f351d782f1f3e7c67c649b40d0ba780c051b2f6729f00ddc61ada28c`)
- Version: macOS 26.4 / iOS 26.4 release. It declares the Metal 4 (`MTL4*`) API.
- License: Apache 2.0 (see LICENSE.txt)
- Vendored unmodified, except that the editor swap file `Metal/.MTLLogState.hpp.swp` in the package is left out.
  Used by the Rendering module's Metal backend (`Engine/Modules/Rendering/Source/Metal/`). The
  `NS_PRIVATE_IMPLEMENTATION` defines live in exactly one TU: `MetalCppImpl.cpp`.
- The headers declare APIs newer than the engine's macOS deployment target. Call such an API only
  after a runtime check that the device and the OS support it.
- vcpkg has no metal-cpp port, hence the vendored copy.
