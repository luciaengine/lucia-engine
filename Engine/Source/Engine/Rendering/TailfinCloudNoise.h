#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32_t kTailfinShapeNoiseSize = 96u;
inline constexpr uint32_t kTailfinDetailNoiseSize = 64u;
inline constexpr uint32_t kTailfinWeatherMapSize = 256u;
inline constexpr uint32_t kTailfinBlueNoiseSize = 64u;

inline constexpr float64 kTailfinWeatherWorldSpan = 64000.0;
inline constexpr float64 kTailfinEarthRadiusM = 6371000.0;
inline constexpr float64 kTailfinEarthCurvatureFactor = 0.5 / kTailfinEarthRadiusM;

inline constexpr uint32_t kTailfinNearCascadeSide = 256u;
inline constexpr uint32_t kTailfinNearCascadeLayers = 56u;
inline constexpr float kTailfinNearCascadeSpacing = 160.0f;

inline constexpr uint32_t kTailfinFarCascadeSide = 208u;
inline constexpr uint32_t kTailfinFarCascadeLayers = 32u;
inline constexpr float kTailfinFarCascadeSpacing = 1200.0f;

struct TailfinSkyPalette
{
    ColorLinear SunColor{1.0f, 1.0f, 1.0f};
    ColorLinear ZenithColor{0.02f, 0.08f, 0.25f};
    ColorLinear MidSkyColor{0.04f, 0.20f, 0.45f};
    ColorLinear HorizonColor{0.32f, 0.55f, 0.80f};
    ColorLinear HorizonWarmColor{0.80f, 0.90f, 0.98f};
    ColorLinear CloudTopAmbient{0.23f, 0.41f, 0.65f};
    ColorLinear CloudBaseAmbient{0.08f, 0.15f, 0.27f};
    ColorLinear GroundBounceColor{0.06f, 0.09f, 0.08f};
    float SunLightIntensity = 3.5f;
    float HemiIntensity = 1.0f;
};

/// 96^3 RGBA8 periodic Perlin-Worley macro shape + multi-octave Worley noise (cached).
const std::vector<uint8_t>& GetTailfinShapeNoise3D();

/// 64^3 RGBA8 curl-warped detail erosion + divergence-free curl vector field (cached).
const std::vector<uint8_t>& GetTailfinDetailNoise3D();

/// 256^2 RGBA8 domain-warped synoptic weather map (coverage, tower, topHeight, fineMod; cached).
const std::vector<uint8_t>& GetTailfinWeatherMap2D();

/// 64^2 RGBA8 4-channel periodic void-and-cluster blue-noise rank tile (cached).
const std::vector<uint8_t>& GetTailfinBlueNoise2D();

/// Balanced 8-sample subpixel offset sequence divided by 16.
void GetTailfinCloudSubpixel(uint32_t frameIndex, float& outX, float& outY);

/// Computes Tailfin's linear-RGB sky & cloud ambient palette from solar elevation,
/// camera altitude, overcast mix, and storm darkening.
void UpdateTailfinSkyPalette(TailfinSkyPalette& out,
                             float sunElevationDeg,
                             float altitudeMeters,
                             float overcastMix,
                             float stormDarkening,
                             float sunIntensityScale = 1.0f,
                             float hemiIntensityScale = 1.0f);

/// Computes snapped world-space-weather cascade centers shared between params upload
/// and cascade volume bake dirty-tracking.
inline void ComputeTailfinCascadeCenters(float64 camWorldX,
                                         float64 camWorldZ,
                                         float animTimeSeconds,
                                         float effectiveWindSpeed,
                                         float& outNearCenterX,
                                         float& outNearCenterZ,
                                         float& outFarCenterX,
                                         float& outFarCenterZ)
{
    const float64 windX = static_cast<float64>(animTimeSeconds) * static_cast<float64>(effectiveWindSpeed) * 80.0;
    const float64 windZ = static_cast<float64>(animTimeSeconds) * static_cast<float64>(effectiveWindSpeed) * -56.0;
    constexpr float64 kNearSnap = static_cast<float64>(kTailfinNearCascadeSpacing) * 16.0;
    constexpr float64 kFarSnap = static_cast<float64>(kTailfinFarCascadeSpacing) * 16.0;
    const float64 wx = camWorldX + windX;
    const float64 wz = camWorldZ + windZ;
    outNearCenterX = static_cast<float>(std::round(wx / kNearSnap) * kNearSnap);
    outNearCenterZ = static_cast<float>(std::round(wz / kNearSnap) * kNearSnap);
    outFarCenterX = static_cast<float>(std::round(wx / kFarSnap) * kFarSnap);
    outFarCenterZ = static_cast<float>(std::round(wz / kFarSnap) * kFarSnap);
}

} // namespace GameEngine::Engine::Renderer
