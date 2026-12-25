# Fluid & Granular Physics — Provenance & Design References

This package provides a **100% clean-room original MIT-licensed C++20 implementation** written specifically for Lucia Engine. **Zero GPL, AGPL, proprietary, or third-party code, shaders, lookup tables, or assets were copied or adapted.**

## BlueprintBin Conceptual Scope

| BlueprintBin Slug | Module in Package | Architectural Design |
| --- | --- | --- |
| `/particle-fluid-simulation` | `Native/SphFluidSolver.*`, `Native/FlipGridSolver.*` | Compact zero-allocation spatial-hash SPH liquid solver (poly6 density, spiky pressure gradient, viscosity Laplacian, color-field surface tension, bounding-box containment) plus a hybrid FLIP/PIC staggered MAC-grid solver (2D/3D pressure projection, scalar density field, and manifold-consistent tetrahedral iso-surface mesh extraction). |
| `/granular-soil-deposition` | `Native/GranularSoilDeposition.*` | Source-anchored voxel soil deposition enforcing angle-of-repose slope limits to prevent isolated needle spikes, accelerated by per-column cached air-column and top-solid metadata with downhill avalanche routing and bedrock support. |
| `/stiff-rod-simulation` | `Native/StiffRodSolver.*` | Acyclic rigid-segment rod chains and branching trees joined by compliant 6D stretch/bend/twist constraints, solved per Gauss-Newton iteration in strictly linear time via leaf-to-root 6x6 block Schur elimination and root-to-leaf back-substitution. |

## Public Literature References (Concepts Only)

- M. Müller, D. Charypar, and M. Gross, "Particle-Based Fluid Simulation for Interactive Applications," *ACM SIGGRAPH / Eurographics Symposium on Computer Animation*, 2003 (poly6, spiky, and viscosity smoothing kernels).
- Y. Zhu and R. Bridson, "Animating Sand as a Fluid," *ACM Transactions on Graphics (SIGGRAPH)*, 2005 (hybrid FLIP/PIC MAC-grid velocity transfer and incompressible pressure projection).
- C. Deul, T. Kugelstadt, M. Weiler, and J. Bender, "Direct Position-Based Solver for Stiff Rods," *Computer Graphics Forum*, 2018 (direct Newton-step solving of acyclic 6D compliant rod hierarchies).

## License Status

- **Implementation:** Original Lucia Engine code (MIT license).
- **Copied upstream code:** None.
- **Copied lookup tables:** None (iso-surface extraction uses a clean-room 6-tetrahedra-per-voxel decomposition rather than external marching-cubes tables).
- **Third-party notice entry required:** None.
