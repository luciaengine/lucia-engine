# Crayon Humans

Clean-room C++20 stylized humanoid character creator, animation studio, Scene View gizmo suite, and CC BY 4.0 attribution exporter for Lucia Engine.

## License and Exclusions

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None. All runtime, editor, gizmo, and test code in this package is an original clean-room C++20 implementation.
- **Explicit GPL exclusions:** Upstream `addons/blender/` and `site/addons.json` (licensed GPL-3.0-or-later) are strictly excluded and must never be imported or referenced in this repository or package.
- **Character asset attribution:** Separately obtained CC BY 4.0 stylized humanoid character assets are not bundled here. Any project exporting or shipping stylized characters built with this workflow should preserve the CC BY 4.0 attribution notice (`"Made with Crayon Humans"`), supported directly by the built-in attribution sidecar exporter.

## Features

### Native Runtime (`Native/`)
- **`CrayonCharacter` ECS Component (`CrayonCharacterComponent.h`):** Compact (`<= 256` bytes), trivially copyable component preserving `TargetRestPose = 1` (`T-Pose`) by default.
- **Templates & Body Sculpting (`CrayonCharacterPreset.{h,cpp}`):**
  - 8 named stylized archetypes (`Athlete`, `Stylized Adult`, `Compact`, `Tall`, `Heroic`, `Chibi`, `Slender`, `Heavy`) with persona metadata.
  - Base build blend (`Neutral`, `Feminine`, `Masculine`), macro sliders (`Height`, `Age`, `Weight`, `Muscle`), 10 body proportion sliders (`Head Scale`, `Neck Length`, `Shoulder Width`, `Chest Depth`, `Waist Width`, `Hip Width`, `Arm Length`, `Leg Length`, `Limb Bulk`, `Hand / Foot Scale`), and A-Pose / T-Pose rest-pose normalization.
- **Face & Expressions (`CrayonCharacterPreset.{h,cpp}`, `CrayonCharacterSystem.cpp`):**
  - 7 facial regions (`Brows`, `Eyes`, `Cheeks`, `Nose`, `Jaw`, `Mouth`, `Tongue`) plus 8 expression presets (`Neutral`, `Smile`, `Laugh`, `Frown`, `Surprised`, `Angry`, `Focused`, `Sleepy`) driving live value-gated 52-channel `Components::MorphTargetWeights` and jaw pose.
- **Skin & Surface Look:** Display modes (`Dressed / Textured`, `Body / Clay`, `Weights`, `Wireframe / Mesh`), shading styles (`Matte Clay`, `Toon Rim`, `Crayon Hatch`), 8 skin tone presets, rim intensity, hatch density, skeleton overlay toggle, and LOD quality (`LOD 0`..`LOD 3`, `Source`).
- **Hair & Groom:** 7 hairstyle presets (`Swept Back`, `Half-Up Bun`, `Short`, `Long`, `Shaved`, `Bob`, `Ponytail`), strand length, volume, curl, moving hair dynamics toggle, stiffness, and gravity.
- **Clothes, Wardrobe, Tailoring & Cloth Physics:** 9 curated outfit looks (`Off Duty`, `Riviera`, `Gallery`, `Workwear`, `Weekend`, `Studio`, `Training`, `Jacket`, `Suit`), 7 tops, 7 bottoms, 5 footwear styles, 6 fabrics (`Cotton`, `Denim`, `Silk`, `Leather`, `Wool`, `Knit`), fit/ease tailoring, moving cloth toggle, stiffness, drape, damping, wind strength, and wind direction.
- **Animate / Procedural Motion Library:** 33 procedural motion clips synthesized onto `CanonicalHumanoidPose` across all 14 categories (`Idles`, `Walks`, `Runs`, `Jumps`, `Dance`, `Combat`, `Parkour`, `Sitting`, `Social`, `Everyday`, `Stealth`, `Climbing`, `Turns`, `Work & Tools`), with case-insensitive search, play/pause, loop, speed, normalized cycle scrubbing, and sagittal pose mirroring.
- **Export & Attribution:** Format selector (`GLB`, `VRM`, `FBX`, `glTF`, `BVH`, `OBJ`), BVH motion writer, JSON export manifest, and CC BY 4.0 `.attribution.json` sidecar writer/reader under `Assets/Exports/CrayonHumans/`.
- **Scene Persistence (`CrayonCharacterSceneSchema.cpp`):** Full scene serialization and parsing for all `CrayonCharacter` fields.

### Editor Studio, Inspector & Scene View Tools (`Editor/`, `Assets/UI/`)
- **Dockable Crayon Humans Studio (`CrayonHumansPanel.{h,cpp}`, `CrayonHumansPanel.{uxml,css}`):** Native Lucia UI featuring category tabs (`Body`, `Face`, `Skin`, `Hair`, `Clothes`, `Animate`, `Export`), `SearchFieldWithFilter` motion/preset search, Scene View framing bar (`Full`, `Face`, `Hands`, `Feet`, `Textured/Clay`, `Skeleton`), `<CollapsibleInfoCard>`, standard inspector controls, and coalesced Undo/Redo.
- **Component Inspector (`CrayonHumansInspector.{h,cpp}`):** Full section-based inspector covering all 7 character categories with `InspectorUI::AddInfoCard`, drag-scrub sliders, dropdowns, toggles, export actions, and coalesced Undo/Redo.
- **Scene View Gizmo (`CrayonHumansGizmo.{h,cpp}`):** Live 3D height ruler with vertical decimeter/half-meter scale ticks, shoulder/chest/waist/hip/crown proportion rings, always-on-top 3D skeleton overlay when `ShowSkeleton` is active, and cloth wind direction arrow.
- **Hierarchy Create Menu (`CrayonHumansEditorModuleInit.cpp`):** Registers `Create/Animation/Crayon Character` (`0x51A10003u`, priority `-79`) with an undoable `IEditorCommand` spawning a rigged stylized character carrying `CrayonCharacter` and 52-channel `MorphTargetWeights`.
