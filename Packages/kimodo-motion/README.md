# Kimodo Motion

Clean-room C++20 package implementing two-stage kinematic motion synthesis (Stage 1 root trajectory planning, Stage 2 constraint-conditioned full-body articulation) for SOMA (77/30-joint) and G1 (34-joint) skeletons, with BVH/JSON export, live `SkeletonStore` skin-matrix driving, and a native editor panel/inspector.

## License and Exclusions

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All headers, source files, icons, layouts, and tests are original clean-room implementations.
- **Explicit exclusions:**
  - SMPL-X models and weights are explicitly excluded.
  - Meta Llama-3 models and weights are explicitly excluded.
  - Unlicensed `MotionSmith` code and assets are explicitly excluded.
  - No neural diffusion weights or runtime inference binaries are bundled.

## Features

- Complete **SOMA 77-joint** (30 core + 40 finger + 7 twist/auxiliary) and **G1 34-joint** mapping tables (`KimodoSkeletonMap.{h,cpp}`) with bidirectional `MapKimodoFrameToCanonicalPose` and `MapCanonicalPoseToKimodoFrame`, plus `BuildKimodoSkeletonData`.
- **Stage 1 (`SolveRootTrajectory`)**: Catmull-Rom 2D root trajectory honoring sparse waypoints and dense path constraints with continuous heading and stride-synchronized foot-contact schedules.
- **Stage 2 (`GenerateKimodoMotion`)**: Keyword intent parser (`idle`, `walk`, `run`, `turn`, `reach`, `wave`, `crouch`, `pick up`, `balance`), full-body pose keyframes, sparse joint orientation/position constraints, analytical two-bone limb IK for end-effector targets, and stance foot-contact locking.
- **Bridge (`KimodoBridge.{h,cpp}`)**: BVH export (`ExportKimodoMotionToBvh`), clean-room JSON request/response serialization (`SerializeKimodoRequestJson`, `ParseKimodoResponseJson`), and pluggable `RemoteKimodoMotionProvider` client seam with offline fallback.
- **Live Runtime (`KimodoMotionComponent.h`, `KimodoMotionSystem.{h,cpp}`, `KimodoMotionSceneSchema.{h,cpp}`)**: Drives `SkeletonStore` (`CompactSkinMatrices` + `ExternalPoseActive = true`) and optional articulated child bone transforms.
- **Editor UI**: Custom inspector + `AssetBoundDockPanel` under **Tools -> Animation -> Kimodo Motion** with undo/redo, BVH export, **Spawn Demo Humanoid**, and **Spawn All 5 Animation Demos** (`AjianMotion`, `NekoAnimator`, `CrayonHumans`, `KimodoMotion`, `Audio2Face`).

## Upstream Parity Gap Notes

- Pretrained neural motion-diffusion checkpoints and text-encoder models are intentionally **not bundled** due to weight licensing and repository size boundaries. Instead, a clean-room deterministic two-stage kinematic synthesizer runs locally out of the box, and `RemoteKimodoMotionProvider` provides the exact pluggable transport seam (`TransportFn`) + JSON request/response contract so a user-run external inference server drops straight in.
- The SOMA-77 and G1-34 joint hierarchies are clean-room nominal rest layouts targeting standard joint naming conventions; deployments using custom bone-length exports should provide their own `SkeletonData` (bone matching automatically adapts via `MapKimodoJointToHumanBone`).
