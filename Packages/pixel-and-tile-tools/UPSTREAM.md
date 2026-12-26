# Pixel & Tile Tools Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, unclear-license, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Hex & Diamond Tile Coordinate Mapping | `https://blueprintbin.com/hex-tile-coordinate-mapping` | Pointy-top and flat-top axial/cube hex coordinates, offset layouts (`odd-r`, `even-r`, `odd-q`, `even-q`), hex/pixel conversion, cube rounding, distance, rings, spirals, line-of-sight, and diamond isometric staggered layout picking and visible viewport enumeration | 100% clean-room MIT original (reference had unclear license; zero code copied) |
| Pixel-Art Drawing Tools | `https://blueprintbin.com/pixel-art-tools` | Multi-frame indexed and RGBA sprite canvas, Bresenham and pixel-perfect L-corner-removing strokes, scanline flood fill, palette management and color swap, horizontal/vertical symmetry, frame add/duplicate/reorder/step playback, and canvas undo/redo | 100% clean-room MIT original |
| Sprite Auto-Meshing & Skin Weights | `https://blueprintbin.com/sprite-auto-meshing-and-skin-weights` | Alpha threshold contour extraction, clamped outward normal padding, closed-loop Ramer-Douglas-Peucker simplification, ear-clipping triangulation, bone-segment distance skin weighting (at most 4 normalized influences per vertex), Laplacian neighbor smoothing, and threshold pruning | 100% clean-room MIT original |
| Rule-Based Tile Automapping | `https://blueprintbin.com/rule-based-tile-automapping` | Compiled sparse multi-layer input pattern rules (`AnyOf` / `NoneOf` tile-ID predicates at relative offsets), immutable snapshot evaluation, priority ordering, and deterministic probability/seed/scatter output stamping | 100% clean-room MIT original (reference had unclear license; zero code copied) |

## Module Layout

- `Native/HexAndDiamondTiles.h` / `Native/HexAndDiamondTiles.cpp`: Pure C++20 hex axial/cube/offset/pixel coordinate math and diamond staggered grid picking and visibility bounds using Lucia `Mathematics::Vector2`.
- `Native/PixelArtTools.h` / `Native/PixelArtTools.cpp`: Multi-frame indexed/RGBA sprite canvas, Bresenham and pixel-perfect L-corner removal, scanline flood fill, symmetry expansion, palette swap, frame management, and undo/redo history.
- `Native/SpriteAutoMesh.h` / `Native/SpriteAutoMesh.cpp`: Marching-squares alpha contour extraction, miter-clamped outward normal padding, Ramer-Douglas-Peucker simplification, ear-clipping triangulation, and bone-segment skin weighting with Laplacian smoothing.
- `Native/TileAutomapping.h` / `Native/TileAutomapping.cpp`: Sparse rule compiler and deterministic evaluator over multi-layer tile documents using Lucia `FlatMap`.
- `Native/PixelAndTileToolsModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/PixelAndTileToolsPanel.h` / `Editor/PixelAndTileToolsPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/PixelAndTileToolsEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/PixelAndTileToolsPanel.uxml` / `PixelAndTileToolsPanel.css` / `PixelAndTileToolsChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/PixelAndTileToolsTests.cpp`: Google Test verification suite covering all four subsystems.

## License Compliance

Because all algorithms were implemented strictly from mathematical and architectural specifications without copying any external GPL, AGPL, proprietary, or unclear-license code, shaders, or assets, no external license obligation applies and no third-party license text needs to be vendored.
