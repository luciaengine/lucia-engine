# AllWeatherJS Upstream Sync

This package vendors the core rain, runoff, and surface-film modules from [AllWeatherJS](https://github.com/maxliebscher/AllWeatherJS) under the MIT license so Lucia Engine can export them directly to Three.js and track upstream improvements cleanly.

- **Upstream repository:** `https://github.com/maxliebscher/AllWeatherJS`
- **Pinned commit:** `83d7c1a54e65e59843e9aa8ad3bfc93830d09960`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, and `Licenses/AllWeatherJS.txt`; upstream cloud-forms attribution notice copied to `Licenses/NOTICE.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/allweather/upstream/precipitation-core.js` | `src/precipitation-core.js` |
| `Packages/allweather/upstream/precipitation.js` | `src/precipitation.js` |
| `Packages/allweather/upstream/runoff.js` | `src/runoff.js` |
| `Packages/allweather/upstream/rain-skin.js` | `src/rain-skin.js` |
| `Packages/allweather/upstream/LICENSE.txt` | `LICENSE` |
| `Packages/allweather/Licenses/NOTICE.txt` | `NOTICE` (cloud-forms method references) |

## Upstream Changelog (`eb04c91ada..83d7c1a54e`, 14 commits)

- The 4 vendored rain/runoff/rain-skin modules (`precipitation-core.js`, `precipitation.js`, `runoff.js`, `rain-skin.js`) and `LICENSE` are unchanged upstream.
- Upstream added a standalone placeable volumetric cloud-forms subsystem (`src/clouds/forms.js`, `form-*.js`, and 5 binary density volumes under `src/clouds/forms/*.bin`: `congestus`, `kelvin-helmholtz`, `lenticular`, `mammatus`, `supercell`), HDR sky panorama/RGBE export (`panorama.js`, `rgbe.js`), `illumination.js`, `weather/optics.js`, `NOTICE`, and `src/index.d.ts`. These WebGL2/WebGPU cloud-forms modules and binary `.bin` volumes are not yet vendored into this rain/runoff package.
- Upstream `package.json` version bumped to `0.3.0` (`#17`).

## Updating From Upstream

Check whether a local AllWeatherJS checkout differs from the vendored copy:

```bash
python3 Packages/allweather/sync-upstream.py --check /path/to/AllWeatherJS
```

Apply updates from a reviewed upstream revision:

```bash
python3 Packages/allweather/sync-upstream.py --apply /path/to/AllWeatherJS
```

After updating:

1. Run `node --test Packages/allweather/Tests/allweather-package.test.mjs`.
2. Run `node --test Tools/Web/StandaloneThree/export.test.mjs`.
3. If `rain-skin.js`, `runoff.js`, or `precipitation.js` changed behavior, review the corresponding native ports:
   - `Engine/Modules/Rendering/Shaders/Includes/allweather_rain_skin.glsl`
   - `Engine/Source/Engine/Weather/SurfaceRunoffSimulator.cpp`
   - `Engine/Modules/Rendering/Shaders/rain_streaks.vert` and `rain_streaks.frag`
   - `Engine/Modules/Rendering/Shaders/weather_particles.vert` and `weather_particles.frag`
