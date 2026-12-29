# GroundsJS Upstream Sync

This package vendors the core heightfield, contact stamping, and reactive deformation modules from [GroundsJS](https://github.com/maxliebscher/GroundsJS) under the Apache License 2.0, paired with a native C++20 port of the 58-surface catalog, reactive deformation solver, procedural mesh builder, ECS extraction system, and live editor inspector.

- **Upstream repository:** `https://github.com/maxliebscher/GroundsJS.git`
- **Pinned commit:** `eee4dfd0efb38089d8eda4dfe4fd87df71a79129`
- **License:** Apache-2.0 (`Licenses/LICENSE.txt`, `Licenses/NOTICE.txt`, `upstream/LICENSE.txt`, `upstream/NOTICE`)

## Verbatim Vendored Files

| Local Path | Upstream Path |
| --- | --- |
| `upstream/hash.js` | `src/hash.js` |
| `upstream/quality.js` | `src/quality.js` |
| `upstream/shapes.js` | `src/shapes.js` |
| `upstream/transition.js` | `src/transition.js` |
| `upstream/basins.js` | `src/basins.js` |
| `upstream/grid.js` | `src/grid.js` |
| `upstream/sole.js` | `src/sole.js` |
| `upstream/tracks.js` | `src/tracks.js` |
| `upstream/walking.js` | `src/walking.js` |
| `upstream/height.js` | `src/height.js` |
| `upstream/surfaces/base.js` | `src/surfaces/base.js` |
| `upstream/reactive/terrain.js` | `src/reactive/terrain.js` |
| `upstream/reactive/stamp.js` | `src/reactive/stamp.js` |
| `upstream/reactive/history.js` | `src/reactive/history.js` |
| `upstream/reactive/field.js` | `src/reactive/field.js` |
| `upstream/reactive/shaders.js` | `src/reactive/shaders.js` |
| `upstream/reactive/crust.js` | `src/reactive/crust.js` |
| `upstream/reactive/grain.js` | `src/reactive/grain.js` |
| `upstream/reactive/mesh.js` | `src/reactive/mesh.js` |
| `upstream/reactive/index.js` | `src/reactive/index.js` |
| `upstream/LICENSE.txt` | `LICENSE` |
| `upstream/NOTICE` | `NOTICE` |

## Attribution

GroundsJS — Copyright 2026 Max Liebscher (`https://github.com/maxliebscher/GroundsJS`), licensed under the Apache License, Version 2.0.

## Verification

Run the web package tests with:

```bash
node --test Packages/grounds-js/Tests/grounds-js-package.test.mjs
```

Native C++20 tests are defined in `Packages/grounds-js/CMakeLists.txt` as target `GroundsJsTests`.
