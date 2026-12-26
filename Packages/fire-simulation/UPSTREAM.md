# Fire Simulation Package — Provenance & Design Notes

This package is a **100% clean-room original MIT implementation** written from scratch for Lucia Engine. No external source code, shaders, textures, or assets were copied or adapted from third-party repositories.

## Architectural References

- **Volumetric Fire Rendering** — BlueprintBin `/volumetric-fire-rendering`
  - Architectural concepts referenced: sheared wind-aligned bounding box intersection, multi-octave noise domain-warped procedural flame density field, Beer-Lambert transmittance ray integration, and physically motivated blackbody radiation color ramp.
- **Fire Spread Simulation** — BlueprintBin `/fire-spread-simulation`
  - Architectural concepts referenced: fixed 60 Hz double-buffered cellular grid with heat conduction and wind-biased convection, per-cell fuel consumption and moisture latent-heat quenching, semi-Lagrangian smoke advection with dissipation, stateless hashed deterministic ember hop events, and bounded flame/smoke/ember instance extraction for rendering.

## License

- **License:** MIT (Lucia Engine first-party package)
- **Provenance status:** Clean-room original C++20 and GLSL 450 implementation.
- **Third-party notices required:** None (`THIRD_PARTY_NOTICES.md` requires no entry for clean-room original work).

## Package Layout

| Path | Role |
| --- | --- |
| `Native/FireSpreadGrid.h`, `Native/FireSpreadGrid.cpp` | 60 Hz double-buffered fire spread, fuel/moisture, smoke advection, ember hops, bounded instance extraction |
| `Native/VolumetricFireParams.h`, `Native/VolumetricFireParams.cpp` | Sheared-box ray-integrated procedural flame evaluator (CPU reference) and blackbody color ramp |
| `Native/FireSimulationModuleInit.cpp` | Runtime plugin registration (`Plugins::IEnginePlugin`) |
| `Shaders/volumetric_fire.frag` | Clean GLSL 450 fragment shader implementing matching sheared-box ray-integrated flame evaluation |
| `Editor/FireSimulationPanel.h`, `Editor/FireSimulationPanel.cpp` | Native `Editor::AssetBoundDockPanel` with `UndoRedoService` and `InspectorSection` controls |
| `Editor/FireSimulationEditorModuleInit.cpp` | Editor panel registration (`Editor::EditorPanelRegistry`) and editor plugin registration |
| `Assets/UI/FireSimulationPanel.uxml`, `Assets/UI/FireSimulationPanel.css` | Panel layout and stylesheet (one selector per rule, CSS theme variables only) |
| `Tests/FireSimulationTests.cpp` | Google Test suite verifying spread, moisture, wind, burnout, ember determinism, smoke bounds/conservation, and volumetric rendering |
