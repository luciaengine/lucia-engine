# AF-NTC Upstream Sync

This package vendors the Anisotropic Footprint-Conditioned Neural Texture Compression (`AF-NTC`) WebGPU/TSL modules and codec reference from [afntc](https://github.com/maxliebscher/afntc) under the MIT license (`Copyright (c) 2026 wrong-nebula`).

- **Upstream repository:** `https://github.com/maxliebscher/afntc.git`
- **Pinned commit:** `b5b3e2cd9fd3c6d35b8935ad74318cdbdba06703`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Vendored Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/afntc/upstream/AFNTCLoader.ts` | `src/afntc/AFNTCLoader.ts` |
| `Packages/afntc/upstream/AFNTCNodeMaterial.ts` | `src/afntc/AFNTCNodeMaterial.ts` |
| `Packages/afntc/upstream/PatchUpscalerNode.ts` | `src/afntc/PatchUpscalerNode.ts` |
| `Packages/afntc/upstream/afntc_codec.py` | `research/afntc_codec.py` |
| `Packages/afntc/upstream/LICENSE.txt` | `LICENSE` |

## Package Additions

- `Packages/afntc/web/index.mjs` — Zero-dependency pure ESM `.afntc` binary encoder/decoder, planar Avg and LOCO-I MED coders, deterministic box mip reconstruction, FP16/INT8 weight codecs, and CPU reference evaluator matching the vendored TypeScript/Python implementations.
- `Packages/afntc/Native/` — Native C++20 `.afntc` codec, anisotropic footprint math, deterministic mip builder, CPU reference evaluator, FP16 GPU weight-table packer (`AfntcGpuPack`), `Components::AfntcSurface` + `AfntcSceneSchema` + idle-gated `AfntcRuntimeSystem`, and runtime plugin registration (`GePkgModule_Afntc`).
- `Packages/afntc/Assets/Shaders/Includes/afntc_decode.glsl` — GLSL shader helper include for closed-form 2x2 SVD anisotropic ellipse extraction, footprint conditioning, activations, octahedral normal decoding, and tap-line sampling.
- `Packages/afntc/Assets/Shaders/Surfaces/afntc_pbr.glsl` — Real GPU StandardPBR surface shader that samples packed `pyr0`/`pyr1` feature pyramids and the `R16G16B16A16_FLOAT` MLP weight table, with depth-only fast path and WGSL-safe unconditional derivative extraction.
- `Packages/afntc/Tests/afntc-package.test.mjs` — Node unit test suite (`node --test`).
- `Packages/afntc/Tests/AfntcTests.cpp` — GoogleTest unit test suite (`AfntcTests`).

## Verification

1. Run `node --test Packages/afntc/Tests/afntc-package.test.mjs`.
2. Build and run `AfntcTests` when CMake testing is enabled in the workspace.
