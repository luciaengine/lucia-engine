# Creator Session Architecture & Strangler Guardrails

This document records the seven generic architectural pillars added to Lucia Engine to keep interactive authoring fast, crash-safe, verifiable, and strictly decoupled from disposable AI chat transcripts.

## 1. Unified `EditCommand` Fast-Path
- Location: `Packages/ai-assistant/Editor/CreatorSession/CreatorEditCommand.{h,cpp}`
- High-frequency tweaks (inspector fields, live tuning sliders, asset slot swaps, and targeted agent edits) flow through one typed `EditCommand` contract carrying:
  - `operationId` (idempotency key)
  - `projectSessionEpoch` (stale-callback guard)
  - `expectedDocumentRevision` (optimistic concurrency base)
  - `gestureId` (coalesces continuous slider drags into a single undo entry while preserving the earliest inverse value per key)
  - `targetEntityId`, `componentName`, `typedPatch`, `inversePatch`
  - `applyPolicy` (`immediate_live`, `defer_until_next_play`, `reload_runtime`, `rebuild_required`)
  - `impactScope` (`visual_tuning`, `gameplay_feel`, `layout`, `asset_slot`, `script_logic`, `opaque_code`)

## 2. Four-Pointer State Separation & `IntentRecord`
- Location: `Packages/ai-assistant/Editor/CreatorSession/CreatorSessionState.{h,cpp}`
- Authoritative session state is tracked via four independent pointers instead of chat history:
  1. `DocumentRevision` — monotonically advancing authoritative document revision (undo/redo also advance it so runtime ACKs never become ambiguous).
  2. `ActiveRuntimeRevision` — last revision explicitly `ACK`ed by the live preview/runtime (rejects stale epochs, backwards revisions, and revisions ahead of the document).
  3. `ActiveCheckpointId` — last durable known-good snapshot id.
  4. `ActiveArtifactDigest` — content digest of the active playable artifact.
- `IntentRecord` pins user goals and acceptance criteria outside disposable AI transcripts.
- Crash recovery replays an append-only JSONL journal in `Recovering -> Ready` order and tolerates a truncated trailing line.
- Optimistic concurrency auto-rebases non-overlapping edits and routes overlapping edits to staged `ConflictCandidate` entries without clobbering authoritative state.

## 3. Isolated Candidate Build, Playtest Guard, and Instant Rollback
- Location: `Tools/QA/candidate_playtest_guard.py` and `Tools/QA/player_guard_runner.py` (tested by `test_candidate_playtest_guard.py` and `test_player_guard_runner.py`)
- Stages immutable build artifacts in a content-addressed store (`candidates/<digest>/manifest.json`) with per-file SHA-256 verification.
- Evaluates integrity, exit code, error count, frame-pacing budgets (directly parsing Lucia `PlayerBenchmark` JSON output via `player_guard_runner.py`), and `Tools/QA/temporal_qa.py` findings before permitting promotion.
- Atomically flips `active_pointer.json` only on passing decisions and supports O(1) rollback to `previousDigest` plus side-by-side A/B candidate diffs.

## 4. Project-Level Persistent Asset Jobs & Safe Slot Adoption
- Location: `Packages/ai-assistant/Editor/CreatorSession/AssetCandidateStore.{h,cpp}`, bridged across packages by `Editor::EditorSceneCommands::PublishAssetJobEvent`
- `TripoStudioPlugin` automatically publishes `Enqueued` / `Completed` / `Failed` asset job events with content digests so real 3D imports enter the project ledger without linking `tripo-studio` directly to `ai-assistant`.
- Paid or long-running async generation jobs are owned by the project ledger rather than chat turns; `NotifyChatTurnEnded(...)` never cancels queued/running jobs.
- Immutable candidates are deduplicated by `contentDigest` and preserve provenance (`provider`, `prompt`, `license`, `boundsMetadata`).
- `BuildSlotAdoptionCommand(...)` emits an undoable `EditCommand` and enforces `PreserveColliderAndFeel`: properties such as `collider*`, `mass`, `friction`, `restitution`, `gravity*`, `hitbox*`, `maxSpeed`, and `jumpImpulse` cannot be altered unless `allowPhysicsMutation` is explicitly `true`.

## 5. Scoped `CompilationReceipt` & Incremental Evidence Reuse
- Location: `Packages/ai-assistant/Editor/CreatorSession/CompilationReceipt.{h,cpp}`
- Full receipt identity tuple: `DocumentHash`, `CodeHash`, `RuntimePackVersion`, `AssetSetHash`, `CompilerVersion`, and `ToolchainOptionsHash`.
- Pure data/parameter edits matching `CodeIdentityKey()` reuse `CompiledCodeArtifactDigest` while emitting a **new** receipt with `Evidence = std::nullopt` so old QA evidence is never silently relabeled onto a new document revision.
- `AttachEvidence(...)` enforces exact `FullIdentityKey()` matching.
- Verification scope widens fail-closed: `VisualTuning -> SmokeOnly`, `GameplayFeel/Layout/AssetSlot -> TargetedPlaytest`, `ScriptLogic/OpaqueCode/empty -> FullSuite`.

## 6. Schema-Driven Live Tuning & State-Bound Playtest Feedback
- Location: `Packages/ai-assistant/Editor/CreatorSession/LiveTuningSchema.{h,cpp}`, `LiveTuningPanel.{h,cpp}`, `CreatorSessionService.{h,cpp}`, and `mcp/src/tools/creator-session.ts`
- `ImmediateLive` edits forward through `Editor::EditorSceneCommands::ApplyComponentPatch` onto the editor's undo-aware `CommitComponentWrite` path, and entering Play mode automatically ACKs the active document revision.
- `LiveTuningPanel` registers as a thin dockable panel (`PanelId = "LiveTuning"`) displaying `LiveTuningRegistry` sliders that coalesce drags into one undo step and a one-click feedback input bound to `checkpointId` + `artifactDigest`.
- `LiveTuningRegistry` declares clamped, step-snapped knobs that emit coalesced `EditCommand`s for live play feel tuning.
- `PlaytestFeedbackStore` requires every feedback note to bind to both a `checkpointId` and an `artifactDigest`, with optional bookmark id and entity snapshot.
- Exposed over MCP via 8 `creator_*` tools registered by `CreatorSessionEditorPlugin` and synchronized with `Packages/ai-assistant/Editor/AssistantTools.cpp`:
  - `creator_session_status`
  - `creator_apply_edit_command`
  - `creator_ack_runtime_revision`
  - `creator_create_checkpoint`
  - `creator_list_tuning_keys`
  - `creator_register_asset_job`
  - `creator_adopt_asset_candidate`
  - `creator_submit_playtest_feedback`

## 7. Honest 4-Axis Generation Evals & Anti-God-File ("Strangler") Rule
- Location: `Tools/QA/generation_eval.py` (tested by `Tools/QA/test_generation_eval.py`)
- Reports four strictly unblended axes stratified by lane (`composed_capabilities`, `hybrid`, `novel_code`):
  1. `engineering`
  2. `explicit_requirements`
  3. `real_device_perf`
  4. `blind_preference`
- Any attempt to add blended/weighted composite scores (`blended_score`, `axisWeights`, `overallScore`, etc.) raises `ValueError`.

### Strangler Rule for Large Editor/AI Orchestration Files
New state machines, policy evaluators, persistence ledgers, and registries MUST NOT be appended into monolithic UI or controller files. Instead, place new logic in focused, independently unit-tested modules (such as `Packages/ai-assistant/Editor/CreatorSession/`) and keep host files as thin adapters.

| File | Approx. Lines | Guardrail |
|---|---:|---|
| `Packages/ai-assistant/Editor/PromptPanel.cpp` | 1,691 | UI layout/binding only; delegate state and policies out |
| `Packages/ai-assistant/Editor/AgentConversationController.cpp` | 1,060 | Turn orchestration only; route edits through `CreatorSession` |
| `Packages/ai-assistant/Editor/AiAssistantSettings.cpp` | 894 | Settings schema/UI only; no runtime state machines |
| `Packages/ai-assistant/Editor/AssistantGate.cpp` | 761 | Tool authorization/gate only; no business workflows |
| `Packages/ai-assistant/Editor/Providers/OhMyGameSessionProvider.cpp` | 247 | Transport adapter only; keep session state in dedicated modules |

## Attribution & Provenance

No source code was copied from [VoxaAILabs/VoxaGame](https://github.com/VoxaAILabs/VoxaGame). All C++20, TypeScript, and Python modules listed in this document are original clean-room implementations for Lucia Engine whose architectural patterns were inspired by VoxaGame's public architecture documentation (`docs/ARCHITECTURE-MVP.md` and `docs/adr/`).

VoxaGame is licensed under the Apache License, Version 2.0 (`Copyright 2026 VoxaGame Contributors`). See [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md#voxagame-voxaailabsvoxagame) for the full attribution and preserved `NOTICE` text.
