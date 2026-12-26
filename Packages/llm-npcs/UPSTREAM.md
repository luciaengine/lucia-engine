# LLM NPCs Design References & Clean-Room Provenance

This package is a **100% clean-room original implementation** written from scratch in C++20 under the Lucia Engine MIT license. **Zero GPL, AGPL, proprietary, or external third-party source code, prompts, or assets were copied or adapted.**

## Architectural Design References

The architectural specifications implemented cleanly in this package correspond to the following BlueprintBin catalog reference:

| BlueprintBin Reference | URL | Package Capability | Clean-Room Status |
| --- | --- | --- | --- |
| LLM-Driven NPCs | `https://blueprintbin.com/llm-npcs` | Timestamped memory stream with exponential recency decay, TF-IDF cosine & embedding override relevance, weighted top-K retrieval, threshold-triggered reflection synthesis with parent memory provenance, hierarchical daily scheduling & interruptible reactive re-planning, token-budgeted conversation sessions, pluggable LLM backend with deterministic offline rule backend, and multi-agent social simulation | 100% clean-room MIT original |

## Module Layout

- `Native/LlmNpc.h` / `Native/LlmNpc.cpp`: Core C++20 runtime library (`MemoryStream`, `ReflectionEngine`, `NpcPlanner`, `NpcConversationSession`, `ILlmBackend`, `LocalRuleLlmBackend`, `NpcSimulation`).
- `Native/LlmNpcsModuleInit.cpp`: Runtime plugin registration (`Plugins::IEnginePlugin`).
- `Editor/LlmNpcsPanel.h` / `Editor/LlmNpcsPanel.cpp`: Native `Editor::AssetBoundDockPanel` with `Editor::IPanelUndoRedo` integration and interactive multi-agent workbench.
- `Editor/LlmNpcsEditorModuleInit.cpp`: `Editor::EditorPanelRegistry` and `Editor::EditorMenuRegistry` registration.
- `Assets/UI/LlmNpcsPanel.uxml` / `LlmNpcsPanel.css` / `LlmNpcsChrome.css` / `llm-npcs-icon.svg`: Theme-variable-driven editor UI assets.
- `Tests/LlmNpcsTests.cpp`: Google Test verification suite covering recency decay, token relevance & embedding cosine override, weighted top-K ranking, reflection thresholds & provenance links, prompt budget trimming, tag parsing, offline dialogue observation logging, schedule execution, reactive re-planning, and multi-agent simulation stepping.

## License Compliance

Because all data structures, retrieval formulas, planning queues, prompt builders, and offline backend rules were implemented strictly from architectural specifications without copying any external code or assets, no third-party license obligation applies and no third-party license text needs to be vendored.
