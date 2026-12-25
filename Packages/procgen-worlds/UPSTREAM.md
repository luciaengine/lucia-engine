# Procgen Worlds Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| World Map Generation | `https://blueprintbin.com/world-map-generation` | Seeded fBM continents with radial falloff, elevation/moisture/temperature fields, biome classification, Voronoi region partitioning, and downhill river tracing | 100% clean-room MIT original |
| Procedural Planets | `https://blueprintbin.com/procedural-planets` | Seamless 3D spherical-noise fields sampled over a deduplicated subdivided icosphere with zero polar seam distortion, solved sea-level ocean fraction, polar ice caps, and biomes | 100% clean-room MIT original |
| Map Border Rendering | `https://blueprintbin.com/map-border-rendering` | Jump Flood Algorithm (JFA) territory boundary seeding and O(log N) nearest-seed flooding producing clamped/signed Euclidean SDFs for variable-width antialiased outlines | 100% clean-room MIT original |
| Map Label Placement | `https://blueprintbin.com/map-label-placement` | Interior pole-of-inaccessibility lookup, thick-axis orientation scoring, border-safe straight/curved quadratic spline baseline fitting, and overlap resolution | 100% clean-room MIT original |

## Module Layout

- `Native/ProcgenWorlds.h` / `Native/ProcgenWorlds.cpp`: Pure C++20 CPU implementations of world map generation, spherical procedural planets, Jump Flood border SDFs, and curved map label placement using Lucia `Mathematics::Vector2`, `Mathematics::Vector3`, and `ColorLinear` types.
- `Native/ProcgenWorldsModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/ProcgenWorldsPanel.h` / `Editor/ProcgenWorldsPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/ProcgenWorldsEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/ProcgenWorldsPanel.uxml` / `ProcgenWorldsPanel.css` / `ProcgenWorldsChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/ProcgenWorldsTests.cpp`: Google Test verification suite covering world map biome determinism and ocean fraction, spherical planet seam continuity and polar caps, JFA border SDF accuracy versus brute-force Euclidean distance, and curved map label interior containment and non-overlap.

## License Compliance

Because all algorithms were implemented strictly from mathematical and architectural specifications without copying any external code, shaders, or assets, no third-party license obligation applies and no third-party license text needs to be vendored.
