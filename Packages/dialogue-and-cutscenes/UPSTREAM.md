# Dialogue & Cutscenes Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, scripts, or assets were copied or adapted.**

## Algorithmic Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog references:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| Dialogue Systems | `https://blueprintbin.com/dialogue-systems` | Branching dialogue script parser and runtime VM with typed variables (`bool`/`int`/`float`/`string`), boolean/comparison expressions, conditional choices, node labels/jumps, line commands, visit counts, and deterministic execution log | 100% clean-room MIT original |
| Cutscene Cue Sequencing | `https://blueprintbin.com/cutscene-cue-sequencing` | Per-line timed cue sequencer spawning short-lived cue handles, delay and external message gating, per-frame `Step(dt)` driver, normal completion vs skip/interrupt teardown callbacks without leaks | 100% clean-room MIT original |
| Salient Content Selection | `https://blueprintbin.com/salient-content-selection` | Condition-filtered selector choosing the least-viewed eligible candidate, breaking ties by highest complexity score then input order or seeded RNG, and recording views only on commit | 100% clean-room MIT original |

## Module Layout

- `Native/DialogueVm.h` / `Native/DialogueVm.cpp`: Dialogue script parser, typed value & expression evaluator, branching dialogue runtime VM, visit tracker, and deterministic execution log.
- `Native/CutsceneSequencer.h` / `Native/CutsceneSequencer.cpp`: Per-line timed cutscene cue sequencer with delay/message gating and safe completion/cancel teardown.
- `Native/SalientSelector.h` / `Native/SalientSelector.cpp`: Condition-filtered salient content selector reusing the `DialogueVm` expression evaluator with commit-only view tracking.
- `Native/DialogueAndCutscenesModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/DialogueCutscenesPanel.h` / `Editor/DialogueCutscenesPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` providing live interactive dialogue, cue sequencer, variable inspector, and salient selection demos.
- `Editor/DialogueCutscenesEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/DialogueCutscenesPanel.uxml` / `DialogueCutscenesPanel.css` / `DialogueCutscenesChrome.css` / `dialogue-cutscenes-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/DialogueAndCutscenesTests.cpp`: Google Test verification suite covering parsing, malformed script diagnostics, branching/choices/variables, visit counting, cue delay/message gating, normal completion vs skip teardown, and salient filtering/tie-breaking/commit-only view recording.

## License Compliance

Because all subsystems were implemented strictly from architectural specifications without copying any external GPL/AGPL/proprietary code or assets, no GPL/AGPL license obligation applies and no third-party license text needs to be vendored.
