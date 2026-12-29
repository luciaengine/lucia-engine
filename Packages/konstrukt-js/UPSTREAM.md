# KonstruktJS Upstream Sync

This package vendors the core runtime modules from [KonstruktJS](https://github.com/maxliebscher/KonstruktJS) (v0.12.1) under the MIT license for Lucia Engine Three.js web exports and provides a native C++20 procedural structure port covering the full 95-generator catalog, terrain-fit solver, and procedural mesh builders.

- **Upstream repository:** `https://github.com/maxliebscher/KonstruktJS`
- **Pinned commit:** `05b9cf5c39d4513c89bf5618be7c2c1feae9a08b`
- **Upstream version:** `0.12.1`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`). Split-rail joinery routines in `upstream/fences/` also include MIT-licensed code from Split Rail Fence Lab (`Licenses/SPLIT-RAIL-LICENSE.txt` and `upstream/SPLIT-RAIL-LICENSE.txt`).

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/konstrukt-js/upstream/**` | `src/**` |
| `Packages/konstrukt-js/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/konstrukt-js/upstream/SPLIT-RAIL-LICENSE.txt` | `docs/SPLIT-RAIL-LICENSE.txt` |

Note: Demo-only assets (`demo/plants.glb`, `demo/wildlife.glb`, `demo/cliffs.js`) are intentionally omitted from the vendored runtime tree, matching upstream's npm package boundary.

## Package Layout

- `upstream/` — Verbatim KonstruktJS `src/` runtime modules (all 95 structure generators, terrain/water clearance solver, snapping, finishes, and animation rigs).
- `web/catalog.mjs` — Pure Node-safe metadata catalog of all 95 generators, family groupings, default dimensions, and deterministic terrain-fit helpers.
- `web/index.mjs` — Lucia Engine Three.js runtime adapter re-exporting upstream modules plus `createLuciaKonstrukt` convenience wrapper.
- `Native/` — Native C++20 module (`GePkgModule_KonstruktJs`): full 95-preset catalog, analytical terrain-fit and water-clearance solver, procedural mesh builders (fences, bridges, timber frames, pergolas, pools, playgrounds, masonry, roads, and yard structures), ECS component, extraction system (`ProceduralMeshInstanceService`), and scene schema.
- `Editor/` — Editor module (`GePkgModule_KonstruktJsEditor`): live-preview Inspector (`onPreview`, single-undo-step `onCommit`, `SetOnCancel`, neutral styling, no manual Regenerate button) and component traits/pick integration.
- `Tests/konstrukt-js-package.test.mjs` — Node.js verification tests for vendored modules, catalog parity, and terrain-fit solver.
- `Tests/KonstruktJsTests.cpp` — GTest unit tests for the native C++20 catalog, terrain fitting, mesh builders, hashing, and scene schema serialization.

## Updating From Upstream

1. Check out the desired KonstruktJS revision and compare `src/` against `Packages/konstrukt-js/upstream/`.
2. Copy updated `src/` files and license files verbatim, then update `package.json` `upstream.commit` and this document.
3. Run `node --test Packages/konstrukt-js/Tests/konstrukt-js-package.test.mjs`.
4. Build and run `KonstruktJsTests` when native files are updated.
