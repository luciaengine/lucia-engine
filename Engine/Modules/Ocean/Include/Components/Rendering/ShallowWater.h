#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Color.h"
#include "Types/Types.h"

namespace GameEngine::Components
{

// Footprint shape of a Shallow Water pond surface centered at the entity's WorldTransform.
enum class ShallowWaterShape : uint8
{
    Ellipse = 0,
    Rectangle = 1,
};

// Interactive shallow-water pond surface with a 2D heightfield wave solver, breaking water sheets,
// ballistic spray droplets, refracted Voronoi caustics, planar reflections, absorption, Fresnel,
// capillary ripples, sun glints, and entrained foam. Can run standalone or alongside Ocean and Lake.
struct ShallowWater
{
    // @ge-tooltip Basin footprint shape (Ellipse or Rectangle) scaled by HalfExtents and Transform.scale.
    ShallowWaterShape Shape = ShallowWaterShape::Ellipse;

    // @ge-tooltip Half-width (X) and half-length (Z) of the pond surface in local meters.
    Mathematics::Vector2 HalfExtents{4.5f, 4.5f};

    // @ge-tooltip Heightfield simulation grid resolution per axis (mesh divisions = Resolution - 1).
    // @ge-range 65 481
    uint32 GridResolution = 161u;

    // @ge-tooltip Normalized border feather fraction where waves and opacity taper smoothly at the rim.
    // @ge-range 0 0.5
    float32 EdgeFeather = 0.04f;

    // @ge-tooltip Wave propagation speed in meters per second.
    // @ge-range 0.2 4
    float32 WaveSpeed = 1.48f;

    // @ge-tooltip Amplitude multiplier for the three ambient wind swell modes.
    // @ge-range 0 3
    float32 SwellAmplitude = 1.0f;

    // @ge-tooltip Per-tick (60 Hz) retention factor for entrained surface foam.
    // @ge-range 0.8 0.995
    float32 FoamDecay = 0.934f;

    // @ge-tooltip Reveals the pond bed beneath the surface; 0 shows the flat OpeningBlue film.
    // @ge-range 0 1
    float32 Transparency = 1.0f;

    // @ge-tooltip Depth-based Beer-Lambert spectral absorption and underwater haze weight.
    // @ge-range 0 1
    float32 Absorption = 1.0f;

    // @ge-tooltip Planar mirror and environment reflection blend weight.
    // @ge-range 0 1
    float32 Reflections = 1.0f;

    // @ge-tooltip Grazing-angle Fresnel boost weight for reflections.
    // @ge-range 0 1
    float32 Fresnel = 1.0f;

    // @ge-tooltip Vertical wave displacement, slope bending, and steep-face sky blend weight.
    // @ge-range 0 1
    float32 Waves = 1.0f;

    // @ge-tooltip Screen-space Snell refraction distortion weight for the pond bed.
    // @ge-range 0 1
    float32 Refraction = 1.0f;

    // @ge-tooltip Animated Voronoi solar caustics projected onto the submerged bed.
    // @ge-range 0 1
    float32 Caustics = 1.0f;

    // @ge-tooltip Multi-scale capillary ripples and floating-body contact meniscus weight.
    // @ge-range 0 1
    float32 FineRipples = 1.0f;

    // @ge-tooltip Direct sun glints, sparkle glitter, and meniscus rim highlight weight.
    // @ge-range 0 1
    float32 Sunlight = 1.0f;

    // @ge-tooltip Aerated surface foam islands, wake foam, and crest translucency weight.
    // @ge-range 0 1
    float32 Foam = 1.0f;

    // @ge-tooltip Breaking water crown sheets and ballistic spray droplets opacity weight.
    // @ge-range 0 1
    float32 Spray = 1.0f;

    // @ge-tooltip Linear RGB absorption coefficients per meter (red absorbs fastest, blue slowest).
    ColorLinear AbsorptionCoefficients{2.96f, 1.10f, 0.84f, 1.0f};

    // @ge-tooltip Darker linear RGB underwater haze tint for deep shaded regions.
    ColorLinear HazeDark{0.002f, 0.048f, 0.056f, 1.0f};

    // @ge-tooltip Lighter linear RGB underwater haze tint modulated by low-frequency noise.
    ColorLinear HazeLight{0.006f, 0.137f, 0.146f, 1.0f};

    // @ge-tooltip Flat linear RGB film color shown when Transparency is 0.
    ColorLinear OpeningBlue{0.00273f, 0.21223f, 0.42327f, 1.0f};

    // @ge-tooltip Enables mirrored planar reflection of scene geometry across the pond plane.
    bool PlanarReflections = true;

    // @ge-tooltip Planar reflection render-target resolution scale relative to the viewport.
    // @ge-range 0.25 1
    float32 PlanarReflectionScale = 0.8f;

    // @ge-tooltip Automatically splashes and leaves wakes from moving physics bodies, characters, and splashers.
    bool AutoSplashPhysicsBodies = true;

    // @ge-tooltip Vertical distance band around the water plane in meters where bodies interact.
    // @ge-range 0.1 5
    float32 InteractionHeightBand = 1.25f;

    // @ge-tooltip Default contact/meniscus sphere radius in meters for the primary interacting body.
    // @ge-range 0.05 2
    float32 BodyRadius = 0.245f;

    // @ge-tooltip Interval in seconds between automatic ambient splashes (0 disables).
    // @ge-range 0 10
    float32 AmbientSplashInterval = 0.0f;

    // @ge-tooltip Reference bed depth in meters for two-pass refracted wave caustics (splash/wake rings).
    // @ge-range 0.1 4
    float32 CausticReferenceDepth = 0.58f;

    // @ge-tooltip Runs 2D heightfield wave propagation and gradient packing on the GPU via compute shaders.
    bool UseGpuWaveSolver = true;
};

} // namespace GameEngine::Components
