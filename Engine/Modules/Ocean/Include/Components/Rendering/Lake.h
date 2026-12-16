#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// Footprint shape of a Sierra Water alpine lake surface centered at the entity's WorldTransform.
enum class LakeShape : uint8
{
    Ellipse = 0,
    Rectangle = 1,
    Spline = 2,
};

// Marks an entity as an independent alpine lake surface rendered with Sierra Water clear-lake
// optics, fetch-limited directional waves, refracted bed caustics, planar/sky reflections,
// shoreline swash foam, and an optional intake whirlpool vortex. Can be used alone or alongside Ocean.
struct LakeSurface
{
    // @ge-tooltip Basin footprint shape (Ellipse or Rectangle) scaled by HalfExtents and Transform.scale.
    LakeShape Shape = LakeShape::Ellipse;

    // @ge-tooltip Half-width (X) and half-length (Z) of the lake surface in local meters.
    Mathematics::Vector2 HalfExtents{40.0f, 30.0f};

    // @ge-tooltip Tessellation divisions along each horizontal axis (quad grid resolution = N x N).
    // @ge-range 16 192
    uint32 GridDivisions = 96u;

    // @ge-tooltip Normalized border feather fraction where waves and opacity taper smoothly at the rim.
    // @ge-range 0 0.5
    float32 EdgeFeather = 0.04f;

    // @ge-tooltip Water clarity multiplier; higher values yield deeper crystal-clear transmission.
    // @ge-range 0.1 4
    float32 Clarity = 1.0f;

    // @ge-tooltip Linear RGB spectral absorption coefficients per meter (red absorbs fastest, blue slowest).
    ColorLinear Absorption{0.298f, 0.058f, 0.044f, 1.0f};

    // @ge-tooltip Volumetric emerald-teal alpine basin scattering tint seen in clear deeper water.
    ColorLinear BasinTint{0.0023f, 0.0167f, 0.0144f, 1.0f};

    // @ge-tooltip Subtle blue-teal skylight return visible inside shaded deep water.
    ColorLinear SkyReturnTint{0.008f, 0.026f, 0.058f, 1.0f};

    // @ge-tooltip Scales screen-space bed refraction displacement through surface waves.
    // @ge-range 0 2
    float32 RefractionStrength = 1.0f;

    // @ge-tooltip Simulates a camera polarizing filter attenuating glare near Brewster's angle.
    bool PolarizingFilter = false;

    // @ge-tooltip Drives WindSpeed and WindDirectionDegrees from the world's SceneWind component.
    bool UseSceneWind = false;

    // @ge-tooltip Wind forcing multiplier driving capillary ripples, wave slope steepness, and glitter.
    // @ge-range 0 3
    float32 WindSpeed = 1.0f;

    // @ge-tooltip Wind heading in degrees around the lake plane.
    // @ge-range -180 180
    float32 WindDirectionDegrees = 25.0f;

    // @ge-tooltip Amplitude multiplier for fetch-limited directional lake gravity swell modes.
    // @ge-range 0 3
    float32 SwellAmplitude = 1.0f;

    // @ge-tooltip Strength of multi-scale wind and capillary surface ripple normals.
    // @ge-range 0 2.5
    float32 RippleStrength = 1.0f;

    // @ge-tooltip Strength of wind-aligned anisotropic solar glitter and low-sun horizon arc.
    // @ge-range 0 3
    float32 SunGlitterStrength = 1.0f;

    // @ge-tooltip Intensity of refracted sun caustics projected onto shallow beds and submerged rocks.
    // @ge-range 0 3
    float32 CausticsStrength = 1.0f;

    // @ge-tooltip Water depth threshold (meters) where shoreline swash bubbles and wet contact appear.
    // @ge-range 0 2
    float32 ShoreFoamWidth = 0.25f;

    // @ge-tooltip Opacity strength of shoreline swash flecks and bank contact meniscus.
    // @ge-range 0 2
    float32 ShoreFoamStrength = 0.85f;

    // @ge-tooltip Vertical water-depth / shore-elevation meniscus (meters) where wet-bank darkening and sheen appear.
    // @ge-range 0 1.5
    float32 WetShoreHeight = 0.22f;

    // @ge-tooltip Enables submerged spectral absorption, Snell's window, and waterline meniscus when the camera dips below the lake.
    bool UnderwaterTint = true;

    // @ge-tooltip Enables mirrored planar reflection of terrain, trees, sky, and scene geometry across the lake plane.
    bool PlanarReflections = true;

    // @ge-tooltip Strength of the planar mirror reflection blended via physical dielectric Fresnel.
    // @ge-range 0 2
    float32 PlanarReflectionStrength = 0.92f;

    // @ge-tooltip Planar reflection render-target resolution scale relative to the viewport.
    // @ge-range 0.125 1
    float32 PlanarReflectionScale = 0.5f;

    // @ge-tooltip Enables an interactive Euler pressure-balance whirlpool / intake funnel on the lake surface.
    bool WhirlpoolEnabled = false;

    // @ge-tooltip Circulation strength and spiral agitation intensity of the whirlpool funnel.
    // @ge-range 0 2
    float32 WhirlpoolStrength = 1.0f;

    // @ge-tooltip Radial scale of the whirlpool funnel in meters.
    // @ge-range 0.3 20
    float32 WhirlpoolRadius = 2.5f;

    // @ge-tooltip Maximum center drawdown depth of the whirlpool funnel in meters.
    // @ge-range 0.1 10
    float32 WhirlpoolDepth = 1.8f;

    // @ge-tooltip Local XZ offset of the whirlpool center from the lake center in meters.
    Mathematics::Vector2 WhirlpoolOffsetXZ{0.0f, 0.0f};
};

} // namespace GameEngine::Components
