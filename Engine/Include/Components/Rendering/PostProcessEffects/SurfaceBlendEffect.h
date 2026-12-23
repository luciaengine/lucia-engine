#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{

/// Post-process volume override for screen-space mesh-to-mesh and mesh-to-terrain blending.
/// Attach to the same entity as a PostProcessVolume to customize seam radii, noise breakup,
/// auto-blend rules, quality tier, or diagnostic overlays in a world or local volume.
struct SurfaceBlendEffect
{
    static constexpr float32 kMinRadiusMeters = 0.01f;
    static constexpr float32 kMaxRadiusMeters = 4.0f;
    static constexpr float32 kMaxNoiseScale = 50.0f;
    static constexpr float32 kMinNoiseScale = 0.1f;
    static constexpr float32 kMinAutoThresholdMeters = 0.05f;
    static constexpr float32 kMaxAutoThresholdMeters = 10.0f;
    static constexpr int32 kPresetMax = 4;
    static constexpr int32 kQualityMax = 3;
    static constexpr int32 kDebugModeMax = 3;

    bool Enabled{true};
    // Off pins the effect off wherever its volume applies: a value the volume blend reads.
    static constexpr bool KeepsOwnEnabledField = true;

    /// Overall seam blend strength [0, 1] (0 disables the pass).
    float32 BlendStrength{1.0f};

    /// Blend all opaque meshes by default without requiring per-entity SurfaceBlend components.
    bool BlendAllMeshesByDefault{false};

    /// Automatically blend placed environment assets (trees, rocks, boulders, cliffs, props)
    /// against Terrain and CBTTerrain surfaces without manual per-entity setup.
    bool AutoBlendPlacedAssetsOnTerrain{true};

    /// Include Terrain and CBTTerrain surfaces in automatic terrain blending.
    bool AutoBlendTerrain{true};

    /// Include trees, forest stands, and foliage trunks in automatic terrain blending.
    bool AutoBlendTreesAndFoliage{true};

    /// Include rocks, boulders, cliffs, and static props in automatic terrain blending.
    bool AutoBlendRocksAndStaticProps{true};

    /// Automatically exclude skinned characters and dynamic actors from terrain blending.
    bool ExcludeCharactersAndDynamicActors{true};

    /// Default preset index (0=None, 1=Small, 2=Medium, 3=Large, 4=ExtraLarge) when BlendAllMeshesByDefault is on.
    int32 DefaultPreset{2};

    /// Automatic preset index for Terrain / CBTTerrain surfaces (default: Large).
    int32 AutoTerrainPreset{3};

    /// Automatic preset index for trees, rocks, boulders, and cliffs (default: Medium).
    int32 AutoLargeAssetPreset{2};

    /// Automatic preset index for smaller static props (default: Small).
    int32 AutoSmallPropPreset{1};

    /// World bounding radius (meters) above which a static prop uses AutoLargeAssetPreset.
    float32 AutoLargeAssetThresholdMeters{0.75f};

    /// World-space blend radius (meters) for each size preset.
    float32 SmallRadiusMeters{0.12f};
    float32 MediumRadiusMeters{0.28f};
    float32 LargeRadiusMeters{0.55f};
    float32 ExtraLargeRadiusMeters{1.00f};

    /// Falloff softness [0, 1] for each size preset.
    float32 SmallSoftness{0.45f};
    float32 MediumSoftness{0.55f};
    float32 LargeSoftness{0.65f};
    float32 ExtraLargeSoftness{0.75f};

    /// Organic seam noise breakup amplitude [0, 1].
    float32 NoiseAmplitude{0.35f};

    /// Organic seam noise frequency (cycles per meter in world space, or normalized screen scale).
    float32 NoiseScale{4.0f};

    /// True anchors organic breakup in 3D world space; false uses screen-space noise.
    bool UseWorldSpaceNoise{true};

    /// False uses smooth bilateral blending; true uses stochastic interleaved-gradient dithering.
    bool DitheredBlend{false};

    /// Hardware quality tier (0=Low, 1=Medium, 2=High, 3=Ultra).
    int32 Quality{1};

    /// Debug visualization mode (0=Off, 1=PresetAndSeamMap, 2=SeamWeightHeatmap, 3=SplitCompare).
    int32 DebugMode{0};

    /// Horizontal split divider position [0, 1] for SplitCompare debug mode.
    float32 SplitPosition{0.5f};
};

} // namespace GameEngine::Components
