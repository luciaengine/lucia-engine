# Examples

Standalone programs that host the engine outside the Editor and Player. Build them with
`-DBUILD_EXAMPLES=ON`; they land under `build/<preset>/bin/<Config>/Demos/`.

| Target | What it shows |
|---|---|
| `PhysicsFallingSpheresDemo` | A minimal host: a `Platform::Window`, a `RenderDeviceContext` with `RenderServices`, an immediate-mode render graph frame, an ECS world running the transform, render-extraction and PhysicsECS systems, and a field of Jolt-simulated spheres falling onto a plane. `R` resets, `Esc` quits. |

```bash
cmake --preset vs2026-x64-local -DBUILD_EXAMPLES=ON
cmake --build --preset vs2026-x64-local --config DebugFast --target PhysicsFallingSpheresDemo
```

Engine API usage that a test already covers belongs in that test, not here.

## Editor scenes

Open any of these scenes from Lucia Editor (`File -> Open Scene...` or `--project Apps/Editor/Player --scene <path>`):

| Scene | What it shows |
|---|---|
| `Examples/Scenes/StormCoastWeatherDemo.scene` | Stormy coastal CBT terrain overlook with rain shelter puddle contrast, `WeatherManager`-driven thunderhead `VolumetricClouds` morphology and `OceanRenderer` wind speed, OpenPBR Specular AA / SSSR showcase spheres, HZB Contact GI + DDGI, and anti-ringing CAS. |
| `Examples/Scenes/NightSkyMilkyWayDemo.scene` | Moonlit observatory courtyard showcasing the procedural Milky Way band and Great Rift (`SkyEnvironment.MilkyWayIntensity`), cloud panorama IBL, warm lantern DDGI bounce + HZB Contact GI, SSSR, and anti-ringing CAS. |

[Station courtyard weather demo](../Tests/EditorHarness/planar-rain/README.md#station-courtyard-weather-demo) shows rain, snow, hail, mist and puddle reflections. Two iron gates show how overhead shelter affects wetness and long-term rust.
