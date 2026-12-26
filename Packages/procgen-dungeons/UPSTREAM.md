# Procgen Dungeons Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL-3.0, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Explicit AGPL-3.0 Exclusion

The Dungeon Generation reference category includes external tools licensed under AGPL-3.0. **No code, data structures, heuristics, or assets from any AGPL-3.0 repository or tool were inspected, copied, or adapted.** The dungeon generator in `Native/DungeonGenerator.{h,cpp}` is an original clean-room implementation built strictly from standard textbook algorithms (BSP partitioning, Poisson disk spacing, Bowyer-Watson Delaunay triangulation, Kruskal minimum spanning tree, A* grid routing, cellular automata smoothing, and BFS reachability repair).

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog concepts:

| BlueprintBin Reference | URL | Package Capability | License / Clean-Room Status |
| --- | --- | --- | --- |
| Wave Function Collapse | `https://blueprintbin.com/wave-function-collapse` | Weighted tile-adjacency WFC solver with Shannon entropy selection, arc-consistency propagation queue, deterministic seeded RNG, contradiction detection, and backtracking restart | 100% clean-room MIT original |
| Markov Rewrite Rules | `https://blueprintbin.com/markov-rewrite-rules` | Ordered probabilistic 2D grid subgrid pattern rewrite rules with wildcards, optional 90-degree rotations, priority groups, random match selection, and iteration cap | 100% clean-room MIT original |
| Dungeon Generation | `https://blueprintbin.com/dungeon-generation` | Multi-mode dungeon generator (BSP rooms, Poisson rooms with Delaunay/MST + loop edges + A* corridors, cellular-automata caverns) guaranteeing 100% reachability from start | 100% clean-room MIT original (zero AGPL-3.0 code) |
| Level Graph Chain Decomposition | `https://blueprintbin.com/level-graph-chain-decomposition` | Outward decomposition of connected room graphs into ordered small cycle ears and tree paths from a seed room | 100% clean-room MIT original |
| Room Configuration Spaces | `https://blueprintbin.com/room-configuration-spaces` | Exact integer line segments of every offset where compatible room doors coincide without footprint overlap | 100% clean-room MIT original |
| Rectilinear Polygon Partitioning | `https://blueprintbin.com/rectilinear-polygon-partitioning` | Minimum-count rectangle partitioning of hole-free axis-aligned integer polygons via concave-corner chord conflict graph and bipartite maximum independent set | 100% clean-room MIT original |

## Module Layout

- `Native/Grid2D.h`: Shared integer geometry primitives (`IntPoint`, `IntRect`, `Grid2D<T>`, `DeterministicRng`).
- `Native/WaveFunctionCollapse.{h,cpp}`: Weighted tile-adjacency WFC solver with backtracking.
- `Native/MarkovRewrite.{h,cpp}`: Ordered probabilistic 2D grid rewrite rule engine.
- `Native/DungeonGenerator.{h,cpp}`: Connected BSP, Poisson+Delaunay/MST+A*, and cellular-automata cavern generator.
- `Native/GraphChainDecomposition.{h,cpp}`: Seed-outward cycle and tree chain decomposition for room graphs.
- `Native/RoomConfigSpace.{h,cpp}`: Exact door-aligned non-overlapping configuration-space offset segments.
- `Native/RectilinearPartition.{h,cpp}`: Exact minimum-count rectilinear polygon rectangle partitioning.
- `Native/ProcgenDungeons.{h,cpp}`: Umbrella preview metrics and shared settings/telemetry definitions.
- `Native/ProcgenDungeonsModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/ProcgenDungeonsPanel.{h,cpp}`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/ProcgenDungeonsEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/ProcgenDungeonsPanel.uxml` / `ProcgenDungeonsPanel.css` / `ProcgenDungeonsChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/ProcgenDungeonsTests.cpp`: Google Test verification suite covering all six algorithms.

## License Compliance

All source files and SVG assets in this package are original MIT-licensed Lucia Engine code. No GPL, AGPL, proprietary, or external third-party material is included or required, so no external license text needs to be vendored.
