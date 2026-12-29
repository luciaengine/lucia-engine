# optimize-three Upstream Sync

This package vendors the dependency-free browser optimization kit from [optimize-three](https://github.com/maxliebscher/optimize-three) under the MIT license so Lucia Engine web exports can attach adaptive quality governance, even vsync frame pacing, idle tab sleep, shader variant pre-warming, static shadow map caching, context loss recovery, and a performance HUD cleanly.

- **Upstream repository:** `https://github.com/maxliebscher/optimize-three.git`
- **Pinned commit:** `58d87e7f330bd6be99c17ae641c2628914ceee8d`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/optimize-three/upstream/frame-loop.js` | `skills/optimize-three/kit/frame-loop.js` |
| `Packages/optimize-three/upstream/gpu-hint.js` | `skills/optimize-three/kit/gpu-hint.js` |
| `Packages/optimize-three/upstream/gpu-profile.js` | `skills/optimize-three/kit/gpu-profile.js` |
| `Packages/optimize-three/upstream/gpu-timer.js` | `skills/optimize-three/kit/gpu-timer.js` |
| `Packages/optimize-three/upstream/index.js` | `skills/optimize-three/kit/index.js` |
| `Packages/optimize-three/upstream/lifecycle.js` | `skills/optimize-three/kit/lifecycle.js` |
| `Packages/optimize-three/upstream/perf-hud.js` | `skills/optimize-three/kit/perf-hud.js` |
| `Packages/optimize-three/upstream/quality.js` | `skills/optimize-three/kit/quality.js` |
| `Packages/optimize-three/upstream/renderer.js` | `skills/optimize-three/kit/renderer.js` |
| `Packages/optimize-three/upstream/shadow-cache.js` | `skills/optimize-three/kit/shadow-cache.js` |
| `Packages/optimize-three/upstream/warmup.js` | `skills/optimize-three/kit/warmup.js` |
| `Packages/optimize-three/upstream/README.md` | `skills/optimize-three/kit/README.md` |
| `Packages/optimize-three/upstream/LICENSE.txt` | `LICENSE` |

Note: `upstream/index.js`, `upstream/renderer.js`, and `upstream/warmup.js` import the peer package `three` (and `three/webgpu` lazily when WebGPU is requested). All other vendored modules have zero imports and execute in both browser and Node.js runtimes.

## Lucia Adapter

- `Packages/optimize-three/web/index.mjs` re-exports the `three`-free upstream modules directly and exposes `attachLuciaOptimizeThree(...)`, `createLuciaQualityLadder(...)`, and `applyLuciaQualityLevel(...)` for integrating with standalone Three.js exports without mutating or prematurely disposing caller-owned scenes.

## Updating From Upstream

1. Clone or fetch the reviewed upstream commit into a temporary directory outside the repository.
2. Copy `skills/optimize-three/kit/*` verbatim into `Packages/optimize-three/upstream/` and `LICENSE` into both `Packages/optimize-three/upstream/LICENSE.txt` and `Packages/optimize-three/Licenses/LICENSE.txt`.
3. Update `upstream.commit` in `Packages/optimize-three/package.json` and the pinned commit SHA above.
4. Run `node --test Packages/optimize-three/Tests/optimize-three-package.test.mjs`.
5. Run `node --test Tools/Web/StandaloneThree/export.test.mjs` once wired into `export.mjs`.

## Integration Notes (Follow-Up)

- `Tools/Web/StandaloneThree/export.mjs`: can resolve `lucia:optimize-three` to `Packages/optimize-three/web/index.mjs` and `optimize-three/<mod>` to `Packages/optimize-three/upstream/<mod>.js`, and emit `OPTIMIZE-THREE-LICENSE.txt` alongside `THREE-LICENSE.txt` when referenced.
- `THIRD_PARTY_NOTICES.md`: add an entry for `optimize-three` (MIT, Copyright (c) 2026 Max Liebscher, `https://github.com/maxliebscher/optimize-three`, referencing `Packages/optimize-three/Licenses/LICENSE.txt`).
