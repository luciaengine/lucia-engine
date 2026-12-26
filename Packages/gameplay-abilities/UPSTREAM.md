# Gameplay Abilities Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, shaders, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Gameplay Ability System | `https://blueprintbin.com/gameplay-ability-system` | Hierarchical dot-separated gameplay tags, stacked attribute modifier evaluation (`Override -> Add -> Multiply -> Clamp`), instant/duration/periodic/infinite effects with stack policies, and tag-gated ability activation with cost, cooldown, and cancellation | 100% clean-room MIT original |
| Visual Ability Graphs | `https://blueprintbin.com/visual-ability-graphs` | Typed ability node-graph asset model, topological build-time compiler with cycle rejection and automatic numeric coercion node insertion (`Int -> Float`, `Bool -> Int`, `Bool -> Float`, `Float -> Int`), and deterministic execution VM | 100% clean-room MIT original |

## Module Layout

- `Native/GameplayAbilities.h` / `Native/GameplayAbilities.cpp`: Clean-room C++20 implementation of `GameplayTag`, `GameplayTagContainer`, `AttributeSet`, `GameplayEffect`, `AbilitySpec`, `AbilitySystemComponent`, and built-in character presets.
- `Native/AbilityGraph.h` / `Native/AbilityGraph.cpp`: Serialized typed node-graph asset (`AbilityGraphAsset`), build-time compiler (`CompileAbilityGraph`) with cycle validation and automatic numeric conversion insertion, and deterministic `AbilityGraphVm`.
- `Native/GameplayAbilitiesModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/GameplayAbilitiesPanel.h` / `Editor/GameplayAbilitiesPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration for live interactive preset switching, ability triggering, simulation stepping, attribute/tag/effect inspection, and graph compilation status.
- `Editor/GameplayAbilitiesEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/GameplayAbilitiesPanel.uxml` / `GameplayAbilitiesPanel.css` / `GameplayAbilitiesChrome.css`: Single-selector, theme-variable-driven editor UI assets.
- `Tests/GameplayAbilitiesTests.cpp`: Google Test verification suite covering tag hierarchies, modifier stacking and clamping, effect duration/periodic/stacking rules, ability cost/cooldown/tag gating/cancellation, graph cycle rejection, automatic numeric coercion node insertion, and end-to-end VM execution.

## License Compliance

Because all types, algorithms, compiler passes, VM execution paths, and UI assets were implemented strictly from scratch from architectural specifications without copying any external GPL/AGPL/proprietary code or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
