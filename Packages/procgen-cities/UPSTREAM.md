# Procedural Cities Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero AGPL-3.0, GPL, proprietary, or unclear-license source code, shaders, or assets were copied, ported, or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog entries:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| City & Town Generation | `https://blueprintbin.com/city-town-generation` | Blended tensor/density field streamline growth for highways and local streets with intersection snapping/merging and water/slope avoidance | 100% clean-room MIT original |
| Street Block Lot Filling | `https://blueprintbin.com/street-block-lot-filling` | Planar half-edge road face tracing, block insetting, zone assignment (commercial/residential/park), oriented lot packing with setbacks and overlap rejection | 100% clean-room MIT original |
| Lane Graph Generation | `https://blueprintbin.com/lane-graph-generation` | Directed lane synthesis, junction turn connectors (straight/left/right/u-turn), priority tiers, stop-bar markers, and crosswalk markers | 100% clean-room MIT original |
| Building Generation | `https://blueprintbin.com/building-generation` | Footprint-driven massing (podium/shaft/setback floors), facade bay subdivision (windows/doors/walls), and roof synthesis (flat/gabled/hipped) | 100% clean-room MIT original (design concept only; AGPL-3.0 sources strictly excluded) |
| Irregular Relaxed Quad Grid | BlueprintBin irregular relaxed quad grid specification | Hex-ring triangle subdivision, random triangle-pair merging, all-quad refinement, and Laplacian/edge-length relaxation for organic town plots | 100% clean-room MIT original (design concept only; proprietary/unclear-license sources strictly excluded) |
| Modular Structure Assembly | `https://blueprintbin.com/modular-structure-assembly` | Recursive weighted-random voxel piece assembly snapping typed origin/connector markers with occupancy collision and bounds validation | 100% clean-room MIT original |

## Explicit License Exclusions

- **AGPL-3.0 repositories**: Any external building-generation implementation released under AGPL-3.0 or GPL was **strictly excluded**. Only general urban-grammar concepts (podium/shaft/crown setbacks, facade bay rhythm, flat/gabled/hipped roofs) were authored from scratch.
- **Proprietary and unclear-license references**: Any external irregular-grid or modular-builder showcase without a clear permissive license was **strictly excluded**. The hex-subdivide, pair-merge, midpoint-quad split, and Laplacian/edge-length relaxation pipeline was authored entirely from standard computational geometry first principles.

## Module Layout

- `Native/ProcgenCitiesTypes.h`: Shared settings, metrics, deterministic PRNG, geometry helpers, and result structures.
- `Native/RoadNetwork.{h,cpp}`: Tensor/density field evaluation, streamline growth, intersection snapping, segment splitting, water and slope avoidance.
- `Native/BlockLotFiller.{h,cpp}`: Planar face extraction, polygon insetting, zoning assignment, and oriented lot packing with SAT overlap rejection.
- `Native/LaneGraph.{h,cpp}`: Directed road lanes, Bezier junction turn connectors, priority rules, stop bars, and crosswalks.
- `Native/BuildingGrammar.{h,cpp}`: Footprint massing floors, facade bay openings, and flat/gabled/hipped roof mesh generation.
- `Native/IrregularQuadGrid.{h,cpp}`: Concentric hex-ring triangulation, random pair merging, quad refinement, and Laplacian/edge-length relaxation.
- `Native/ModularAssembly.{h,cpp}`: Weighted-random recursive voxel piece growth with typed connector snapping and collision/bounds checks.
- `Native/ProcgenCitiesPipeline.{h,cpp}`: End-to-end generator coordinating all six systems and computing summary metrics.
- `Native/ProcgenCitiesModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/ProcgenCitiesPanel.{h,cpp}`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` snapshot integration.
- `Editor/ProcgenCitiesEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/`: Monochrome tab icon SVG, chrome stylesheet, panel UXML layout, and single-selector theme-variable CSS.
- `Tests/ProcgenCitiesTests.cpp`: Google Test suite covering all six generators, determinism, geometry quality, and invalid-input safety.

## License Compliance

All code, assets, and tests in this package are original works created cleanly under the Lucia Engine MIT license. No external AGPL/GPL/proprietary code, shaders, or assets were copied, so no third-party license text needs to be vendored.
