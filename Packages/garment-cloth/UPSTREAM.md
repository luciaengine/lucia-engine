# Garment Cloth Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package and the accompanying `Physics` cloth solver correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Vertex Block Descent | `https://blueprintbin.com/vertex-block-descent` | Implicit-Euler cloth solver with conflict-free graph-colored batches, per-vertex 3x3 SPD linear solve, lagged Rayleigh damping, conservative motion balls, and energy-checked backtracking (`Physics/ClothVbdSolver.h`) | 100% clean-room MIT original |
| Offset Geometric Contact | `https://blueprintbin.com/offset-geometric-contact` | Vertex-triangle and edge-edge proximity detection, motion ball radius `gamma * nearestDistance`, and C2 repulsive log-barrier energy inside contact radius `r` (`Physics/ClothVbdSolver.h`) | 100% clean-room MIT original |
| Bone Hull Cloth Collision | `https://blueprintbin.com/bone-hull-cloth-collision` | 64-plane convex hull per bone with Cyrus-Beck entry-path face push-out and nearest-face fallback (`Physics/ClothCollision.h`) | 100% clean-room MIT original |
| Animated Mesh Cloth Collision | `https://blueprintbin.com/animated-mesh-cloth-collision` | Fixed-topology triangle BVH refitted at substep start/end poses with persistent triangle surface attachment carry (`Physics/ClothCollision.h`) | 100% clean-room MIT original |
| Automatic Cloth Rig Building | `https://blueprintbin.com/automatic-cloth-rig-building` | Skin-aware farthest-point handle sampling weighted by bone weights and patch shape, binding each render vertex to up to 4 handles (`Native/GarmentCloth.h`) | 100% clean-room MIT original |
| Cloth Proxy Mesh Skinning | `https://blueprintbin.com/cloth-proxy-mesh-skinning` | Rest-pose binding of each render vertex to up to 3 proxy net triangles with orthonormal frame position and normal deformation (`Native/GarmentCloth.h`) | 100% clean-room MIT original |
| Hand-Cloth Interaction Probes | `https://blueprintbin.com/hand-cloth-interaction-probes` | Skeleton-driven probes with outward-from-body direction pushing nearby cloth handles strictly toward the body (`Native/GarmentCloth.h`) | 100% clean-room MIT original |
| Sewing Pattern Triangulation | `https://blueprintbin.com/sewing-pattern-triangulation` | Planar segment intersection splitting, robust orientation/incircle predicates, constrained Delaunay triangulation, and Ruppert-style interior-only refinement (`Native/GarmentCloth.h`) | 100% clean-room MIT original |

## Module Layout

- `Native/GarmentCloth.h` / `Native/GarmentCloth.cpp`: Pure C++20 implementations of automatic cloth rig building, proxy mesh skinning, hand-cloth interaction probes, sewing pattern triangulation, and live VBD garment stepping.
- `Native/GarmentClothModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/GarmentClothPanel.h` / `Editor/GarmentClothPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/GarmentClothEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/GarmentClothPanel.uxml` / `GarmentClothPanel.css` / `GarmentClothChrome.css` / `garment-cloth-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/GarmentClothTests.cpp`: Google Test suite covering handle distribution & normalization, proxy rest identity & rigid-transform preservation, hand probe inward-only push direction, segment splitting, and interior-only constrained Delaunay triangulation with zero inverted triangles.

## License Compliance

All algorithms were implemented strictly from mathematical and architectural specifications without copying any external GPL, AGPL, or proprietary code, shaders, or assets. No third-party license text needs to be vendored.
