# Voxel World Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL-3.0, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly from first principles in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Voxel Meshing | `https://blueprintbin.com/voxel-meshing` | Per-face visibility culling and 2D slice greedy quad merging with material + ambient occlusion corner mask compatibility | 100% clean-room MIT original |
| Voxel World Streaming | `https://blueprintbin.com/voxel-world-streaming` | Deterministic seeded terrain chunk generation and camera-centered LRU chunk streaming with unload hysteresis and per-frame build budget | 100% clean-room MIT original |
| Sparse Voxel Tree Raymarching | `https://blueprintbin.com/sparse-voxel-tree-raymarching` | Bottom-up 4x4x4 branching sparse voxel tree (64-bit child occupancy masks) with hierarchical CPU DDA raymarcher returning exact hit, normal, depth, and step count | 100% clean-room MIT original (design concept only; GPL-3.0 upstream excluded) |
| Voxel Flood-Fill Lighting | `https://blueprintbin.com/voxel-flood-fill-lighting` | Per-channel RGB + sky BFS flood-fill propagation, exact destructive removal with neighbor reseeding, and trilinear sample interpolation | 100% clean-room MIT original (design concept only; GPL-3.0 upstream excluded) |
| Voxel-Based Mesh Remeshing | `https://blueprintbin.com/voxel-based-mesh-remeshing` | Dual-contouring / surface-net remesher using Tikhonov-regularized 3x3 QEF solves per sign-changing cell and manifold quad extraction | 100% clean-room MIT original |
| Primitive Volume Voxelization | `https://blueprintbin.com/primitive-volume-voxelization` | Analytical vertical column-interval primitive voxelizer for spheres, boxes, and capsules with interval merging | 100% clean-room MIT original |
| Sparse Volume File Exchange | `https://blueprintbin.com/sparse-volume-file-exchange` | Clean-room uncompressed sparse 8x8x8 leaf-block binary volume writer/reader with internal node masks, lossless round-trip verification, and active bounding-box queries | 100% clean-room MIT original |

## Module Layout

- `Native/VoxelChunk.h` / `Native/VoxelChunk.cpp`: Dense chunk storage, naive and greedy voxel meshing with AO masks, deterministic seeded terrain generator, and camera-centered LRU chunk streamer.
- `Native/SparseVoxelTree.h` / `Native/SparseVoxelTree.cpp`: Compact 4x4x4 sparse voxel hierarchy (64-bit child masks) and stack-based hierarchical DDA raymarcher plus brute-force reference DDA.
- `Native/VoxelLighting.h` / `Native/VoxelLighting.cpp`: Per-channel RGB and skylight BFS flood-fill propagator, exact two-phase destructive removal + reseeding, and trilinear light sampling.
- `Native/VoxelRemesh.h` / `Native/VoxelRemesh.cpp`: Analytical column-interval primitive voxelizer, SDF builder, regularized QEF dual-contouring and surface-net remesher with manifold verification, and sparse 8x8x8 binary volume serializer (`LSV8`).
- `Native/VoxelWorldModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/VoxelWorldPanel.h` / `Editor/VoxelWorldPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo`, interactive controls, and live telemetry readout.
- `Editor/VoxelWorldEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/VoxelWorldPanel.uxml` / `VoxelWorldPanel.css` / `VoxelWorldChrome.css` / `voxel-world-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/VoxelWorldTests.cpp`: Google Test verification suite covering all seven subsystems.

## License Compliance & Excluded GPL-3.0 Upstreams

Upstream projects referenced for high-level algorithmic concepts include GPL-3.0 licensed sparse voxel raymarching and voxel lighting implementations. **No code, data tables, shaders, comments, or assets were read, copied, translated, or adapted from any GPL-3.0 repository.** Every line in this package is an original clean-room implementation authored from mathematical and computer-graphics first principles under the Lucia Engine MIT license, so no copyleft obligations apply.
