# Botanical Growth Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Plant Growth Animation | `https://blueprintbin.com/plant-growth-animation` | Support-hierarchy and geodesic surface-distance normalized vertex birth times with smooth reveal evaluation | 100% clean-room MIT original |
| Plant Growth Morph Rig | `https://blueprintbin.com/plant-growth-morph-rig` | Causal arrival-time morph bindings (`Wood`, `Twig`, `Tube`, `Pop`) guaranteeing stems lengthen before leaves unfurl with zero detached tips | 100% clean-room MIT original (clean-room specification for unclear-license reference) |
| Trellis-Guided Growth | `https://blueprintbin.com/trellis-guided-growth` | Branch steering toward a rectangular trellis surface grid using nearest-point attraction, tangent alignment, and climb stiffness | 100% clean-room MIT original |
| Branch Collar Welding | `https://blueprintbin.com/branch-collar-welding` | Cylindrical trunk patch removal and Hermite collar lofting onto a matched child branch ring with manifold outward winding | 100% clean-room MIT original (clean-room specification for unclear-license reference) |
| Procedural Bark Sculpting | `https://blueprintbin.com/procedural-bark-sculpting` | Anchored root buttresses and helical vertical bark ribs with analytic `r(theta, y)` evaluation and normal/displacement strip baking | 100% clean-room MIT original (clean-room specification for unclear-license reference) |
| Differential Growth Meshes | `https://blueprintbin.com/differential-growth-meshes` | Non-uniform edge rest-length growth with spring forces, pairwise vertex repulsion, Laplacian smoothing, and anchor pinning | 100% clean-room MIT original |

## Module Layout

- `Native/BotanicalGrowth.h` / `Native/BotanicalGrowth.cpp`: Pure C++20 implementations using Lucia `Mathematics::Vector2`, `Mathematics::Vector3`, and `FlatMap`.
- `Native/BotanicalGrowthModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/BotanicalGrowthPanel.h` / `Editor/BotanicalGrowthPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/BotanicalGrowthEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/BotanicalGrowthPanel.uxml` / `BotanicalGrowthPanel.css` / `BotanicalGrowthChrome.css` / `botanical-growth-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/BotanicalGrowthTests.cpp`: Google Test verification suite covering birth-time monotonicity, causal morph ordering, trellis convergence, collar manifoldness and outward winding, analytic bark continuity and determinism, and bounded differential growth area expansion.

## License Compliance

All algorithms were authored strictly from mathematical and architectural first principles without copying any external code, shaders, or assets. Several catalog entries carry unclear or non-MIT licensing; those were implemented strictly as clean-room originals, so no external license obligation applies and no third-party license text needs to be vendored.
