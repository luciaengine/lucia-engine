# tinyNeDO

Enable **tinyNeDO** in Lucia's Package Manager to mount the solver weights and Metal shader under the `tinynedo` package alias. The package supplies a C++ SDK for game code that owns mesh construction and simulation. Enabling it alone does not attach physics to a scene.

In the native game's CMake project, add the installed package directory with `add_subdirectory("${tinynedo_package_dir}" tinynedo-build)`. Link `tinynedo_metal` on macOS or `tinynedo_vulkan` on Windows and Linux. To build Vulkan on macOS, set `TINYNEDO_BUILD_VULKAN=ON`. Vulkan requires recent Vulkan headers with cooperative matrix declarations and a Vulkan 1.3-capable glslc.

Build the chosen target, then run `cmake --install <build-dir> --prefix <runtime-data-dir>` to stage the solver data and notices. Use the resulting files from the running game's data directory:

| Backend | Header | Creation inputs |
| --- | --- | --- |
| Metal | `tinynedo_metal.h` | Mesh descriptor, FP16 weights, path to `TinyNeDO/Metal/tiny_nedo_v2.metal` |
| Vulkan | `tinynedo_vulkan.h` | Mesh descriptor, FP16 weights, path to the `TinyNeDO/Vulkan` SPIR-V directory |

Use `TinyNeDO/Weights/tiny_nedo_v2_w32.f16.bin` for two-level meshes or the v3 file for meshes with a super-cluster hierarchy. Initialize the mesh and step descriptors for the chosen backend, create the solver, step it with the frame parameters, and destroy it when the mesh is unloaded. Consult the packaged header for buffer layouts, counts and ownership. The Vulkan build includes scalar and KHR cooperative-matrix kernels. Backend feature coverage varies, including self-contact on Metal.

The solver sources, compute kernels and FP16 weights come from [tinyNeDO commit 4add69b](https://github.com/wrong-nebula/tinyNeDO/tree/4add69b0a58375a8cace0a77036ca5d99e071dfa). See LICENSE and NOTICE.

On macOS, run `Examples/TinyNeDOCloth/OpenCloth.sh /path/to/Editor.app` from the engine checkout. Open the Cloth scene and press Play to see the pinned sheet interact with the moving sphere.

When upgrading, rebuild the native library and reinstall its matching shaders together. The Vulkan solver loads `grad_resolve.spv` from the installed shader directory. Use `tinynedo_vulkan_read_broadphase_stats` between scenes to check for dropped contact pairs. If buffers overflow, call `tinynedo_vulkan_grow_broadphase` before starting the next scene. Growth cannot recover pairs already dropped.
