# Ajian Motion

Clean-room C++20 procedural humanoid motion studio, Skills65 preset library, sparse 7/13/21-pose reconstruction, editable gesture overlays, Scene View gizmos, and 51-joint JSON / BVH I/O built natively on Lucia Engine's `CanonicalHumanoidPose` and `SkeletonStore`.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code and assets:** None. All runtime solvers, UI layouts, stylesheets, gizmos, demo rig generation, and tests are original clean-room C++20 implementations modeled on the MIT character-free studio workflow.
- **Strict character exclusion:** Non-commercial external character packages (`Ajian-AC02.ajian`, `Start.html`) are never copied or bundled. All motion evaluation drives Lucia's canonical humanoid rigs or the package's procedural MIT ellipsoid demo rig.

## Features

### Native Runtime (`Native/`)
- **Compact ECS Component (`AjianMotionComponent.h`):** Trivially copyable, standard-layout `Components::AjianMotion` (`<= 256` bytes) with full scene schema serialization (`AjianMotionSceneSchema.cpp`).
- **Motion & Skills65 Preset Library (`AjianGaitController.{h,cpp}`):** 35 built-in deterministic procedural motion skills across 7 categories (`Locomotion`, `Turns & Pivots`, `Gestures & Emotes`, `Reaching & Grasping`, `Props & Cutting`, `Athletic & Combat`, `Sitting & Idle`), each with ID, solver tag, caption, note, duration, and live parameter override support.
- **Stride Steering & Gait Parameters:** `Straight`, `Turn Left`, and `Turn Right` travel steering combined with `Stride Length`, `Cadence`, `Step Height`, `Arm Swing`, `Hip Bounce`, `Hip Sway`, `Torso Lean`, and `Turn Rate`.
- **Editable Gesture Overlays:** 8 selectable overlays (`None`, `Wave`, `Point`, `Beckon`, `Salute`, `Chop / Cut`, `Cheer`, `Think`) with live `Gesture Weight` and `Gesture Speed`.
- **Sparse Pose Reconstruction (`AjianPoseReconstructor.{h,cpp}`):** Live analytical full-body IK from sparse `Head`, `Left Hand`, `Right Hand`, `Left Foot`, and `Right Foot` targets supporting `7`, `13`, and `21` input pose conditioning densities.
- **Timeline, Playback & File I/O (`AjianMotionSystem.{h,cpp}`, `AjianExport.{h,cpp}`):** `Restart`, `Prev Frame`, `Play / Pause`, `Next Frame`, `Loop`, `Speed` presets (`0.25x`..`1.5x`), `Scrub`, 51-joint JSON (Lucia `json51` and upstream 207-float `poses`) & BVH import/export under `Assets/Exports/AjianMotion/`, and structured prompt summary generation.

### Lucia Editor Integration (`Editor/` + `Assets/UI/`)
- **Studio Dock Panel (`Tools -> Animation -> Ajian Motion`) & Component Inspector:** Native Lucia `CollapsibleInfoCard`, `SearchFieldWithFilter` with category filtering, transport bar, stride steering controls, editable gestures, sparse 7/13/21 target sliders, stage display toggles, import/export, prompt clipboard copy, and coalesced Undo/Redo.
- **Scene View Gizmos (`AjianMotionGizmo.{h,cpp}`):** Live 3D stride trajectory curve, ground footstep strike rings, live 3D skeleton rig lines, prop/wrist motion trail, and sparse pose target spheres/crosshairs with reach vectors and density rings.
- **Hierarchy Create Menu:** Undoable `Create -> Animation -> Ajian Motion Rig` action spawning a live humanoid rig ready for playback.
