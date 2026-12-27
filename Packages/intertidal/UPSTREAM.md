# Intertidal Water Upstream Sync

This package vendors the 81 WGSL shaders and MIT license from [jeantimex/Intertidal](https://github.com/jeantimex/Intertidal) and runs them natively in C++20 on Lucia's bundled `wgpu-native` backend. It is completely independent of Lucia's built-in `Engine/Modules/Ocean` and `Packages/shallow-water` systems.

- **Upstream repository:** `https://github.com/jeantimex/Intertidal`
- **Pinned commit:** `4d6bd709b1a7a2be33e7452308049f58536fdccc`
- **License:** MIT (`Licenses/Intertidal-MIT.txt`, Copyright (c) 2026 Yong Su (jeantimex))

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/intertidal/Assets/Shaders/**/*.wgsl` (81 files) | `web/src/shaders/**/*.wgsl` |
| `Packages/intertidal/Licenses/Intertidal-MIT.txt` | `LICENSE` |

Shader folders: `post/` (2), `rock/` (7), `shared/` (6), `solver/` (20), `sph/` (8), `surface/` (9), `views/` (8), `whitewater/` (13), plus any upstream additions. Lucia-specific WGSL shaders (`scene_sdf_bake`, `scenePack`) are embedded inline in C++ so `Assets/Shaders/**/*.wgsl` stays verbatim.

## Native C++20 Port Layout

- `Native/IntertidalSettings.{h,cpp}`: Mode (`SceneIntersection`, `BasaltCove`), solver, quality, and view enums, quality presets (`Lite`, `Low`, `Medium`, `High`, `Ultra`), tuning defaults, and `lookBlock` / `lightBlock` / `motionBlock` packing matching `web/src/settings.ts`.
- `Native/IntertidalWaves.{h,cpp}`: Solitary surges, swells, and fixed-seed gravity chop wave generator matching `web/src/sim/waves.ts`.
- `Native/IntertidalCamera.{h,cpp}`: Clamped orbit camera with exponential follow and sea-plane ray intersection matching `web/src/render/camera.ts`, plus `MapLuciaCameraToIntertidal` for 3D scene rendering anchored at resting sea level (`kSeaLevelMeters`).
- `Native/IntertidalPace.{h,cpp}`: Adaptive frame-pacing controller matching `web/src/core/pace.ts`.
- `Native/IntertidalGpu.{h,cpp}`: `ShaderLibrary`, comment-stripping WGSL binding/workgroup parser, thin `wgpu-native` wrapper matching `web/src/core/gpu.ts`, inline WGSL compile helpers, cached bind groups, indirect dispatches, and linear HDR/depth readback.
- `Native/IntertidalRockVolume.{h,cpp}`: Procedural basalt SDF bake + JFA clearance matching `web/src/render/rock.ts`, plus fast analytic `BakeScene` for live scene obstacle and terrain SDF baking without resetting the fluid simulation.
- `Native/IntertidalSim.{h,cpp}`: Complete liquid (`Adaptive`, `PIC/APIC`, `SPH`), whitewater (spray, fine mist, foam, bubbles), and 2x surface reconstruction simulation matching `web/src/sim/sim.ts`.
- `Native/IntertidalRenderer.{h,cpp}`: Temporal 24-sample Halton rock accumulation, water march, foam/dome/mist/drop sprite passes, blurs, view compositing, post-processing, and inline `scenePack` pass (water/whitewater/foam-only with box-edge feathering in `SceneIntersection` mode).
- `Native/IntertidalSession.{h,cpp}`: High-level lifecycle orchestrator handling shader compilation, obstacle/rock baking, warmup, stepping, day cycle, per-view renderers, and HDR/depth readback.
- `Native/IntertidalComponent.h` / `IntertidalSceneSchema.{h,cpp}`: Trivially-copyable `Components::IntertidalWater` ECS component and scene serialization schema (including `Mode`, `BoundaryFeather`, `SeabedDepth`, `ObstaclePadding`, and `IncludeFoamOnObstacles`).
- `Native/IntertidalRenderFeature.{h,cpp}`: Forward-pass `IRenderFeature` that maps the active 3D Scene View / Game View camera into Intertidal's domain and composites packed linear HDR color and ray distances directly inside `WorldRenderNode` with per-pixel Reverse-Z depth writes.
- `Native/IntertidalSystem.{h,cpp}`: Runtime ECS system that extracts intersecting Lucia `MeshRenderer` obstacles and `TerrainECS` heightfields into the 3D SDF, handles Inspector action nonces, steps simulations once per entity per frame, and publishes active entities to `IntertidalRenderFeature`.
- `Native/IntertidalModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/IntertidalInspector.{h,cpp}`: Full component Inspector holding all transport, simulation, intersection, lighting, color picker, water, motion, emission, foam, bubble, and spray controls directly on `IntertidalWater`.
- `Editor/IntertidalEditorModuleInit.cpp`: Registers `EditorComponentTraits`, component Inspector, and `IEditorPlugin`.

## Updating From Upstream

Check whether a local `Intertidal` checkout differs from the vendored copy:

```bash
python3 Packages/intertidal/sync-upstream.py --check /path/to/Intertidal
```

Apply updates from a reviewed upstream revision:

```bash
python3 Packages/intertidal/sync-upstream.py --apply /path/to/Intertidal
```

After updating, build and run `IntertidalTests` and inspect rendered outputs for all views and `SceneIntersection` mode.
