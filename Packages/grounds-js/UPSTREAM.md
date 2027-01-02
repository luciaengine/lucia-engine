# GroundsJS Upstream Sync

This package vendors the core heightfield, contact stamping, and reactive deformation modules from [GroundsJS](https://github.com/maxliebscher/GroundsJS) under the Apache License 2.0, paired with a native C++20 port of the 58-surface catalog, reactive deformation solver, procedural mesh builder, ECS extraction system, and live editor inspector.

- **Upstream repository:** `https://github.com/maxliebscher/GroundsJS.git`
- **Pinned commit:** `e15331abab63df9a1766f6d3fc99f84ce6c9c867`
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
| `upstream/lighting.js` | `src/lighting.js` |
| `upstream/validation.js` | `src/validation.js` |
| `upstream/LICENSE.txt` | `LICENSE` |
| `upstream/NOTICE` | `NOTICE` |

## Upstream Changelog (`eee4dfd0efb3` -> `e15331abab63`, 14 commits)

- **Vendored runtime changes:** `src/quality.js` adds `triangleLimit = 495000` and `qualitySettings(name)`; `src/hash.js` adds `hashValues(h, out)` and optional `out` buffer for `hash4()`; `src/height.js` adds optional `out` buffer for `normal()`; `src/tracks.js` switches `TRACK_GLSL` to `linearField` and replaces `pow(..., 2.)` with `side*side`; `src/surfaces/base.js` adds `SUN_JOINTS`/`SUN_SNOW`, `jointLight()`, `gFace()`, and upgraded sawn-timber `gWood()`; `src/reactive/grain.js` sets `anisotropy = 8`; `src/reactive/index.js` and `src/reactive/shaders.js` integrate scene lighting via new transitive modules `src/lighting.js` and `src/validation.js`, transform camera focus into group-local space, refine snow flake micro-relief, and upgrade wet mud crumb parallax and grazing sun/sky reflections.
- **Unported new upstream subsystems (outside the vendored heightfield/reactive subset):** beech floor and meadow soil (`src/soil/*`), living moss (`src/moss-*.js`, `src/nodes/moss.js`), snow optical/habit modules (`src/snow/*`, `src/nodes/snow.js`), expanded litter (`src/litter/*`), worker builds (`src/worker.js`, `src/prepared.js`), and resource ownership (`src/ownership.js`).
- **License note:** Upstream remains **Apache-2.0** (`LICENSE` and `NOTICE` unchanged).

## Attribution

GroundsJS — Copyright 2026 Max Liebscher (`https://github.com/maxliebscher/GroundsJS`), licensed under the Apache License, Version 2.0.

## Verification

Run the web package tests with:

```bash
node --test Packages/grounds-js/Tests/grounds-js-package.test.mjs
```

Native C++20 tests are defined in `Packages/grounds-js/CMakeLists.txt` as target `GroundsJsTests`.
