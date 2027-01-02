# Upstream Provenance — `nedo-baker`

This package adapts **NeDO.cpp** as a sibling offline/interactive neural cloth baking package alongside `Packages/tinynedo/`.

- **Upstream repository:** `https://github.com/uraimo/NeDO.cpp.git`
- **Upstream tag / commit:** `v0.7.1` / `9c7ebd77db4813e1cab2c1bc62444a0c8fe61644`
- **License:** Apache License, Version 2.0 (see `Licenses/Apache-2.0.txt` and `Licenses/NOTICE`)
- **Copyright:** Umberto Raimondi and upstream NeDO / Newton contributors (see `Licenses/NOTICE`)

## Ported Components

- `Assets/Shaders/*.wgsl`: All 44 verbatim WGSL compute shaders, including `nnEncodeF16.wgsl`, `nnUpdateF16.wgsl`, and `nnGemmF16.wgsl` for native Apple Silicon Metal FP16 acceleration.
- `Assets/Weights/nedo-2026-12-{05,08}.{fp16,fp32}.nedw`: All 4 Apache-2.0 pretrained checkpoints (SHA-256 verified at build/test time).
- `Assets/Examples/{contacts,gust,sleeve}.json`: Verbatim example cloth scenes.
- `Native/Upstream/`: Verbatim CPU scene, BVH, input, bake, analysis, export, and rollout modules (namespace-wrapped in `GameEngine::NedoBaker::Upstream`; `<json.hpp>` redirected to `<nlohmann/json.hpp>`).
- `Native/NedoGpu.cpp`: Standard WebGPU C API backend running on Lucia's bundled `libwgpu_native.a` (`webgpu/webgpu.h` + `webgpu/wgpu.h`) with automatic `ShaderF16` negotiation, overlapped 2-slot staging readback, and deterministic fixed-point accumulation.
- `Native/NedoBaker*.{h,cpp}` & `Editor/NedoBaker*.{h,cpp}`: Native Lucia ECS component, runtime service, scene schema, Editor panel (`Tools/Physics/NeDO Cloth Baker`), component inspector, and Hierarchy `Create/Physics/NeDO Cloth Baker` action.
