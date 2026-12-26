# Stylized Rendering Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 and GLSL 450 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Stylized Rendering | `https://blueprintbin.com/stylized-rendering` | Contour-preserving free-scale pixel-art reconstruction, toon/cel shading ramp, quantized retro palettes with ordered Bayer dithering | 100% clean-room MIT original |
| Spatial Image Upscaling | `https://blueprintbin.com/spatial-image-upscaling` | Gradient-steered 12-tap directional spatial filter paired with a contrast-limited 5-sample sharpening cross | 100% clean-room MIT original |
| Perceptual Image Downsampling | `https://blueprintbin.com/perceptual-image-downsampling` | Variance-preserving local-contrast downsampling using first/second luminance moments and bounded gain restoration | 100% clean-room MIT original |

## Module Layout

- `Native/StylizedRendering.h` / `Native/StylizedRendering.cpp`: Pure C++20 CPU implementations of all algorithms using Lucia `ColorLinear` and `Mathematics::Vector3` types.
- `Native/StylizedRenderingModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Shaders/stylized_scale.frag`: GLSL 450 multi-mode spatial scaling/downsampling fragment shader.
- `Shaders/toon_quantize.frag`: GLSL 450 cel shading ramp and quantized retro palette fragment shader.
- `Editor/StylizedRenderingPanel.h` / `Editor/StylizedRenderingPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration.
- `Editor/StylizedRenderingEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/StylizedRenderingPanel.uxml` / `StylizedRenderingPanel.css` / `StylizedRenderingChrome.css`: Theme-variable-driven editor UI assets.
- `Tests/StylizedRenderingTests.cpp`: Google Test verification suite covering accuracy, edge preservation, ringing bounds, contrast preservation, palette quantization, and NaN/Inf safety.

## License Compliance

Because all algorithms were implemented strictly from mathematical and architectural specifications without copying any external GPL/AGPL/proprietary code, shaders, or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
