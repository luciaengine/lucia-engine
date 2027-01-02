# animaJS Upstream Sync

This package vendors the core runtime ES modules from [animaJS](https://github.com/maxliebscher/animaJS) (v0.7.1) under the MIT license for Lucia Engine Three.js web exports and provides a native C++20 procedural wildlife port covering the full 329-species taxonomy (55 packs across birds, insects, mammals, amphibians, reptiles, fish, molluscs, annelids, cnidarians, crustaceans, and echinoderms), archetype proportions, articulated body/limb/wing/tail mesh builders, biome suitability filtering, and gait/flight/swim/hop/slither/glide/pulse/undulate/sidestep phase animation evaluation.

- **Upstream repository:** `https://github.com/maxliebscher/animaJS`
- **Pinned commit:** `82d0bf20c10919cd3d7af8f607e614a604e2c905`
- **Upstream version:** `0.7.1`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, and upstream notices in `Licenses/THIRD_PARTY.md`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/anima-js/upstream/*.js` | `src/*.js` (all 106 runtime ES modules) |
| `Packages/anima-js/upstream/package.json` | `package.json` |
| `Packages/anima-js/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/anima-js/Licenses/THIRD_PARTY.md` | `THIRD_PARTY.md` |

Note: Binary GLB packs (`assets/*.glb`) and optional sculpted hero assets (`extras/sculpts/*.glb`) are NOT committed inside this repository. Instead, the native C++20 module downloads them on demand from the Lucia fork [`https://github.com/lucia-engine/animaJS`](https://github.com/lucia-engine/animaJS) (`main`, matching upstream v0.7.1 commit `82d0bf20c10919cd3d7af8f607e614a604e2c905`) into a persistent local cache (`~/Library/Caches/LuciaEngine/anima-js/v0.7.1/` on macOS, `%LOCALAPPDATA%/LuciaEngine/anima-js/v0.7.1/` on Windows, `~/.cache/lucia-engine/anima-js/v0.7.1/` on Linux). Native rendering supports full linear per-vertex `Mesh::Color0` colors for all 55 GLB packs and embedded `baseColorTexture` (`albedoMap`) PBR textures for the 12 sculpted hero models, with smooth procedural fallback meshes when offline. All 329 pre-baked 144×96 species preview thumbnails are bundled under `Assets/Thumbnails/` so the Species dropdown shows accurate colored/textured previews before any GLB is downloaded.

## Package Layout

- `upstream/` — Verbatim animaJS `src/*.js` runtime modules (taxonomy, biome ecology, gait/flight/swim kinematics, joint solvers, wildlife simulation, and batching).
- `web/core.mjs` — Dependency-free Node-safe metadata helpers, biome filtering, archetype proportions, and phase animation evaluator matching the native C++20 port.
- `web/index.mjs` — Lucia Engine Three.js runtime adapter re-exporting upstream modules plus `createLuciaAnima` convenience lifecycle wrapper.
- `Native/` — Native C++20 module (`GePkgModule_AnimaJs`): full 329-species catalog across 55 packs, biome suitability filter, archetype proportions, procedural animation phase evaluator, on-demand GLB downloader/cache/parser (`AnimaJsAssetCache`), linear vertex-color and embedded-texture mesh builder (`AnimaJsMeshBuilder`), shared 144×96 thumbnail rasterizer (`AnimaJsThumbnailRaster`), ECS component, extraction system (`ProceduralMeshInstanceService` with dynamic `RGBA8_SRGB` texture upload and `MaterialOverrideGuid` caching), and scene schema.
- `Assets/Thumbnails/` — 329 pre-baked 144×96 PNG species thumbnails rendered from the vertex-colored GLB packs and sculpted textured hero models on `lucia-engine/animaJS`.
- `Editor/` — Editor module (`GePkgModule_AnimaJsEditor`): real-time live-preview Inspector (`onPreview`, single-undo-step `onCommit`, `SetOnCancel`, neutral styling, GLB download status, retry/download control, and sculpted hero toggle) with instant bundled dropdown thumbnails and component traits/pick integration.
- `Tests/anima-js-package.test.mjs` — Node.js tests for vendored modules, taxonomy parity, ecology filtering, gait tracks, and phase animation evaluation.
- `Tests/AnimaJsTests.cpp` — GTest unit tests for the native C++20 catalog, biome suitability, archetype proportions, motion evaluation, mesh builder, hashing, scene schema round-trip, and headless extraction system.

## Upstream Changelog (`197ab39a69..82d0bf20c1`, 8 commits)

- Added river and coastal wildlife packs (`marine`, `coast`, +11 species: 318 -> 329, 53 -> 55 packs), `sea` biome (`Coastal waters`), `makeFishSchool`, and aquatic/coastal motion/instancing/skinning modules (`aquatic-instances.js`, `aquatic-skin.js`, `coast.js`, `crab.js`, `ray.js`, `school.js`, `seal.js`, `swim.js`, `coat-maps.js`) (`#25`).
- Fixed path handling (`followPath`, `odometer`), `paddlePhase`, `liveSite` symbol reads, refuge `crowding`, `strikeable`, `atNest`, early-update `remember()` interpolation, bounds clamping (`safeX`/`safeZ`), `updatePatch` capacity clamping, `spatialIndex` `kept` count, `farBatch` shadow forwarding, and frustum culling scaling (`#26`).
- Added standalone high-detail red stag study modules (`stag.js`, `stag-*.js`) and updated `THIRD_PARTY.md` (`#27`, `#28`, `#29`, `#30`).
- Native parity: updated `AnimaJsTypes.h`, `AnimaJsCatalogData.inl`, `AnimaJsCatalog.cpp`, `AnimaJsMotion.cpp`, `AnimaJsInspector.cpp`, and `AnimaJsTests.cpp` for all 329 species / 55 packs / `Sea` biome / new kinds and motions. The standalone red stag hero study (`stag*.js`) and aquatic schooling/skinning Three.js modules are not yet ported to native C++.

## Updating From Upstream

1. Check out the desired animaJS revision and compare `src/*.js` against `Packages/anima-js/upstream/`.
2. Copy updated `src/*.js` files and license/notice files verbatim, then update `package.json` `upstream.commit` and this document.
3. Run `node --test Packages/anima-js/Tests/anima-js-package.test.mjs`.
4. Build and run `AnimaJsTests` when native files are updated.
