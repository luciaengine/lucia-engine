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

## Film stocks

[FilmStocks](FilmStocks/) contains 49 optional display LUTs for the Film Simulation package.
Copy the entire `FilmStocks/Assets/Film Stocks` folder into your project's `Assets` folder.
Keep the license and change record with the tables. On a Post Process Volume, add **Film Simulation**,
choose **Film Stock** and **Process**, then adjust **Stock Mix**. **Original** keeps the default look.

The 49 combinations reproduce 46 distinct grades. On **Tri-X 400 B&W**, **Lab Scan**, **Print 2383**
and **Print 3513** give the same result. **Silver B&W** also matches across **Vision3 250D** and **Tri-X 400 B&W**.

## Editor scenes

Open any of these scenes from Lucia Editor (`File -> Open Scene...` or `--project Apps/Editor/Player --scene <path>`):

| Scene | What it shows |
|---|---|
| `Examples/Scenes/StormCoastWeatherDemo.scene` | Stormy coastal CBT terrain overlook with rain shelter puddle contrast, `WeatherManager`-driven thunderhead `VolumetricClouds` morphology, `CloudShadowMap` & panorama IBL coupling, `LightningBolt` strikes + exposure hold, `HDRRainStreaks`, `OceanRenderer` wind speed, coastal `TerrainGrass`, OpenPBR Specular AA / SSSR showcase spheres, HZB Contact GI + DDGI, and anti-ringing CAS. |
| `Examples/Scenes/NightSkyMilkyWayDemo.scene` | Moonlit observatory courtyard showcasing the procedural Milky Way band and Great Rift (`SkyEnvironment.MilkyWayIntensity`), cloud panorama IBL, warm lantern DDGI bounce + HZB Contact GI, SSSR, and anti-ringing CAS. |

### Procedural Foliage Recipes (`Examples/Foliage/`)

Data-driven foliage recipes loaded via `TerrainGrass::LoadTerrainGrassRecipeFile` (`.grass`) and `EZTree::LoadSpeciesRecipeFile` (`.species`):

- `Examples/Foliage/CoastalStormGrass.grass` — Wind-swept coastal storm tussock grass matching `StormCoastWeatherDemo.scene`.
- `Examples/Foliage/AlpineMeadow.grass` — Dense sub-alpine meadow grass with wide per-tuft hue variation.
- `Examples/Foliage/WindSweptCoastPine.species` — Wind-bent coastal evergreen pine inheriting `pine_medium` with ClusterLOD thinning metadata.
- `Examples/Foliage/AncientOak.species` — Gnarled canopy oak inheriting `oak_large` with ClusterLOD thinning metadata.

[Station courtyard weather demo](../Tests/EditorHarness/planar-rain/README.md#station-courtyard-weather-demo) shows rain, snow, hail, mist and puddle reflections. Two iron gates show how overhead shelter affects wetness and long-term rust.
