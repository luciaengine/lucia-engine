# AlltagJS Upstream Sync

This package vendors the procedural prop catalog, plan/pose kinematics, site-aware placement planner, and Three.js builders from [AlltagJS](https://github.com/maxliebscher/AlltagJS) under the MIT license so Lucia Engine can use them natively in C++20 and export them directly to Three.js.

- **Upstream repository:** `https://github.com/maxliebscher/AlltagJS`
- **Upstream version:** `0.3.0` (with 53 supplemental collections, 495 total models)
- **Pinned commit:** `92448b953ebe5ad3103120bccc48724094f626c2`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/alltag-js/upstream/src/**` | `src/**` (192 files, zero modifications) |
| `Packages/alltag-js/upstream/package.json` | `package.json` |
| `Packages/alltag-js/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/alltag-js/Licenses/LICENSE.txt` | `LICENSE` |

## Native C++20 Port

The native runtime (`Packages/alltag-js/Native/`) mirrors the upstream architecture:

- `AlltagCatalogData.h` — generated table of all 495 catalog entries (41 core + 454 across 53 collections), nominal sizes, default controls, and vessel/stack/tool metrics.
- `AlltagMath.h` — right-handed rigid frames, Rodrigues hinge rotation, FNV-1a deterministic hashing/sampling, and column-major matrix conversion.
- `AlltagCatalog.h` / `.cpp` — `PlanObject`, `CheckPlan`, `AvailableKinds`, `CargoLevel`, `WaterPlane`, and `DescribeObject` with exact articulated rigs, contacts, anchors, surfaces, and clearance volumes for all 41 core kinds plus catalog-accurate descriptors for all 454 collection kinds.
- `AlltagPlacement.h` / `.cpp` — `PlaceSet`, `MovePlacement`, `EffectsBetween`, `Stack`, and `FitBicycle` with polygon overlap/containment, convex hull projection, door-swing clearance, least-squares slope grounding, hook/wall/surface attachment, and rejection reasons.
- `AlltagComponent.h` — compact trivially copyable ECS component (`Components::AlltagObject`, <= 256 bytes).
- `AlltagMeshBuilder.h` / `.cpp` — procedural articulated C++20 mesh builder with dedicated geometry for all 41 core objects and family-styled procedural geometry for all 454 collection items, transformed by live rig frames and shaded with upstream finish/wetness/wear palettes.
- `AlltagExtractionSystem.h` / `.cpp` — ECS extraction system using `FlatMap`/`FlatSet` and `ProceduralMeshInstanceService`.
- `AlltagSceneSchema.h` / `.cpp` — `Scene::ISceneComponentSchema` persistence for `AlltagObject`.
- `AlltagModuleInit.cpp` — runtime plugin registration.

## Upstream Changelog (`2cb879cbbd..92448b953e`, 12 commits)

- Added 3 collections (`festival`, `period`, `riverside`, +35 models: 460 -> 495) and shared helpers `src/boat-tools.js`, `src/cooperage.js`, `src/cooperage-plans.js`.
- Reworked 14+ existing props and refined close-up geometry/winding across collections so closed parts face outward (`#50`, `#52`, `#53`, `#55`, `#56`).
- Updated `phoneBooth` `insidePhone` anchor (`[0, 1.43, -0.24]`), `motorScooter` and `violin` nominal dimensions, `woodenBarrow` `planks` measure, `signs.js` dynamic price-row spacing and custom-draw cache key, and `math.js` `checkFrame` tolerances.
- Native parity: updated `AlltagCatalogData.h` (495 kinds / 53 collections + `motorScooter`/`violin` sizes), `AlltagCatalog.cpp` (`phoneBooth` anchor), and counts in `AlltagObjectInspector.cpp` / tests. Native `AlltagMeshBuilder.cpp` uses the existing family-styled fallback for collection props rather than porting the new Three.js builders verbatim; `AlltagMath.h` keeps its `1e-3f` rigid-frame float tolerance.

## Verification

Run the Node package tests (no Three.js build required for plan/placement/use checks):

```bash
node --test Packages/alltag-js/Tests/alltag-js-package.test.mjs
```

Native C++20 targets (`GePkgModule_AlltagJs`, `GePkgModule_AlltagJsEditor`, and `AlltagJsTests`) are defined in `Packages/alltag-js/CMakeLists.txt`.
