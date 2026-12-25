# Asset Bakers Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Mesh Texture Baking | `https://blueprintbin.com/mesh-texture-baking` | Software UV-space rasterizer with conservative triangle edge padding, gutter dilation, cosine-weighted hemisphere ambient occlusion, dihedral/normal-divergence mean curvature, and emission/albedo transfer baking | 100% clean-room MIT original |
| Multiview Texture Baking | `https://blueprintbin.com/multiview-texture-baking` | Projective multi-camera RGB/depth gathering with depth visibility test, `dot(N, V)^p` angle weighting, pull-push mip pyramid and nearest-covered-pixel hole inpainting | 100% clean-room MIT original |
| Layered Art Auto-Rigging | `https://blueprintbin.com/layered-art-auto-rigging` | Non-destructive semantic layer classification, opaque bounding-box/centroid pivot inference, deterministic bone hierarchy, and draw-order rig plan output | 100% clean-room MIT original |
| CAD-to-Primitive Fitting | `https://blueprintbin.com/cad-to-primitive-fitting` | Normal-cluster RANSAC and least-squares analytic fitting for Plane, Sphere, Cylinder, Cone, and Torus primitives with per-face RMS error and coverage reporting | 100% clean-room MIT original |

## Module Layout

- `Native/AssetBakers.h`: Public C++20 umbrella header with shared data types, baker settings, metrics, and synthetic geometry/rig generators.
- `Native/AssetBakersCommon.cpp`: Shared math/sanitization helpers, ray-triangle intersection, BVH acceleration, image buffer sampling, gutter dilation, and synthetic generators.
- `Native/MeshTextureBaker.cpp`: Software UV rasterizer, ambient occlusion ray baker, curvature baker, and emission/albedo transfer baker.
- `Native/MultiviewTextureBaker.cpp`: Multi-camera projective baking and pull-push / nearest-neighbor hole inpainting.
- `Native/LayeredArtAutoRig.cpp`: Semantic 2D RGBA layer analyzer, bone pivot/hierarchy solver, and pure-data rig plan builder.
- `Native/CadPrimitiveFitter.cpp`: 3x3 symmetric eigensolver, linear/Gauss-Newton primitive estimators, RANSAC segmentation, and residual reporting.
- `Native/AssetBakersModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/AssetBakersPanel.h` / `Editor/AssetBakersPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` snapshot integration.
- `Editor/AssetBakersEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/AssetBakersPanel.uxml` / `AssetBakersPanel.css` / `AssetBakersChrome.css`: Theme-variable-driven editor UI assets and toolbar icon.
- `Tests/AssetBakersTests.cpp`: Google Test verification suite covering all four baking and fitting subsystems.

## License Compliance

Because all algorithms were implemented strictly from mathematical and architectural specifications without copying any external GPL/AGPL/proprietary code, shaders, or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
