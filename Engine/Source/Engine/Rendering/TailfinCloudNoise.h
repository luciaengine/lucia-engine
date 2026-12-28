#pragma once

// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "JobSystem/TaskHandle.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <vector>

#include <glm/common.hpp>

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

inline constexpr uint32_t kTailfinDiffuseDownsample = 4u;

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

/// Shared by editor views. Polling never waits for the procedural maps.
class TailfinCloudNoisePreparation
{
  public:
    bool IsReadyOrRequest(JobSystem::WorkStealingThreadPool& pool);

  private:
    std::mutex m_Mutex;
    JobSystem::TaskHandle m_Build;
};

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

struct TailfinCloudAdvection
{
    float64 WindMetersX = 0.0;
    float64 WindMetersZ = 0.0;
    float NearCenterRelX = 0.0f;
    float NearCenterRelZ = 0.0f;
    float FarCenterRelX = 0.0f;
    float FarCenterRelZ = 0.0f;
};

/// Resolves horizontal cloud drift direction (meters per second at effectiveWindSpeed == 1)
/// coupled to the shared world wind vector, falling back to the default diagonal drift.
inline void ResolveTailfinCloudDriftDirection(bool hasWorldWind,
                                              float worldWindX,
                                              float worldWindZ,
                                              float64& outDriftDirX,
                                              float64& outDriftDirZ)
{
    outDriftDirX = 80.0;
    outDriftDirZ = -56.0;
    if (!hasWorldWind)
        return;
    const float speed = std::hypot(worldWindX, worldWindZ);
    if (speed > 1e-4f)
    {
        const float advectScale = 48.0f + std::min(speed, 25.0f) * 2.2f;
        outDriftDirX = -static_cast<float64>(worldWindX / speed) * static_cast<float64>(advectScale);
        outDriftDirZ = -static_cast<float64>(worldWindZ / speed) * static_cast<float64>(advectScale);
    }
}

/// Snaps world-space-weather cascade centers so overlapping frames keep identical texel centers.
inline void SnapTailfinCascadeCenters(float64 camWeatherX,
                                      float64 camWeatherZ,
                                      float& outNearCenterRelX,
                                      float& outNearCenterRelZ,
                                      float& outFarCenterRelX,
                                      float& outFarCenterRelZ)
{
    constexpr float64 kNearSnap = static_cast<float64>(kTailfinNearCascadeSpacing) * 16.0;
    constexpr float64 kFarSnap = static_cast<float64>(kTailfinFarCascadeSpacing) * 16.0;
    outNearCenterRelX = static_cast<float>(std::round(camWeatherX / kNearSnap) * kNearSnap);
    outNearCenterRelZ = static_cast<float>(std::round(camWeatherZ / kNearSnap) * kNearSnap);
    outFarCenterRelX = static_cast<float>(std::round(camWeatherX / kFarSnap) * kFarSnap);
    outFarCenterRelZ = static_cast<float>(std::round(camWeatherZ / kFarSnap) * kFarSnap);
}

/// Computes horizontal wind advection and snapped world-space-weather cascade centers shared
/// between params upload and cascade volume bake dirty-tracking.
inline TailfinCloudAdvection ComputeTailfinCloudAdvection(float64 camWorldX,
                                                          float64 camWorldZ,
                                                          float animTimeSeconds,
                                                          float effectiveWindSpeed,
                                                          bool hasWorldWind,
                                                          float worldWindX,
                                                          float worldWindZ)
{
    float64 driftDirX = 0.0;
    float64 driftDirZ = 0.0;
    ResolveTailfinCloudDriftDirection(hasWorldWind, worldWindX, worldWindZ, driftDirX, driftDirZ);

    TailfinCloudAdvection out{};
    out.WindMetersX = static_cast<float64>(animTimeSeconds) * static_cast<float64>(effectiveWindSpeed) * driftDirX;
    out.WindMetersZ = static_cast<float64>(animTimeSeconds) * static_cast<float64>(effectiveWindSpeed) * driftDirZ;

    SnapTailfinCascadeCenters(camWorldX + out.WindMetersX, camWorldZ + out.WindMetersZ,
                              out.NearCenterRelX, out.NearCenterRelZ,
                              out.FarCenterRelX, out.FarCenterRelZ);
    return out;
}

/// Toroidal reusable cascade window matching Tailfin PR #25 (`cloud-window.ts`).
/// Keeps interior field and light voxels valid across snap steps, shrinking the
/// reusable light box along the solar direction so shadow-casting border voxels rebake.
struct TailfinCloudWindow
{
    uint32_t Side = kTailfinNearCascadeSide;
    float Spacing = kTailfinNearCascadeSpacing;
    bool Ready = false;
    float CenterX = 0.0f;
    float CenterZ = 0.0f;
    float OriginX = 0.0f;
    float OriginZ = 0.0f;
    float WrapX = 0.0f;
    float WrapZ = 0.0f;
    float KeepField[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float KeepLight[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    static void ComputeOriginAndWrap(float centerX,
                                     float centerZ,
                                     float span,
                                     float& outOriginX,
                                     float& outOriginZ,
                                     float& outWrapX,
                                     float& outWrapZ)
    {
        const float remX = std::fmod(centerX, span);
        const float remZ = std::fmod(centerZ, span);
        outOriginX = centerX - remX;
        outOriginZ = centerZ - remZ;
        outWrapX = remX / span;
        outWrapZ = remZ / span;
    }

    bool Move(float x,
              float z,
              bool resetField,
              bool resetLight,
              float lightDirX,
              float lightDirY,
              float lightDirZ,
              float depth)
    {
        const float span = static_cast<float>(Side) * Spacing;
        const float snap = Spacing * 16.0f;
        const float cx = std::round(x / snap) * snap;
        const float cz = std::round(z / snap) * snap;
        const float dx = (cx - CenterX) / span;
        const float dz = (cz - CenterZ) / span;
        const bool field = resetField || !Ready || dx != 0.0f || dz != 0.0f;
        if (field)
        {
            CenterX = cx;
            CenterZ = cz;
            ComputeOriginAndWrap(cx, cz, span, OriginX, OriginZ, WrapX, WrapZ);
        }
        if (!Ready || resetField || std::abs(dx) >= 1.0f || std::abs(dz) >= 1.0f)
        {
            KeepField[0] = 0.0f;
            KeepField[1] = 0.0f;
            KeepField[2] = 0.0f;
            KeepField[3] = 0.0f;
        }
        else
        {
            KeepField[0] = std::max(0.0f, -dx);
            KeepField[1] = std::max(0.0f, -dz);
            KeepField[2] = std::min(1.0f, 1.0f - dx);
            KeepField[3] = std::min(1.0f, 1.0f - dz);
        }

        if (resetLight || !Ready || resetField || std::abs(dx) >= 1.0f || std::abs(dz) >= 1.0f)
        {
            KeepLight[0] = 0.0f;
            KeepLight[1] = 0.0f;
            KeepLight[2] = 0.0f;
            KeepLight[3] = 0.0f;
        }
        else if (field)
        {
            const float guard = 0.03f + std::max(1.0f / static_cast<float>(Side), 720.0f / span);
            const float length = std::min(21000.0f, depth / std::max(0.001f, lightDirY)) / span;
            KeepLight[0] = KeepField[0];
            KeepLight[1] = KeepField[1];
            KeepLight[2] = KeepField[2];
            KeepLight[3] = KeepField[3];
            if (dx != 0.0f)
            {
                KeepLight[0] += guard + std::max(0.0f, -lightDirX * length);
                KeepLight[2] -= guard + std::max(0.0f, lightDirX * length);
            }
            if (dz != 0.0f)
            {
                KeepLight[1] += guard + std::max(0.0f, -lightDirZ * length);
                KeepLight[3] -= guard + std::max(0.0f, lightDirZ * length);
            }
        }
        Ready = true;
        return field;
    }
};

struct TailfinCloudMotion
{
    float Flow[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float Eddy[4] = {0.0f, 0.0f, 0.0f, 0.13f};
};

/// Wind-driven internal cloud shear, lift, roll/cell tilt, and detail eddy scroll
/// matching Tailfin PR #25 (`cloud-motion.ts`).
inline TailfinCloudMotion ComputeTailfinCloudMotion(float overcastMix,
                                                    float stormDarkening,
                                                    float windSpeedX,
                                                    float windSpeedZ,
                                                    double seconds)
{
    const double deck = glm::smoothstep(0.25, 0.9, static_cast<double>(overcastMix));
    const double convection = glm::smoothstep(0.22, 0.58, static_cast<double>(stormDarkening));
    const double shapeTime = seconds * 0.25;
    const double liftBase = 129.0 + 94.0 * convection;
    const double lift = liftBase + (24.0 - liftBase) * deck;
    const double shear = std::sin(shapeTime * 0.024) * (9.0 + deck * 2.5);

    TailfinCloudMotion out{};
    out.Flow[0] = static_cast<float>(shear * static_cast<double>(windSpeedX));
    out.Flow[1] = static_cast<float>(-lift * std::sin(shapeTime * 0.033));
    out.Flow[2] = static_cast<float>(shear * static_cast<double>(windSpeedZ));
    out.Flow[3] = static_cast<float>(lift * std::sin(shapeTime * 0.047) * 0.68);

    const double detailTime = seconds / 6.0;
    const double scroll = detailTime / 2970.0;
    const double riseBase = 3.9 + 3.6 * convection;
    const double rise = riseBase + (0.55 - riseBase) * deck;
    out.Eddy[0] = static_cast<float>(std::fmod(scroll * static_cast<double>(windSpeedX) * 0.127, 1.0));
    out.Eddy[1] = static_cast<float>(std::fmod(-scroll * rise, 1.0));
    out.Eddy[2] = static_cast<float>(std::fmod(scroll * static_cast<double>(windSpeedZ) * 0.068, 1.0));
    out.Eddy[3] = static_cast<float>(0.13 + std::sin(detailTime * 0.091) * (0.024 + convection * 0.017));
    return out;
}

} // namespace GameEngine::Engine::Renderer
