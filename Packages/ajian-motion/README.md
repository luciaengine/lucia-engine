# Ajian Motion

Clean-room C++20 runtime package scaffold providing a canonical humanoid motion sampling bridge built on `GameEngine::Animation::CanonicalHumanoidPose`.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All headers, source files, and tests in this package are original clean-room implementations.
- **Permissive upstream boundary:** This package only defines the engine-side pose contract and clip sampler targeting permissively licensed motion sources. No external repository code, datasets, or trained weights are copied or bundled here.

## Current Scope

- `AjianMotionClip`: timestamped keyframes carrying `CanonicalHumanoidPose` samples with looping and duration metadata.
- `IAjianMotionSource` and `AjianClipMotionSource`: pluggable source interface and deterministic keyframe interpolator writing sanitized `CanonicalHumanoidPose` output.
- `AjianMotionModuleInit.cpp`: `IEnginePlugin` registration under id `ajian-motion`.

## Remaining Integration Gaps

- Runtime asset importer and schema registration for external motion clip files.
- `AnimationGraphSerializer` plugin node factory hookup for graph-authored playback.
- ECS system binding into `HumanoidRetargetSystem` / `AnimationPlayer`.
