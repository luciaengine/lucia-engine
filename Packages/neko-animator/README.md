# Neko Animator

Clean-room C++20 runtime package scaffold providing state machine cross-fading and procedural breathing/head-look layering over `GameEngine::Animation::CanonicalHumanoidPose`.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All code in this package is an original clean-room implementation.
- **MIT upstream boundary:** Targets an MIT-licensed procedural animator concept without copying external source files, shaders, or assets into this repository.

## Current Scope

- `NekoAnimatorState` and `NekoAnimatorEvaluator`: named pose state registry, clamped cross-fade transitions, and deterministic additive procedural breathing/head-yaw layering over `CanonicalHumanoidPose`.
- `NekoAnimatorModuleInit.cpp`: `IEnginePlugin` registration under id `neko-animator`.

## Remaining Integration Gaps

- `AnimationGraphSerializer` plugin node factory hookup for graph serialization.
- Editor timeline/state-machine authoring panel.
- Runtime binding to entity-level `AnimationPlayer` and `HumanoidRetargetSystem`.
