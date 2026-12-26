# Game Feel Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog reference:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Game Feel | `https://blueprintbin.com/game-feel` | Hitstop freeze-frame with unscaled recovery ramp and stack policies, coyote time ledge grace window, named input action buffer, volume-preserving squash-and-stretch spring, directional recoil spring, flash intensity envelope, and trauma-squared harmonic micro-shake | 100% clean-room MIT original |

## Module Layout

- `Native/GameFeel.h` / `Native/GameFeel.cpp`: Pure C++20 runtime implementation of `HitstopController`, `CoyoteTimeTracker`, `InputBuffer`, `SquashStretchSpring`, and `ImpactJuiceController` using Lucia `Mathematics::Vector3` and `FlatMap`.
- `Native/GameFeelModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/GameFeelPanel.h` / `Editor/GameFeelPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration and interactive preset/trigger/telemetry workbench.
- `Editor/GameFeelEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/GameFeelPanel.uxml` / `GameFeelPanel.css` / `GameFeelChrome.css` / `game-feel-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/GameFeelTests.cpp`: Google Test verification suite covering hitstop stacking and recovery ramp, coyote time grace window and single consumption, input buffer expiry and consumption, volume-preserving squash-and-stretch spring decay, trauma-squared shake bounds, flash envelope, NaN/Inf/negative `dt` safety, and combined `ImpactJuiceController` presets.

## License Compliance

Because all mechanics were designed and written strictly from mathematical and behavioral specifications without copying any external GPL/AGPL/proprietary code or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
