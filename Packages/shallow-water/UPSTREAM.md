# Realistic Water / Water Shader Lab (Shallow Water) Upstream Sync

This package vendors the core simulation, breaking sheets, ballistic spray, caustics, two-pass refracted wave-light caustics, and pond shading modules from [dxu/wobble-fx/realistic-water](https://github.com/dxu/wobble-fx/tree/main/realistic-water) (successor to [dxu/water-shader-lab](https://github.com/dxu/water-shader-lab)) under the MIT license so Lucia Engine can export them directly to Three.js and track upstream improvements cleanly.

- **Upstream repository:** `https://github.com/dxu/wobble-fx/tree/main/realistic-water` (previously `https://github.com/dxu/water-shader-lab` at `bf1067cab3e03102cfd21e085b76300ed6147f71`)
- **Pinned commit:** `d5b1d662859a0cbd421bcb8e885ae4158655eb4d`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, `upstream/HASH-LICENSE.txt`, and `Licenses/WaterShaderLab-MIT.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/shallow-water/upstream/waves.js` | `docs/waves.js` |
| `Packages/shallow-water/upstream/wave-grid.mjs` | `docs/wave-grid.mjs` |
| `Packages/shallow-water/upstream/wave-light.mjs` | `docs/wave-light.mjs` |
| `Packages/shallow-water/upstream/sheets.mjs` | `docs/sheets.mjs` |
| `Packages/shallow-water/upstream/spray.mjs` | `docs/spray.mjs` |
| `Packages/shallow-water/upstream/pond.mjs` | `docs/pond.mjs` |
| `Packages/shallow-water/upstream/sun.mjs` | `docs/sun.mjs` |
| `Packages/shallow-water/upstream/breakdown.mjs` | `docs/breakdown.mjs` |
| `Packages/shallow-water/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/shallow-water/upstream/HASH-LICENSE.txt` | `docs/vendor/HASH-LICENSE.txt` |

## Updating From Upstream

Check whether a local `wobble-fx/realistic-water` or `water-shader-lab` checkout differs from the vendored copy:

```bash
python3 Packages/shallow-water/sync-upstream.py --check /path/to/wobble-fx/realistic-water
```

Apply updates from a reviewed upstream revision:

```bash
python3 Packages/shallow-water/sync-upstream.py --apply /path/to/wobble-fx/realistic-water
```

After updating:

1. Run `node --test Packages/shallow-water/Tests/shallow-water-package.test.mjs`.
2. Run `node --test Tools/Web/StandaloneThree/export.test.mjs`.
3. Review the corresponding native C++ and GLSL ports for behavioral changes:
   - `Engine/Modules/Ocean/Include/Components/Rendering/ShallowWater.h`
   - `Engine/Modules/Ocean/Source/ShallowWaterSimulation.cpp`
   - `Engine/Modules/Ocean/Source/ShallowWaterSpray.cpp`
   - `Engine/Modules/Ocean/Source/ShallowWaterRenderFeature.cpp`
   - `Engine/Modules/Ocean/Source/Systems/ShallowWaterSystem.cpp`
   - `Engine/Modules/Rendering/Shaders/shallow_water_wave_propagate.comp`
   - `Engine/Modules/Rendering/Shaders/shallow_water_wave_pack.comp`
   - `Engine/Modules/Rendering/Shaders/shallow_water_wave_light_x.comp`
   - `Engine/Modules/Rendering/Shaders/shallow_water_wave_light_z.comp`
   - `Engine/Modules/Rendering/Shaders/shallow_water_surface.vert` and `shallow_water_surface.frag`
   - `Engine/Modules/Rendering/Shaders/shallow_water_sheet.vert` and `shallow_water_sheet.frag`
   - `Engine/Modules/Rendering/Shaders/shallow_water_droplet.vert` and `shallow_water_droplet.frag`
