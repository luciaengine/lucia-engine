# GeoloJS Upstream Sync

This package vendors the zero-dependency procedural geology core from [GeoloJS](https://github.com/maxliebscher/GeoloJS) under the MIT license and provides both a Three.js web export adapter (`web/index.mjs`) and a native C++20 port (`Native/`, `Editor/`) for Lucia Engine.

- **Upstream repository:** `https://github.com/maxliebscher/GeoloJS`
- **Pinned commit:** `ac594596854937c15bd9c7e39890cff769cb91df`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

All 53 transitive core ES modules imported by upstream `src/index.js` are vendored unmodified under `Packages/geolo-js/upstream/` with matching relative paths (including `formations/`):

- Core geometry & fracturing: `index.js`, `piece.js`, `fragment.js`, `cleavage.js`, `detach.js`, `outcrop.js`, `banks.js`, `gohrisch.js`, `cliff-line.js`, `weather-edges.js`, `decimate.js`, `reduction.js`, `buried.js`, `batch.js`, `plan.js`, `contact.js`, `occlusion.js`
- Geology & surfaces: `geology.js`, `gravel.js`, `surfaces.js`, `slate.js`, `laminae.js`, `sandstone-pores.js`, `water.js`, `soil.js`, `growth-sites.js`, `fracture-data.js`, `felden-kernels.js`, `landscaping-field.js`
- Gorges: `gorge.js`, `gorge-bed.js`, `gorge-debris.js`, `gorge-field.js`, `gorge-morph.js`, `gorge-query.js`, `gorge-wall.js`
- Formations: `formations/index.js`, `formations/shell.js`, `formations/voronoi.js`, `formations/network.js`, `formations/beds.js`, `formations/bench.js`, `formations/basalt.js`, `formations/concretion.js`, `formations/hoodoo.js`, `formations/landforms.js`, `formations/arch.js`, `formations/pavement.js`, `formations/potholes.js`, `formations/roche-moutonnee.js`, `formations/talus.js`, `formations/tsingy.js`, `formations/tufa.js`
- License: `upstream/LICENSE.txt` (from `LICENSE`)

## Upstream Changelog (`721c06d0eb..ac59459685`, 8 commits)

- Applied upstream fixes (`#17`, `c81ae83`) across vendored core modules:
  - `contact.js`: `hull(points)` now copies `points` before sorting instead of mutating caller input.
  - `formations/tsingy.js`: fixed shallow-corridor ellipse folding (`out.at(k-1)` and skipping folded back-arc points) and throws `RangeError` if no blades fit.
  - `gorge-query.js`: eliminated per-triangle hit and direction array allocations in `raycast()`.
  - `gorge.js`: populates `bed.rockPositions = bed.positions`.
  - `index.js`: `compile()` and `Corridor` honor `section.lining.rock` and propagate exclusion to pieces resting on excluded supports.
  - `felden-kernels.js`: comment wording cleanup.
- Upstream also updated unvendored files (`client.js`, `landscaping-*.js`, `webgpu.js`, `*.d.ts`, `THIRD_PARTY.md`, and npm metadata `#21`).
- Native parity: C++20 `GeoloFormationBuilder.cpp` builds tsingy blades directly as lofted rings (no ellipse-clipping path) and `GeoloStoneBuilder.cpp` does not mutate caller arrays, so no native C++20 changes were needed.

## Native C++20 Port Mapping

| Native File | Upstream Source |
| --- | --- |
| `Native/GeoloJsTypes.h` | Lithology, formation, stone kind, surface, and LOD metadata |
| `Native/GeoloNoise.{h,cpp}` | `stream()` from `geology.js`; `noiseLattice`, `smin`/`smax`, `polygonSdf` from `landscaping-field.js` |
| `Native/GeoloGeology.{h,cpp}` | `bed`, `sediment`, `elbeBed`, `grain`, `mineral`, `elbeMineral`, `finish` from `geology.js`; `marchingTetrahedra`, `taubinSmooth`, `auditMesh` from `landscaping-field.js` |
| `Native/GeoloStoneBuilder.{h,cpp}` | `cleavageHull` from `cleavage.js`; `piece()` from `piece.js`; `gravelData()` from `gravel.js` |
| `Native/GeoloFormationBuilder.{h,cpp}` | `outcrop.js`, `formations/basalt.js`, `formations/hoodoo.js`, `formations/arch.js`, `formations/concretion.js`, `formations/tsingy.js`, `formations/tufa.js`, `formations/landforms.js`, `surfaces.js` |
| `Native/GeoloJsComponent.h` | Compact trivially-copyable ECS component (`GeoloFormation`) |
| `Native/GeoloJsMeshBuilder.{h,cpp}` | Lucia `Mesh` conversion and deterministic revision hashing |
| `Native/GeoloJsExtractionSystem.{h,cpp}` | ECS extraction system submitting via `ProceduralMeshInstanceService` |
| `Native/GeoloJsSceneSchema.{h,cpp}` | Scene serialization schema for `GeoloFormation` |
| `Editor/GeoloJsInspector.{h,cpp}` | Live-preview inspector with single-undo-step interactive commits and cancel support |

## Verification

1. Web adapter & vendored core: `node --test Packages/geolo-js/Tests/geolo-js-package.test.mjs`
2. Native unit tests (when `GeoloJsTests` is wired in the root CMake build): `GeoloJsTests`
