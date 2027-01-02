# WateryJS Upstream Sync

This package vendors the core runtime water surface, optical transit, wave spectrum, shoaling, drainage, buoyancy, impact ripple, Kelvin wake, and ice simulation modules from [WateryJS](https://github.com/maxliebscher/WateryJS) under the MIT license, paired with a native C++20 port for Lucia Engine scenes and editor tooling.

- **Upstream repository:** `https://github.com/maxliebscher/WateryJS`
- **Upstream version:** `0.8.4`
- **Pinned commit:** `93e2b6f4452339f45f83230300f4d4af21786fb6`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/watery-js/upstream/presets.js` | `src/presets.js` |
| `Packages/watery-js/upstream/water-surface.js` | `src/water-surface.js` |
| `Packages/watery-js/upstream/buoyancy.js` | `src/buoyancy.js` |
| `Packages/watery-js/upstream/impacts.js` | `src/impacts.js` |
| `Packages/watery-js/upstream/sota-water.js` | `src/sota-water.js` |
| `Packages/watery-js/upstream/column.js` | `src/column.js` |
| `Packages/watery-js/upstream/reflected-ray.js` | `src/reflected-ray.js` |
| `Packages/watery-js/upstream/optics.js` | `src/optics.js` |
| `Packages/watery-js/upstream/wind-spectrum.js` | `src/wind-spectrum.js` |
| `Packages/watery-js/upstream/spectrum.js` | `src/spectrum.js` |
| `Packages/watery-js/upstream/transit.js` | `src/transit.js` |
| `Packages/watery-js/upstream/shoaling.js` | `src/shoaling.js` |
| `Packages/watery-js/upstream/drainage.js` | `src/drainage.js` |
| `Packages/watery-js/upstream/bodies.js` | `src/bodies.js` |
| `Packages/watery-js/upstream/ice/fracture.js` | `src/ice/fracture.js` |
| `Packages/watery-js/upstream/ice/thermal.js` | `src/ice/thermal.js` |
| `Packages/watery-js/upstream/LICENSE.txt` | `LICENSE` |

## Native C++20 Ports

The native runtime under `Packages/watery-js/Native/` ports the core algorithms directly:

- `WateryJsTypes.h` — Water body kinds, appearance presets (`lagoon`, `river`, `pond`, `ocean`, `moor`, `glacier`), optical and wave data structs.
- `WateryJsSimulation.h` / `.cpp` — 4-wave Gerstner displacement and normals, multi-point buoyancy, finite-depth shoaling dispersion, Fresnel/refraction/optical extinction/`sunBend`/`sunEntry`/`sunFocus`, analytic 19.47° Kelvin V-wake, shore wetness, impact ring buffer, priority-flood depression storage and retained film, seasonal ice thermal column, ice edge bending/fracture graph/shard poses, and river rapids turbulence.
- `WateryJsMeshBuilder.h` / `.cpp` — Procedural geometry builders for Lake/Pond, River course ribbon (centripetal Catmull-Rom with bank shear), overturned Breaking Wave (referencing `src/surf-zone.js` and `src/breaker.js` lip curve), and fractured Ice Sheet (referencing `src/ice/fracture.js` and `src/ice/sheet.js`).
- `WateryJsExtractionSystem.h` / `.cpp` — ECS extraction system feeding `ProceduralMeshInstanceService`.
- `WateryJsSceneSchema.h` / `.cpp` — Scene serialization schema for `WateryWaterBody`.
- `WateryJsModuleInit.cpp` — Engine plugin registration.

## Verification

1. Run `node --test Packages/watery-js/Tests/watery-js-package.test.mjs`.
2. Build and run the native `WateryJsTests` GTest target once wired in the root `CMakeLists.txt`.

## Upstream Changelog (`650551bb4cb1` -> `93e2b6f44523`, 7 commits)

- **Vendored runtime fixes:** `src/buoyancy.js` now runs 4 fixed-point iterations to invert horizontal Gerstner displacement before sampling height and normal (ported to `Native/WateryJsSimulation.cpp`), and reads `Vector3.z` before `Vector2.y`; `src/water-surface.js` adds `secondAxis()` for horizontal `Vector3`/`Vector2` directions; `src/impacts.js` clamps `createImpactRing` capacity to `MAX_IMPACTS` (already fixed at `kMaxImpacts = 16` in native `ImpactRing`); `src/sota-water.js` samples `uObstacleMap` at unadvected `vUv`, shifts queued SWE impulses on window moves, and handles re-entrant `off()` during `createWaterAudioBus().emit()`; `src/ice/thermal.js` initializes `past`/`future` water temperatures in `winterGrid`; `src/transit.js` applies `params.originXZ` in `lightBend`.
- **Unported new upstream subsystems:** `src/ice/wall.js`, `src/pipelines.js`, `src/surface-prune.js`, `src/surface-variant.js`, and WebGPU shader startup optimizations.
- **License note:** Upstream remains **MIT** (`LICENSE` unchanged, no `NOTICE`).
