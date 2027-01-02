# Neko Animator

Clean-room C++20 humanoid animator package for Lucia Engine providing multi-keyframe posing, analytical 2-bone limb IK, world-space spatial pinning, per-bone joint limits, hand shapes, secondary-motion springs, helper twist bones, 10 clip range action tools, BVH/JSON export and import, Scene View gizmos, and native Editor UI.

## License and Boundary

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All runtime, editor, shader/mesh generation, and test code in this package is an original clean-room C++20 implementation.
- **MIT upstream parity target:** Covers the authoring workflows of `neko-legends/neko-animator` (MIT) natively inside Lucia Editor without copying external source files or assets.

## Implemented Scope

- **ECS & Runtime (`Native/`):**
  - Compact trivially copyable `Components::NekoAnimator` (<= 256 bytes) with full `NekoAnimatorSceneSchema` serialization and hidden `Components::NekoAnimatorRuntimeBridge` telemetry/VTable bridge across the Runtime/Editor module boundary.
  - Upright humanoid `DefaultProfile()` and `0.96 m` rest hip delta preservation in `NekoAnimatorSystem`.
  - **Hands and feet IK & Spatial Pins (`NekoLimbIK`):** Per-limb `IkEnabled`, `Pin`, `Hold angle too` (`LockRotation`), `Ease frames` (0..60), `Keep angle while dragging`, unreachable `Missed` status readout with error in millimeters, `Remove Pin`, and custom 2-bone IK chain toggle on any bone with two ancestors.
  - **Per-Bone Joint Editing, Limits & Mirroring (`NekoAnimator`, `NekoAnimatorSystem`):** 22 canonical body bones, local XYZ Euler degree editing, Hips translation offset, `Reset Bone`, `Reset Pose`, `Mirror L -> R`, `Mirror R -> L`, `Flip Pose`, anatomical default joint limits, and per-bone Min/Max XYZ angle clamp.
  - **Hand Shapes:** 7 presets (`Relaxed`, `Fist`, `Open`, `Point`, `Grip`, `Peace`, `Pinch`) plus independent Left/Right curl and spread controls driving all 30 canonical finger bones.
  - **Secondary Motion:** Deterministic semi-implicit Euler per-bone spring dynamics (`Stiffness`, `Damping`, `Gravity`, `Drag`) and swing-twist helper bone drive (`TwistRatio`, `SwingRatio`) with one-click anatomical forearm/arm/thigh helper defaults.
  - **10 Clip Range Action Tools (`NekoTimeline`):** `Spin or flip`, `Speed`, `Pause on a hit`, `Cut out`, `Travel`, `Face another way`, `Borrow from another`, `Join another`, `Hold still`, and `Find the fastest moment` with `BodyPart` filtering (`Whole Body`, `Upper`, `Lower`, `Left Arm`, `Right Arm`, `Head`, `Legs`).
  - **Easing Curves, Transport & Clip I/O:** `Linear`, `EaseIn`, `EaseOut`, `EaseInOut`, and `Step` curves; `Auto-Key`, `Copy Pose`, `Paste Pose`, full transport (`First`, `Prev Key`, `Prev`, `Play/Pause`, `Next`, `Next Key`, `Last`), FPS (`12..120`), clip length in frames, and BVH/JSON export and import under `Assets/Exports/NekoAnimator/`.
  - **Character Archetypes & Props:** Clean-room procedural GLB rigs (`Mannequin`, `Ninja`, `Pumpkin`) with optional `Sword` prop skinned to `RightHand`.
  - **Skin Weights & Reference Metadata:** Weight smooth radius (cm), rigid hard-parts toggle, reference picture path, and opacity metadata.
- **Editor UI, Gizmos & Hierarchy (`Editor/`, `Assets/UI/`):**
  - Full upstream section suite shared between `NekoAnimatorPanel` (**Tools -> Animation -> Neko Animator**) and `NekoAnimatorInspector`, using `CollapsibleInfoCard` / `AddInfoCard`, `SearchFieldWithFilter` bone search with `IK`/`PIN`/`SPR`/`HLP` badges, neutral transparent buttons, and coalesced Undo/Redo.
  - `NekoAnimatorGizmo` registered in `ComponentGizmoRegistry` drawing live 3D skeleton lines, selected-bone wire sphere and local axes, IK effector rings, world-space spatial Pin diamond/box markers (red when unreachable, cyan/green when locked), and spring chain coils.
  - Hierarchy context menu entry **Create -> Animation -> Neko Animator Rig** with undoable command.

## Remaining Gaps

- Interactive 3D Scene View handle dragging (ray hit-testing on pin diamonds and joint spheres directly in the viewport) is not yet wired; offsets and joint angles are currently edited via the Inspector and Neko Animator dock panel.
- In-viewport reference picture image plane rendering and interactive skin-weight vertex painting preview are metadata-only at present.
- `AnimationGraphSerializer` plugin node factory hookup for integrating `NekoAnimatorEvaluator` directly as an Animation Graph state node.
