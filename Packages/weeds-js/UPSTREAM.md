# WeedsJS Upstream Sync

This package vendors the runtime modules from [WeedsJS](https://github.com/maxliebscher/WeedsJS) under the MIT license so Lucia Engine can export them directly to Three.js and maintain a matching native C++20 procedural vegetation pipeline.

- **Upstream repository:** `https://github.com/maxliebscher/WeedsJS`
- **Pinned commit:** `67726edff2b001a8e9339b94774af5aaf0f39a2b`
- **Upstream version:** `0.24.1`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

All `.js` and `.d.ts` source files from `src/` (113 JavaScript modules plus TypeScript declaration files), `LICENSE` (`upstream/LICENSE.txt`), and `package.json` (`upstream/package.json`) are vendored verbatim under `Packages/weeds-js/upstream/`.

## Dual-Target Architecture

- **Web / Three.js target:**
  - `Packages/weeds-js/web/core.mjs` provides zero-dependency helpers and re-exports pure upstream math/pattern modules (`seed.js`, `seasons.js`, `cultivation.js`, `felden-scatter.js`).
  - `Packages/weeds-js/web/index.mjs` provides the Three.js runtime adapter re-exporting upstream field, grass, crop, vineyard, row-crop, habitat, biome, geometry, and surface modules along with unified ground/wind/season coupling.
- **Native C++20 target:**
  - `Packages/weeds-js/Native/` ports the core botanical catalog (grasses, cereals, pulses, industrial/cover crops, wildflowers, understory, tall grasses, vineyard layouts, produce, aquatic/lagoon species, and surface moss/lichen profiles), deterministic PRNG/noise (`cellSeed`, `random`, cultivation pattern field), wind-sway parameters, procedural mesh builders (grass ribbon clumps, row crops, vineyard trellises and grapevine canopies, wildflower habitats, surface moss/lichen crusts), ECS component (`WeedsField`), scene schema, and `ProceduralMeshInstanceService` extraction system.
  - `Packages/weeds-js/Editor/` provides the real-time live Inspector with preview/commit/cancel undo semantics and no manual regenerate button.

## Updating From Upstream

After reviewing a newer upstream WeedsJS commit:

1. Replace `Packages/weeds-js/upstream/*.js`, `*.d.ts`, `LICENSE.txt`, and `package.json` from the upstream `src/` directory and root.
2. Update the pinned commit SHA in `Packages/weeds-js/package.json` and this file.
3. Run `node --test Packages/weeds-js/Tests/weeds-js-package.test.mjs`.
4. Review changes to `blades.js`, `grass.js`, `crops.js`, `stems.js`, `vine-form.js`, `species.js`, `surface-field.js`, `cultivation.js`, `seasons.js`, and `seed.js` for parity with the native C++ port under `Packages/weeds-js/Native/`.
