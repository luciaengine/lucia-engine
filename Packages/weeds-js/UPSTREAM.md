# WeedsJS Upstream Sync

This package vendors the runtime modules from [WeedsJS](https://github.com/maxliebscher/WeedsJS) under the MIT license so Lucia Engine can export them directly to Three.js and maintain a matching native C++20 procedural vegetation pipeline.

- **Upstream repository:** `https://github.com/maxliebscher/WeedsJS`
- **Pinned commit:** `281e926e51fc6820b292cac3c4196df556bc02d0`
- **Upstream version:** `0.24.1`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, plus third-party attribution in `Licenses/NOTICE.txt` and `upstream/NOTICE`)

## Verbatim Synced Files

All `.js` and `.d.ts` source files from `src/` (180 files including `src/canopy/**`), `LICENSE` (`upstream/LICENSE.txt`), `NOTICE` (`upstream/NOTICE` and `Licenses/NOTICE.txt`), and `package.json` (`upstream/package.json`) are vendored verbatim under `Packages/weeds-js/upstream/`.

## Dual-Target Architecture

- **Web / Three.js target:**
  - `Packages/weeds-js/web/core.mjs` provides zero-dependency helpers and re-exports pure upstream math/pattern modules (`seed.js`, `seasons.js`, `cultivation.js`, `poisson-scatter.js`).
  - `Packages/weeds-js/web/index.mjs` provides the Three.js runtime adapter re-exporting upstream field, grass, crop, vineyard, row-crop, habitat, biome, geometry, and surface modules along with unified ground/wind/season coupling.
- **Native C++20 target:**
  - `Packages/weeds-js/Native/` ports the core botanical catalog (grasses, cereals, pulses, industrial/cover crops, wildflowers, understory, tall grasses, vineyard layouts, produce, aquatic/lagoon species, and surface moss/lichen profiles), deterministic PRNG/noise (`cellSeed`, `random`, cultivation pattern field), wind-sway parameters, procedural mesh builders (grass ribbon clumps, row crops, vineyard trellises and grapevine canopies, wildflower habitats, surface moss/lichen crusts), ECS component (`WeedsField`), scene schema, and `ProceduralMeshInstanceService` extraction system.
  - `Packages/weeds-js/Editor/` provides the real-time live Inspector with preview/commit/cancel undo semantics and no manual regenerate button.

## Updating From Upstream

After reviewing a newer upstream WeedsJS commit:

1. Replace `Packages/weeds-js/upstream/**` (removing obsolete files), `LICENSE.txt`, `NOTICE`, and `package.json` from the upstream `src/` directory and root.
2. Update the pinned commit SHA in `Packages/weeds-js/package.json` and this file.
3. Run `node --test Packages/weeds-js/Tests/weeds-js-package.test.mjs`.
4. Review changes to `blades.js`, `grass.js`, `crops.js`, `stems.js`, `vine-form.js`, `species.js`, `surface-field.js`, `cultivation.js`, `seasons.js`, and `seed.js` for parity with the native C++ port under `Packages/weeds-js/Native/`.

## Upstream Changelog (`67726edff2b0` -> `281e926e51fc`, 10 commits)

- **File rename:** `src/felden-scatter.js` -> `src/poisson-scatter.js` (updated `web/core.mjs` import; `scatterFieldPoisson2D` export preserved).
- **New `NOTICE`:** Attributes beech scaffold layout and reach in `src/beech-growth.js` to ProcThreeTree (MIT License, Copyright 2026 SamG-Coder and contributors). Copied to `Licenses/NOTICE.txt` and `upstream/NOTICE`.
- **Core fixes synced:** `src/stems.js` corrects reed/cattail blade colors (native `WeedsCatalog.cpp` already uses warm greens `0x49713Au` / `0x50732Au`); `src/contacts.js` adds spring-back `swing`/`maxWake`; `src/foliage.js` adds `uploadPrefix()`, `lens` near-camera fade, and shadowed leaf transmission; `src/grass.js` adds `shadeAt`, `castShadow`, `cullTufts`, and `pending`; `src/crops.js` preserves defaults for explicit `undefined` options; `src/rows.js` handles orthographic cameras and per-species transmission materials; `src/arable.js` restricts pattern sampling to the primary valley crop strip; `src/biome.js` and `src/tracks.js` invalidate cached mask samples on `sample()`.
- **Unported new upstream subsystems:** broadleaf canopy generator (`src/canopy/**`, 29 files), mature broadleaf trees and groves (`src/mature*.js`, `src/oak-*.js`, `src/beech-growth.js`, `src/root-collar.js`, `src/trunk-flare.js`, `src/tree-skin.js`, `src/tree-projection.js`, `src/grove-nodes.js`), sprung limbs (`src/limbs*.js`), shadowed backlight transmission (`src/transmission*.js`, `src/leaf-optics.js`), and contact spring-back wake / `lens` fade.
