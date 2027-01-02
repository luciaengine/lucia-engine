# Kimodo Motion

Clean-room C++20 package implementing two-stage kinematic motion synthesis (Stage 1 root trajectory planning, Stage 2 constraint-conditioned full-body articulation) for SOMA (77/30-joint) and Unitree G1 (34-joint) skeletons, with full upstream Viser workflow parity ported natively to Lucia Editor, live Scene View gizmos, BVH/JSON save/load, and `SkeletonStore` skin-matrix driving.

## License and Exclusions

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All headers, source files, icons, layouts, and tests are original clean-room implementations.
- **Explicit exclusions:**
  - SMPL-X models and weights are explicitly excluded.
  - Meta Llama-3 models and weights are explicitly excluded.
  - Unlicensed `MotionSmith` code and assets are explicitly excluded.
  - No neural diffusion weights or runtime inference binaries are bundled.

## Features

- **Skeleton Mapping (`KimodoSkeletonMap.{h,cpp}`)**: Complete **SOMA-77** (30 core + 40 finger + 7 twist/auxiliary), **SOMA-30 Core**, and **G1-34** mapping tables with bidirectional `MapKimodoFrameToCanonicalPose` and `MapCanonicalPoseToKimodoFrame`, `BuildKimodoSkeletonData`, and full-hierarchy forward kinematics (`ComputeCanonicalSkeletonJoints`).
- **Model Selection & Curated Examples (`KimodoMotionComponent.h`, `KimodoConstraintSolver.{h,cpp}`)**:
  - Training dataset (`Bones-SEED`, `Unitree G1`), skeleton layout (`SOMA-77`, `SOMA-30 Core`, `G1-34`), model version (`Local Kinematic v1.0`, `Remote PyTorch Server`), and optional `External Endpoint`.
  - Built-in 7-example library (`Walk Forward`, `Run & Turn`, `Curved Path Slalom`, `Reach & Pick Up`, `Wave Greeting`, `Crouch & Balance`, `Multi-Waypoint Patrol`) loading prompt, duration, speed, waypoints, and end-effector/full-body constraints.
- **Generation Parameters & Post Processing**:
  - Deterministic `Seed` + multi-sample generation (`NumSamples` 1..8, `ActiveSampleIndex`, `GenerateKimodoMotionBatch`), `DiffusionSteps` (10..100), `UseCfg`, `CfgTextWeight` (0..10), `CfgConstraintWeight` (0..10), `NumTransitionFrames` (1..30), and `UseSomaLayerSkin`.
  - `FootLockEnabled`, `RootMargin` (0.0..0.5 m), and `RealRobotRotations` (clamping Unitree G1 1-DoF joint actuator ranges).
- **Multi-Constraint Workflow (`constraint_ui.py` parity)**:
  - Trivially copyable per-entity multi-constraint store supporting `2D Root Waypoint`, `2D Dense Path`, `End-Effector` (`Right Hand`, `Left Hand`, `Right Foot`, `Left Foot`), and `Full-Body Keyframe`.
  - `GizmoSpace` (`World`, `Local`), `Make Smooth Dense Path`, `Show Only Current`, `Add / Update Constraint`, `Snap To Constraint`, `Reset Constraint`, `Clear All Constraints`, and `Save / Load Constraints JSON`.
- **Playback, Display & Bridge (`KimodoBridge.{h,cpp}`, `KimodoMotionSystem.{h,cpp}`)**:
  - Frame-accurate transport (`Prev Frame`, `Play / Pause`, `Next Frame`, `ModelFps` 15..60, `TimelineFrame`, `ScrubTime`), display toggles (`ShowSkeleton`, `ShowFootContacts`, `ShowSkinnedMesh`, `SkinnedMeshOpacity`), `StandardTPoseBvh` BVH export, BVH/JSON `Save / Load Motion` under `Assets/Exports/KimodoMotion/`, and `RemoteKimodoMotionProvider` client seam with offline fallback.
- **Native Lucia Editor UI & Scene View Gizmos (`Editor/`, `Assets/UI/`)**:
  - Full Viser folder parity in both **Tools -> Animation -> Kimodo Motion** (`KimodoMotionPanel`) and the component Inspector (`KimodoMotionInspector`) with `CollapsibleInfoCard`, neutral transparent secondary actions, and coalesced Undo/Redo.
  - Registered Scene View gizmo (`KimodoMotionGizmo.{h,cpp}`) drawing the live Stage-1 ground trajectory curve, waypoint markers and heading arrows, foot-contact lock rings (green = locked, amber = swing), end-effector IK crosshairs and reach lines, and the full SOMA/G1 skeleton stick rig.
  - Undoable Hierarchy context menu action **Create -> Animation -> Kimodo Motion Humanoid**.

## Upstream Parity Gap Notes

- Pretrained neural motion-diffusion checkpoints and text-encoder models are intentionally **not bundled** due to weight licensing and repository size boundaries. Instead, a clean-room deterministic two-stage kinematic synthesizer runs locally out of the box, and `RemoteKimodoMotionProvider` provides the pluggable transport seam (`TransportFn`) and full JSON request/response contract so a user-run external PyTorch inference server drops straight in.
- The SOMA-77 and G1-34 joint hierarchies are clean-room nominal rest layouts targeting standard joint naming conventions; deployments using custom bone-length exports should provide their own `SkeletonData` (bone matching adapts via `MapKimodoJointToHumanBone`).
