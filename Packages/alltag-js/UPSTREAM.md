# AlltagJS Upstream Sync

This package vendors the procedural prop catalog, plan/pose kinematics, site-aware placement planner, and Three.js builders from [AlltagJS](https://github.com/maxliebscher/AlltagJS) under the MIT license so Lucia Engine can use them natively in C++20 and export them directly to Three.js.

- **Upstream repository:** `https://github.com/maxliebscher/AlltagJS`
- **Upstream version:** `0.3.0` (with 50 supplemental collections, 460 total models)
- **Pinned commit:** `2cb879cbbdcdab5b212a001b0516d18e1a7cec39`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/alltag-js/upstream/src/**` | `src/**` (181 ES modules, zero modifications) |
| `Packages/alltag-js/upstream/package.json` | `package.json` |
| `Packages/alltag-js/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/alltag-js/Licenses/LICENSE.txt` | `LICENSE` |

## Native C++20 Port

The native runtime (`Packages/alltag-js/Native/`) mirrors the upstream architecture:

- `AlltagCatalogData.h` — generated table of all 460 catalog entries (41 core + 419 across 50 collections), nominal sizes, default controls, and vessel/stack/tool metrics.
- `AlltagMath.h` — right-handed rigid frames, Rodrigues hinge rotation, FNV-1a deterministic hashing/sampling, and column-major matrix conversion.
- `AlltagCatalog.h` / `.cpp` — `PlanObject`, `CheckPlan`, `AvailableKinds`, `CargoLevel`, `WaterPlane`, and `DescribeObject` with exact articulated rigs, contacts, anchors, surfaces, and clearance volumes for all 41 core kinds plus catalog-accurate descriptors for all 419 collection kinds.
- `AlltagPlacement.h` / `.cpp` — `PlaceSet`, `MovePlacement`, `EffectsBetween`, `Stack`, and `FitBicycle` with polygon overlap/containment, convex hull projection, door-swing clearance, least-squares slope grounding, hook/wall/surface attachment, and rejection reasons.
- `AlltagComponent.h` — compact trivially copyable ECS component (`Components::AlltagObject`, <= 256 bytes).
- `AlltagMeshBuilder.h` / `.cpp` — procedural articulated C++20 mesh builder with dedicated geometry for all 41 core objects and family-styled procedural geometry for all 419 collection items, transformed by live rig frames and shaded with upstream finish/wetness/wear palettes.
- `AlltagExtractionSystem.h` / `.cpp` — ECS extraction system using `FlatMap`/`FlatSet` and `ProceduralMeshInstanceService`.
- `AlltagSceneSchema.h` / `.cpp` — `Scene::ISceneComponentSchema` persistence for `AlltagObject`.
- `AlltagModuleInit.cpp` — runtime plugin registration.

## Verification

Run the Node package tests (no Three.js build required for plan/placement/use checks):

```bash
node --test Packages/alltag-js/Tests/alltag-js-package.test.mjs
```

Native C++20 targets (`GePkgModule_AlltagJs`, `GePkgModule_AlltagJsEditor`, and `AlltagJsTests`) are defined in `Packages/alltag-js/CMakeLists.txt`.
