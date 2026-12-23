#pragma once

#include "AssetCore/GUID.h"
#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Visualization mode for inspecting individual procedural aging masks in the viewport.
enum class SurfaceAgingDebugView : uint8
{
    Final = 0,
    EdgeWear = 1,
    WearTear = 2,
    Cavities = 3,
    Dirt = 4,
    DecayingPaint = 5,
    PaintPeelEdges = 6,
    Moss = 7,
    Curvature = 8,
    OrientationTopSide = 9,
    Height = 10,
    LocalBrushMask = 11,
};

/// Curated starting presets for procedural surface aging and placement.
enum class SurfaceAgingPreset : uint8
{
    Custom = 0,
    WeatheredPaintedMetal = 1,
    AgedConcreteMoss = 2,
    AbandonedPlaster = 3,
    MuddyTerrainDebris = 4,
    SunBakedWood = 5,
    SubtleEdgeWear = 6,
};

/// Selects which curvature polarity drives a surface layer or scatter rule.
enum class SurfaceCurvatureMode : uint8
{
    Convex = 0,
    Concave = 1,
    Absolute = 2,
    SignedBand = 3,
};

/// Surface orientation band relative to the configured up vector.
enum class SurfaceOrientationTarget : uint8
{
    All = 0,
    Top = 1,
    Side = 2,
    Underside = 3,
    CustomSlope = 4,
};

/// Elevation domain for height masking across layers and micro-scatter.
enum class SurfaceHeightMaskMode : uint8
{
    Off = 0,
    ObjectLocal = 1,
    WorldSpace = 2,
    GroundProximity = 3,
};

/// Bundled moss species (maps to Models/Moss/*.glb and Textures/Moss/*.png).
enum class SurfaceMossSpecies : uint8
{
    Cushion = 0,
    Feather = 1,
    Gold = 2,
    Silver = 3,
    Star = 4,
    Mixed = 5,
};

/// Interactive Scene View mask brush operation.
enum class SurfaceAgingBrushMode : uint8
{
    Boost = 0,
    Erase = 1,
    Smooth = 2,
};

/// Target layer channel for local Scene View brush boost/erase strokes.
enum class SurfaceAgingMaskLayer : uint8
{
    Global = 0,
    EdgeWear = 1,
    WearTear = 2,
    Cavities = 3,
    Dirt = 4,
    DecayingPaint = 5,
    Moss = 6,
    MicroScatter = 7,
};

/// Unified multi-scale curvature controls shared by meshes and terrain heightfields.
struct SurfaceCurvatureSettings
{
    SurfaceCurvatureMode Mode = SurfaceCurvatureMode::Convex;
    uint8 _Pad0[3] = {};
    float32 RadiusMeters = 0.25f; // @ge-range 0.01 16
    float32 Threshold = 0.15f;    // @ge-range 0 1
    float32 Falloff = 0.25f;      // @ge-range 0.01 1
    float32 BandMin = -0.35f;     // @ge-range -1 1
    float32 BandMax = 0.35f;      // @ge-range -1 1
};

/// Unified Top vs Side vs Underside surface orientation controls.
struct SurfaceOrientationSettings
{
    SurfaceOrientationTarget Target = SurfaceOrientationTarget::All;
    bool UseWorldSpaceUp = true;
    uint8 _Pad0[2] = {};
    Mathematics::Vector3 UpDirection{0.0f, 1.0f, 0.0f};
    float32 TopAngleDeg = 42.0f;       // @ge-range 5 85
    float32 SideAngleDeg = 35.0f;      // @ge-range 5 85
    float32 Contrast = 0.35f;          // @ge-range 0.01 1
    float32 NoiseBreakup = 0.25f;      // @ge-range 0 1
    float32 TopStrength = 1.0f;        // @ge-range 0 1
    float32 SideStrength = 1.0f;       // @ge-range 0 1
    float32 UndersideStrength = 0.35f; // @ge-range 0 1
    float32 CustomMinDot = 0.2f;       // @ge-range -1 1
    float32 CustomMaxDot = 1.0f;       // @ge-range -1 1
};

/// Unified height mask settings (object-local 0..1, world elevation, or ground proximity).
struct SurfaceHeightMaskSettings
{
    SurfaceHeightMaskMode Mode = SurfaceHeightMaskMode::Off;
    bool Invert = false;
    uint8 _Pad0[2] = {};
    float32 MinHeight = 0.0f;     // @ge-range -500 500
    float32 MaxHeight = 1.0f;     // @ge-range -500 500
    float32 Falloff = 0.15f;      // @ge-range 0.001 50
    float32 NoiseBreakup = 0.2f;  // @ge-range 0 1
    float32 GroundHeight = 0.0f;  // @ge-range -500 500
};

/// Layer 1: Curvature/convexity-driven edge chipping and metallic/roughness wear.
struct EdgeWearLayerSettings
{
    bool Enabled = true;
    SurfaceOrientationTarget OrientationTarget = SurfaceOrientationTarget::All;
    bool UseHeightMask = false;
    uint8 _Pad0 = 0;
    float32 Intensity = 0.65f;          // @ge-range 0 1
    float32 CurvatureThreshold = 0.18f; // @ge-range 0 1
    float32 ChippingScale = 6.0f;       // @ge-range 0.25 64
    float32 BreakupNoise = 0.45f;       // @ge-range 0 1
    ColorLinear ExposedColor{0.62f, 0.60f, 0.56f, 1.0f};
    float32 Roughness = 0.28f;          // @ge-range 0.04 1
    float32 Metallic = 0.78f;           // @ge-range 0 1
    float32 NormalStrength = 0.55f;     // @ge-range 0 2
    float32 AoStrength = 0.25f;         // @ge-range 0 1
};

/// Layer 2: Scratches, scuffs, surface abrasion, and micro-damage breakup.
struct WearTearLayerSettings
{
    bool Enabled = true;
    SurfaceOrientationTarget OrientationTarget = SurfaceOrientationTarget::All;
    bool UseHeightMask = false;
    uint8 _Pad0 = 0;
    float32 Intensity = 0.45f;       // @ge-range 0 1
    float32 ScratchDensity = 0.55f;  // @ge-range 0 1
    float32 ScratchLength = 0.35f;   // @ge-range 0.05 2
    float32 ScuffIntensity = 0.45f;  // @ge-range 0 1
    float32 AbrasionScale = 8.0f;    // @ge-range 0.5 64
    ColorLinear Color{0.48f, 0.45f, 0.41f, 1.0f};
    float32 RoughnessShift = 0.22f;  // @ge-range -0.5 0.5
    float32 MetallicShift = 0.15f;   // @ge-range -0.5 0.5
    float32 NormalStrength = 0.50f;  // @ge-range 0 2
    float32 AoDarken = 0.20f;        // @ge-range 0 1
};

/// Layer 3: Concavity/crevice accumulation, ambient darkening, and recessed pitting.
struct CavityLayerSettings
{
    bool Enabled = true;
    bool UseHeightMask = false;
    uint8 _Pad0[2] = {};
    float32 Intensity = 0.60f;       // @ge-range 0 1
    float32 DepthThreshold = 0.12f;  // @ge-range 0 1
    float32 GrimeScale = 5.0f;       // @ge-range 0.25 64
    float32 PittingStrength = 0.35f; // @ge-range 0 1
    ColorLinear Color{0.11f, 0.10f, 0.09f, 1.0f};
    float32 Roughness = 0.90f;       // @ge-range 0.04 1
    float32 AoDarken = 0.72f;        // @ge-range 0 1
    float32 NormalStrength = 0.60f;  // @ge-range 0 2
};

/// Layer 4: Orientation-aware dirt (top settled dust, side streaks, ground splash, crevices).
struct DirtLayerSettings
{
    bool Enabled = true;
    bool UseHeightMask = true;
    uint8 _Pad0[2] = {};
    float32 Intensity = 0.55f;            // @ge-range 0 1
    float32 GroundSplashStrength = 0.65f; // @ge-range 0 1
    float32 GroundFadeHeight = 0.85f;     // @ge-range 0.05 20
    float32 TopDustStrength = 0.60f;      // @ge-range 0 1
    float32 SideStreakStrength = 0.50f;   // @ge-range 0 1
    float32 StreakLength = 1.6f;          // @ge-range 0.2 8
    float32 CreviceFill = 0.55f;          // @ge-range 0 1
    ColorLinear TopDustColor{0.42f, 0.38f, 0.32f, 1.0f};
    ColorLinear SideMudColor{0.18f, 0.14f, 0.10f, 1.0f};
    float32 Roughness = 0.88f;            // @ge-range 0.04 1
    float32 NormalStrength = 0.55f;       // @ge-range 0 2
    float32 AoStrength = 0.45f;           // @ge-range 0 1
};

/// Layer 5: Old decaying paint (blistering, cracking, flaking, substrate reveal, and 3D curled peel flakes).
struct DecayingPaintLayerSettings
{
    bool Enabled = true;
    bool UseHeightMask = false;
    bool Generate3DPeels = true;
    uint8 _Pad0 = 0;
    float32 Coverage = 0.85f;          // @ge-range 0 1
    float32 DecayAmount = 0.48f;       // @ge-range 0 1
    float32 BlisterStrength = 0.45f;   // @ge-range 0 1
    float32 CrackScale = 4.5f;         // @ge-range 0.25 32
    float32 FlakeScale = 6.0f;         // @ge-range 0.25 32
    float32 EdgeCurlRelief = 0.75f;    // @ge-range 0 2
    float32 ParallaxDepth = 0.025f;    // @ge-range 0 0.1
    ColorLinear PaintColor{0.20f, 0.40f, 0.46f, 1.0f};
    float32 PaintRoughness = 0.46f;    // @ge-range 0.04 1
    float32 PaintMetallic = 0.02f;     // @ge-range 0 1
    ColorLinear SubstrateColor{0.34f, 0.26f, 0.21f, 1.0f};
    float32 SubstrateRoughness = 0.78f; // @ge-range 0.04 1
    float32 SubstrateMetallic = 0.35f;  // @ge-range 0 1
    ColorLinear PrimerColor{0.72f, 0.69f, 0.63f, 1.0f};
    float32 TopBlisterBoost = 0.35f;   // @ge-range 0 1
    float32 SideGravityDrip = 0.45f;   // @ge-range 0 1
    float32 PeelDensity = 0.65f;       // @ge-range 0 1
    float32 PeelScale = 0.055f;        // @ge-range 0.005 0.5
    float32 PeelCurlAngleDeg = 68.0f;  // @ge-range 10 165
    float32 PeelLiftMeters = 0.014f;   // @ge-range 0.001 0.15
    uint32 PeelMaxFlakes = 240u;       // @ge-range 0 2000
    float32 PeelFadeStartMeters = 18.0f; // @ge-range 1 200
    float32 PeelFadeEndMeters = 35.0f;   // @ge-range 2 400
};

/// Layer 6: Procedural moss surface blending and 3D moss tuft/cushion placement.
struct MossLayerSettings
{
    bool Enabled = false;
    SurfaceMossSpecies Species = SurfaceMossSpecies::Cushion;
    bool Spawn3DTufts = true;
    uint8 _Pad0 = 0;
    float32 Intensity = 0.55f;          // @ge-range 0 1
    float32 TopBias = 0.78f;            // @ge-range 0 1
    float32 CavityBias = 0.55f;         // @ge-range 0 1
    float32 CurvatureBias = 0.35f;      // @ge-range 0 1
    float32 HeightMoistureBias = 0.45f; // @ge-range 0 1
    float32 ShadeBias = 0.35f;          // @ge-range 0 1
    Mathematics::Vector3 ShadeDirection{0.0f, 0.0f, -1.0f};
    ColorLinear ColorTint{0.22f, 0.34f, 0.13f, 1.0f};
    float32 Roughness = 0.92f;          // @ge-range 0.04 1
    float32 FuzzStrength = 0.55f;       // @ge-range 0 1
    float32 NormalStrength = 0.70f;     // @ge-range 0 2
    float32 TuftDensity = 0.50f;        // @ge-range 0 1
    float32 TuftScale = 0.12f;          // @ge-range 0.01 1
    uint32 MaxTufts = 160u;             // @ge-range 0 1000
    float32 FadeDistanceMeters = 40.0f; // @ge-range 2 400
};

/// Automated 3D micro-scatter (dirt clumps, debris chips, fallen paint flakes, pebbles, specks).
struct MicroScatterLayerSettings
{
    bool Enabled = true;
    SurfaceCurvatureMode CurvatureMode = SurfaceCurvatureMode::Concave;
    uint8 _Pad0[2] = {};
    float32 Density = 0.50f;             // @ge-range 0 1
    float32 ScaleMin = 0.008f;           // @ge-range 0.002 0.25
    float32 ScaleMax = 0.028f;           // @ge-range 0.003 0.5
    float32 NormalAlignment = 0.85f;     // @ge-range 0 1
    float32 RandomRotation = 1.0f;       // @ge-range 0 1
    float32 DirtClumpWeight = 0.70f;     // @ge-range 0 1
    float32 DebrisChipWeight = 0.65f;    // @ge-range 0 1
    float32 FallenFlakeWeight = 0.80f;   // @ge-range 0 1
    float32 PebbleWeight = 0.55f;        // @ge-range 0 1
    float32 SpeckWeight = 0.60f;         // @ge-range 0 1
    float32 CavityWeight = 0.75f;        // @ge-range 0 1
    float32 TopLedgeWeight = 0.80f;      // @ge-range 0 1
    float32 GroundBaseWeight = 0.70f;    // @ge-range 0 1
    float32 BelowPeelWeight = 0.85f;     // @ge-range 0 1
    float32 CurvatureWeight = 0.45f;     // @ge-range 0 1
    float32 MinSlopeDeg = 0.0f;          // @ge-range 0 180
    float32 MaxSlopeDeg = 52.0f;         // @ge-range 0 180
    uint32 MaxInstances = 220u;          // @ge-range 0 2000
    float32 LodFadeStartMeters = 14.0f;  // @ge-range 1 200
    float32 CullDistanceMeters = 30.0f;  // @ge-range 2 400
};

/// Non-destructive procedural surface aging, decaying paint 3D peels, moss, and micro-scatter component.
/// Attach to any entity with a MeshRenderer or Terrain to layer weathering without modifying source assets.
struct SurfaceAging
{
    bool Enabled = true;
    SurfaceAgingPreset Preset = SurfaceAgingPreset::WeatheredPaintedMetal;
    SurfaceAgingDebugView DebugView = SurfaceAgingDebugView::Final;
    uint8 _Pad0 = 0;
    uint32 Seed = 1337u;
    float32 GlobalIntensity = 1.0f;    // @ge-range 0 2
    float32 PbrReliefStrength = 1.0f;  // @ge-range 0 2
    float32 DetailScale = 1.0f;        // @ge-range 0.1 16

    SurfaceCurvatureSettings Curvature{};
    SurfaceOrientationSettings Orientation{};
    SurfaceHeightMaskSettings Height{};

    EdgeWearLayerSettings EdgeWear{};
    WearTearLayerSettings WearTear{};
    CavityLayerSettings Cavities{};
    DirtLayerSettings Dirt{};
    DecayingPaintLayerSettings DecayingPaint{};
    MossLayerSettings Moss{};
    MicroScatterLayerSettings MicroScatter{};
};

static_assert(std::is_trivially_copyable_v<SurfaceAging>);
static_assert(std::is_standard_layout_v<SurfaceAging>);
static_assert(sizeof(SurfaceAging) <= 1024, "SurfaceAging stays within ECS component size guideline");

inline constexpr uint32 kMaxSurfaceAgingBrushStrokes = 32u;

/// One non-destructive local brush stroke in the host entity's local space.
struct SurfaceAgingBrushStroke
{
    Mathematics::Vector3 LocalCenter{};
    float32 Radius = 0.25f;   // @ge-range 0.01 25
    float32 Strength = 0.8f;  // @ge-range 0 1
    SurfaceAgingBrushMode Mode = SurfaceAgingBrushMode::Boost;
    SurfaceAgingMaskLayer TargetLayer = SurfaceAgingMaskLayer::Global;
    uint8 _Pad0[2] = {};
};

/// Optional serialized local mask edits painted with the Scene View Surface Aging brush.
struct SurfaceAgingBrushMask
{
    uint32 StrokeCount = 0u;
    uint32 Revision = 0u;
    SurfaceAgingBrushStroke Strokes[kMaxSurfaceAgingBrushStrokes] = {};
};

static_assert(std::is_trivially_copyable_v<SurfaceAgingBrushMask>);
static_assert(std::is_standard_layout_v<SurfaceAgingBrushMask>);
static_assert(sizeof(SurfaceAgingBrushMask) <= 1024,
              "SurfaceAgingBrushMask stays within ECS component size guideline");

/// Runtime-only non-destructive mesh/material override maintained by SurfaceAgingSystem.
// @ge-engine-internal SurfaceAgingSystem
struct SurfaceAgingOverride
{
    uint64 OverlayMeshGpuHandleId = 0u;
    GUID OverlayMaterialGuid{};
    uint32 GeneratedPeelCount = 0u;
    uint32 GeneratedMossTuftCount = 0u;
    uint32 GeneratedMicroScatterCount = 0u;
    bool Active = false;
    uint8 _Pad0[3] = {};
};

static_assert(std::is_trivially_copyable_v<SurfaceAgingOverride>);
static_assert(std::is_standard_layout_v<SurfaceAgingOverride>);

} // namespace GameEngine::Components
