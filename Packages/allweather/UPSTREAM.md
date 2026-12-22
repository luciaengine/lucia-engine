# AllWeatherJS Upstream Sync

This package vendors the core rain, runoff, and surface-film modules from [AllWeatherJS](https://github.com/maxliebscher/AllWeatherJS) under the MIT license so Lucia Engine can export them directly to Three.js and track upstream improvements cleanly.

- **Upstream repository:** `https://github.com/maxliebscher/AllWeatherJS`
- **Pinned commit:** `4876307de96e7be156c8932195aa4bba9bb71f4f`
- **License:** MIT (`Licenses/LICENSE.txt`, `upstream/LICENSE.txt`, and `Licenses/AllWeatherJS.txt`)

## Verbatim Synced Files

| Local Path | Upstream Path |
| --- | --- |
| `Packages/allweather/upstream/precipitation-core.js` | `src/precipitation-core.js` |
| `Packages/allweather/upstream/precipitation.js` | `src/precipitation.js` |
| `Packages/allweather/upstream/runoff.js` | `src/runoff.js` |
| `Packages/allweather/upstream/rain-skin.js` | `src/rain-skin.js` |
| `Packages/allweather/upstream/LICENSE.txt` | `LICENSE` |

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
