# SDF & ProcGeo Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Live Data-Driven SDF Scenes | `https://blueprintbin.com/live-data-driven-sdf-scenes` | Flat depth-first CSG/SDF record bytecode evaluated by a fixed non-recursive stack machine and sphere-tracing raymarcher | 100% clean-room MIT original |
| Procedural Rock Formations | `https://blueprintbin.com/procedural-rock-formations` | Plane-cut smooth-unioned ellipsoids, stratified granite/sandstone/limestone displacement, terrain-plane clipping, and watertight dual-grid surface-net extraction | 100% clean-room MIT original |
| Road Junction Meshing | `https://blueprintbin.com/road-junction-meshing` | Incident road ribbon setback, quadratic Bezier kerb corners, flat junction polygon triangulation, and swept sidewalk ribbons | 100% clean-room MIT original |
| Branching SDF Growth | `https://blueprintbin.com/branching-sdf-growth` | Deterministic stem/lateral/bud skeleton with conservative per-subtree bounding spheres and tapered capsule SDF with localized cup/bud modulation | 100% clean-room MIT original |
| Genome-Driven Organism Growth | `https://blueprintbin.com/genome-driven-organism-growth` | Seed-to-species genome resolution, depth-bounded weighted grammar parse tree, grounded articulated skeleton, and tube/ellipsoid skinned mesh | 100% clean-room MIT original |

## Module Layout

- `Native/SdfAndProcgeoTypes.h`: Shared mesh container, settings structs, diagnostics, and deterministic PRNG utilities using Lucia `Mathematics` types.
- `Native/SdfScene.h` / `Native/SdfScene.cpp`: Flat CSG/SDF bytecode builder, non-recursive stack evaluator, finite-difference normal estimation, and sphere-tracing raymarcher.
- `Native/RockFormation.h` / `Native/RockFormation.cpp`: Ellipsoid/cut-plane rock field, stratified noise displacement (`Granite`, `Sandstone`, `Limestone`), terrain clip, and watertight dual-grid surface-net mesher.
- `Native/RoadJunction.h` / `Native/RoadJunction.cpp`: Incident road setback solver, quadratic Bezier kerb builder, `Mathematics::EarClip` junction triangulation, and sidewalk/kerb sweeper.
- `Native/BranchingSdf.h` / `Native/BranchingSdf.cpp`: Deterministic branching skeleton generator, conservative subtree bounding sphere builder, brute-force and culled SDF evaluators.
- `Native/OrganismGrowth.h` / `Native/OrganismGrowth.cpp`: Genome resolver, depth-bounded weighted grammar parser, grounded articulated skeleton builder, and tube/ellipsoid mesh skinner.
- `Native/SdfAndProcgeoModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/SdfAndProcgeoPanel.h` / `Editor/SdfAndProcgeoPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/SdfAndProcgeoEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/SdfAndProcgeoPanel.uxml` / `SdfAndProcgeoPanel.css` / `SdfAndProcgeoChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/SdfAndProcgeoTests.cpp`: Google Test verification suite covering all five subsystems.

## License Compliance

Because all algorithms were implemented strictly from mathematical and architectural specifications without copying any external GPL/AGPL/proprietary code, shaders, or assets, no third-party license text needs to be vendored.
