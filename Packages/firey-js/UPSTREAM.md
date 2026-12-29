# FireyJS Upstream Sync

This package vendors the core real-time fire, smoke, spread front, volcanic molten flow, propulsion exhaust, thermal material, and synthesized stereo audio modules from [FireyJS](https://github.com/maxliebscher/FireyJS) under the MIT license so Lucia Engine can export them directly to Three.js and pair them with a native C++20 procedural geometry, thermal simulation, and acoustic-parameter port.

- **Upstream repository:** `https://github.com/maxliebscher/FireyJS.git`
- **Pinned commit:** `d3d525f7a61bf79b019858e063eab95c5f26e527`
- **Upstream version:** `0.2.0`
- **License:** MIT (`Licenses/LICENSE.txt` and `upstream/LICENSE.txt`)

## Verbatim Vendored Files

All 26 files under `Packages/firey-js/upstream/` are copied verbatim from `src/` at the pinned commit (no dangling relative imports, zero binary assets required for core volumetric effects):

| Local Path | Upstream Path | Purpose |
| --- | --- | --- |
| `upstream/presets.js` | `src/presets.js` | 25 fire emitter presets, 14 linear-radiance color palettes, 3 quality tiers |
| `upstream/math.js` | `src/math.js` | Deterministic PRNG, periodic noise, gust integration, bounded wind history |
| `upstream/thermal.js` | `src/thermal.js` | 5 material thermal models (`wood`, `wax`, `steel`, `copper`, `basalt`), 1D conduction strip, HDR incandescence & temper colors |
| `upstream/acoustics.js` | `src/acoustics.js` | 29 synthesized fire/molten/exhaust audio timbres, resonators, fracture & pocket generators |
| `upstream/sound.js` | `src/sound.js` | Deterministic offline stereo renderer and AudioWorklet parameter layer |
| `upstream/host.js` | `src/host.js` | Weather blackboard reader and host module wrapper |
| `upstream/spread.js` | `src/spread.js` | Fire front spread simulation |
| `upstream/combustion.js` | `src/combustion.js` | Fuel-and-enthalpy 3D field advection, knot split events, jet supply envelopes |
| `upstream/fire.js` | `src/fire.js` | Multi-port fire emitter runtime |
| `upstream/area.js` | `src/area.js` | Spreading area fire runtime |
| `upstream/chimney.js` | `src/chimney.js` | Chimney smoke emitter runtime |
| `upstream/stack.js` | `src/stack.js` | Long stack/funnel plume runtime |
| `upstream/stack-field.js` | `src/stack-field.js` | Stack plume trajectory and shader kernel |
| `upstream/volume.js` | `src/volume.js` | Sliced volumetric flame/exhaust mesh runtime |
| `upstream/flame-field.js` | `src/flame-field.js` | Volumetric flame shader kernel |
| `upstream/exhaust.js` | `src/exhaust.js` | Afterburner, methalox, vacuum nozzle, and Hall thruster shock-pattern kernels |
| `upstream/particles.js` | `src/particles.js` | Spark and vapor particle pools |
| `upstream/shader.js` | `src/shader.js` | Shared WebGL/WebGPU shader material helper |
| `upstream/field.js` | `src/field.js` | Shared 3D flow noise field |
| `upstream/lava.js` | `src/lava.js` | Molten lava channel and magma pool runtime |
| `upstream/lava-field.js` | `src/lava-field.js` | Molten lava crust/glow shader kernel |
| `upstream/channel.js` | `src/channel.js` | Lava channel bed geometry and flow sampling |
| `upstream/ash-field.js` | `src/ash-field.js` | Pyroclastic relief and ash density field |
| `upstream/ash-flow.js` | `src/ash-flow.js` | Pyroclastic current runtime |
| `upstream/volcanic.js` | `src/volcanic.js` | Re-export barrel for `createLava` and `createAshFlow` |
| `upstream/workshop.js` | `src/workshop.js` | Shared procedural surface/material helper used by `lava.js` (`prepareMetal` requires optional `steel.webp`, omitted here) |
| `upstream/LICENSE.txt` | `LICENSE` | Verbatim MIT license notice |

## Updating From Upstream

After updating `Packages/firey-js/upstream/` from a reviewed upstream commit:

1. Update the pinned SHA in `package.json` and this file.
2. Run `node --test Packages/firey-js/Tests/firey-js-package.test.mjs`.
3. Review native C++20 ports if preset definitions, thermal physics, or timbre tables changed:
   - `Packages/firey-js/Native/FireyJsTypes.h`
   - `Packages/firey-js/Native/FireyJsPresets.cpp`
   - `Packages/firey-js/Native/FireyJsThermal.cpp`
   - `Packages/firey-js/Native/FireyJsSimulation.cpp`
   - `Packages/firey-js/Native/FireyJsMeshBuilder.cpp`
   - `Packages/firey-js/Native/FireyJsComponent.h`
   - `Packages/firey-js/Native/FireyJsExtractionSystem.cpp`
   - `Packages/firey-js/Native/FireyJsSceneSchema.cpp`
