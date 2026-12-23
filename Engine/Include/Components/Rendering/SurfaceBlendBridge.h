#pragma once

#include "Components/AssetRef.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Silhouette profile for procedural blend-zone transition geometry where a mesh meets terrain or another surface.
enum class SurfaceBlendBridgeProfile : uint8
{
    ConcaveFillet = 0, // Smooth concave transition skirt between mesh wall and terrain
    SoilMound = 1,     // Raised organic earth/moss mound tapering cleanly into terrain
    RootCollar = 2,    // Multi-lobed flared root-collar / soil buttress around tree trunks
    RubbleSkirt = 3,   // Clumped rocky talus / scree skirt around cliffs and boulders
};

/// Optional non-destructive procedural blend-zone transition mesh generated along the 3D intersection
/// contour where this entity's mesh meets Terrain / CBTTerrain (or an underlying surface).
/// Combines real 3D silhouette/elevation transition with screen-space SurfaceBlend shading.
struct SurfaceBlendBridge
{
    static constexpr float32 kMinWidthMeters = 0.05f;
    static constexpr float32 kMaxWidthMeters = 6.0f;
    static constexpr float32 kMinRiseMeters = 0.0f;
    static constexpr float32 kMaxRiseMeters = 4.0f;
    static constexpr float32 kMinFilletCurve = 0.05f;
    static constexpr float32 kMaxFilletCurve = 1.0f;
    static constexpr int32 kMinRadialSegments = 12;
    static constexpr int32 kMaxRadialSegments = 192;
    static constexpr int32 kMinProfileRings = 2;
    static constexpr int32 kMaxProfileRings = 24;
    static constexpr float32 kMinNoiseAmplitude = 0.0f;
    static constexpr float32 kMaxNoiseAmplitude = 1.0f;
    static constexpr float32 kMinNoiseScale = 0.1f;
    static constexpr float32 kMaxNoiseScale = 25.0f;
    static constexpr int32 kMinClumpLobes = 0;
    static constexpr int32 kMaxClumpLobes = 16;
    static constexpr float32 kMinUvTiling = 0.05f;
    static constexpr float32 kMaxUvTiling = 20.0f;

    // @ge-tooltip Enable non-destructive procedural blend-zone bridge geometry around this entity's base.
    bool Enabled = true;

    // @ge-tooltip Silhouette profile: ConcaveFillet, SoilMound, RootCollar (flared lobes), or RubbleSkirt.
    SurfaceBlendBridgeProfile Profile = SurfaceBlendBridgeProfile::ConcaveFillet;

    // @ge-range 0.05 6.0
    // @ge-tooltip Outward blend-zone skirt width along the terrain in meters.
    float32 Width = 0.70f;

    // @ge-range 0.0 4.0
    // @ge-tooltip Vertical rise height climbing up the placed mesh surface in meters.
    float32 RiseHeight = 0.38f;

    // @ge-range 0.05 1.0
    // @ge-tooltip Fillet curvature factor (low = steep concave sweep, high = fuller rounded mound/collar).
    float32 FilletCurve = 0.55f;

    // @ge-range 12 192
    // @ge-tooltip Angular subdivision count around the traced intersection contour.
    int32 RadialSegments = 48;

    // @ge-range 2 24
    // @ge-tooltip Cross-sectional ring count from the inner mesh ring to the outer terrain ring.
    int32 ProfileRings = 8;

    // @ge-range 0.0 1.0
    // @ge-tooltip Organic height and radial breakup noise amplitude in meters.
    float32 NoiseAmplitude = 0.14f;

    // @ge-range 0.1 25.0
    // @ge-tooltip Spatial frequency of organic surface breakup noise.
    float32 NoiseScale = 2.6f;

    // @ge-range 0 16
    // @ge-tooltip Number of organic radial lobes for RootCollar buttresses or RubbleSkirt clumps.
    int32 ClumpLobes = 5;

    // @ge-range 0.0 0.3
    // @ge-tooltip Subtle downward tuck of the outermost lip under steep curved terrain to avoid hairline gaps.
    float32 TerrainSink = 0.03f;

    // @ge-range 0.0 0.3
    // @ge-tooltip Subtle inward tuck of the inner ring into the source mesh surface to stay watertight.
    float32 MeshInset = 0.02f;

    // @ge-range 0.05 20.0
    // @ge-tooltip World-space UV tiling multiplier across the generated bridge skirt.
    float32 UvTiling = 1.0f;

    // @ge-tooltip Optional material override for the generated bridge mesh (empty inherits the host mesh material).
    Components::MaterialRef MaterialOverride;

    // @ge-tooltip Automatically apply screen-space SurfaceBlend to the generated bridge so its inner and outer edges melt seamlessly.
    bool InheritSurfaceBlend = true;

    // @ge-tooltip Allow the generated bridge geometry to cast shadows.
    bool CastShadows = true;

    // @ge-tooltip Allow the generated bridge geometry to receive shadows.
    bool ReceiveShadows = true;
};

static_assert(std::is_trivially_copyable_v<SurfaceBlendBridge>,
              "SurfaceBlendBridge must be trivially copyable for ECS");
static_assert(std::is_standard_layout_v<SurfaceBlendBridge>,
              "SurfaceBlendBridge must be standard layout for ECS");

} // namespace GameEngine::Components
