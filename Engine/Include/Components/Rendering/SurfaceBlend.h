#pragma once

#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::Components
{

/// World-space seam blend size preset assigned per entity or used as a scene default.
/// When two intersecting surfaces use different presets, the smaller blend radius wins
/// symmetrically on both sides of the seam.
enum class SurfaceBlendPreset : uint8_t
{
    None = 0,
    Small = 1,
    Medium = 2,
    Large = 3,
    ExtraLarge = 4,
};

/// Hardware quality tier scaling sample count, screen search radius, and bilateral filtering.
enum class SurfaceBlendQuality : uint8_t
{
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
};

/// Diagnostic output modes for inspecting seam presets, overlap precedence, and live blending.
enum class SurfaceBlendDebugMode : uint8_t
{
    Off = 0,
    PresetAndSeamMap = 1,
    SeamWeightHeatmap = 2,
    SplitCompare = 3,
};

/// Per-entity screen-space surface blending configuration.
/// Attach to any opaque mesh, terrain, or particle entity to override global and auto-blend
/// defaults, opt out of blending, or assign blend group and exclusion masks.
struct SurfaceBlend
{
    static constexpr float32 kMinCustomRadiusMeters = 0.0f;
    static constexpr float32 kMaxCustomRadiusMeters = 4.0f;
    static constexpr uint8_t kDefaultGroupMask = 0x01u;
    static constexpr uint8_t kTerrainGroupMask = 0x01u;
    static constexpr uint8_t kEnvironmentGroupMask = 0x01u;
    static constexpr uint8_t kDynamicActorGroupMask = 0x02u;

    /// Blend size preset controlling default world-space seam width and softness.
    SurfaceBlendPreset Preset = SurfaceBlendPreset::Medium;

    /// Optional world-space blend radius override in meters (0 uses the selected preset radius).
    float32 CustomRadius = 0.0f; // @ge-range 0 4

    /// Bitmask of blend groups (8 channels) this surface participates in.
    /// Two intersecting surfaces blend only when their effective masks share at least one bit.
    uint8_t BlendGroupMask = kDefaultGroupMask;

    /// Bitmask of blend groups cleared from BlendGroupMask before matching neighbors.
    uint8_t ExcludeGroupMask = 0x00u;

    /// False opts this entity out of surface blending completely, overriding global defaults.
    bool Enabled = true;

    /// True prevents automatic placed-asset terrain blending rules from affecting this entity.
    bool ExcludeFromAutoBlend = false;
};

} // namespace GameEngine::Components
