# animaJS Upstream Sync

This package vendors the core runtime ES modules from [animaJS](https://github.com/maxliebscher/animaJS) (v0.7.1) under the MIT license for Lucia Engine Three.js web exports and provides a native C++20 procedural wildlife port covering the full 318-species taxonomy (53 packs across birds, insects, mammals, amphibians, reptiles, fish, molluscs, and annelids), archetype proportions, articulated body/limb/wing/tail mesh builders, biome suitability filtering, and gait/flight/swim/hop/slither/glide phase animation evaluation.

- **Upstream repository:** `https://github.com/maxliebscher/animaJS`
- **Pinned commit:** `197ab39a698a46cbd7163c89ca0271f3b1c533d0`
- **Upstream version:** `0.7.1`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, and upstream notices in `Licenses/THIRD_PARTY.md`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/anima-js/upstream/*.js` | `src/*.js` (all 88 runtime ES modules) |
| `Packages/anima-js/upstream/LICENSE.txt` | `LICENSE` |

Note: Binary GLB packs (`assets/*.glb`) and optional AI-sculpted assets (`extras/sculpts/`) are intentionally omitted from the vendored source tree; the native C++20 module builds articulated procedural meshes directly with zero external asset files required, and the web adapter supports both upstream GLB packs and procedural fallback meshes.

## Package Layout

- `upstream/` — Verbatim animaJS `src/*.js` runtime modules (taxonomy, biome ecology, gait/flight/swim kinematics, joint solvers, wildlife simulation, and batching).
- `web/core.mjs` — Dependency-free Node-safe metadata helpers, biome filtering, archetype proportions, and phase animation evaluator matching the native C++20 port.
- `web/index.mjs` — Lucia Engine Three.js runtime adapter re-exporting upstream modules plus `createLuciaAnima` convenience lifecycle wrapper.
- `Native/` — Native C++20 module (`GePkgModule_AnimaJs`): full 318-species catalog across 53 packs, biome suitability filter, archetype proportions, procedural animation phase evaluator, articulated body/limb/wing/tail CPU mesh builder, ECS component, extraction system (`ProceduralMeshInstanceService` using `FlatMap`/`FlatSet`), and scene schema.
- `Editor/` — Editor module (`GePkgModule_AnimaJsEditor`): real-time live-preview Inspector (`onPreview`, single-undo-step `onCommit`, `SetOnCancel`, neutral styling, no manual Regenerate button) and component traits/pick integration.
- `Tests/anima-js-package.test.mjs` — Node.js tests for vendored modules, taxonomy parity, ecology filtering, gait tracks, and phase animation evaluation.
- `Tests/AnimaJsTests.cpp` — GTest unit tests for the native C++20 catalog, biome suitability, archetype proportions, motion evaluation, mesh builder, hashing, scene schema round-trip, and headless extraction system.

## Updating From Upstream

1. Check out the desired animaJS revision and compare `src/*.js` against `Packages/anima-js/upstream/`.
2. Copy updated `src/*.js` files and license/notice files verbatim, then update `package.json` `upstream.commit` and this document.
3. Run `node --test Packages/anima-js/Tests/anima-js-package.test.mjs`.
4. Build and run `AnimaJsTests` when native files are updated.
