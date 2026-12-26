# Hydrology & Rivers Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero AGPL-3.0, GPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References & License Exclusion

The capabilities implemented cleanly in this package correspond to the following architectural design concepts:

| BlueprintBin Concept | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Drainage and Lake Hydrology | `https://blueprintbin.com/drainage-and-lake-hydrology` | Min-heap priority-flood depression filling, cycle-free D8 flow routing, topologically sorted flow accumulation, and runoff-vs-evaporation lake classification (`SpillingLake`, `EndorheicLake`, `DryBasin`) | 100% clean-room MIT original (zero AGPL-3.0 code copied) |
| Vector River Networks | `https://blueprintbin.com/vector-river-networks` | High-discharge reach extraction, Strahler stream ordering, discharge-scaled widths, confined curvature-driven meander migration with pinch cutoffs, and monotonic U/V/terraced valley carving | 100% clean-room MIT original (zero AGPL-3.0 code copied) |

### Explicit AGPL-3.0 Exclusion

Upstream terrain/hydrology tools referenced by these catalog concepts carry **AGPL-3.0** (strong copyleft) terms. **No code, data tables, formulas copied from source files, shaders, or assets from any AGPL-3.0 repository were read for copying or incorporated into this package.** Every algorithm here is derived independently from standard published geomorphology principles (priority-flood depression filling, D8 DAG routing, Strahler ordering, open-water mass balance, and curvature-driven bend migration).

## Module Layout

- `Native/HydrologySolver.h` / `Native/HydrologySolver.cpp`: Heightfield presets, priority-flood depression filling, cycle-free D8 routing, topological accumulation, and mass-conserving lake water balance.
- `Native/VectorRiverNetwork.h` / `Native/VectorRiverNetwork.cpp`: Vector reach extraction, Strahler ordering, confined curvature meander migration with oxbow pinch cutoffs, and U/V/terraced valley carving.
- `Native/HydrologyRiversModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/HydrologyRiversPanel.h` / `Editor/HydrologyRiversPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration and live telemetry.
- `Editor/HydrologyRiversEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/HydrologyRiversPanel.uxml` / `HydrologyRiversPanel.css` / `HydrologyRiversChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/HydrologyRiversTests.cpp`: Google Test suite verifying priority-flood outlet routing, accumulation monotonicity, mass conservation, lake classification, Strahler ordering, confined meander migration, and monotonic riverbed carving.

## License Compliance

Because every line in this package is an original clean-room MIT implementation written from first principles, no AGPL-3.0 or GPL obligations apply and no third-party license text needs to be vendored.
