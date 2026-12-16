#pragma once

// Provenance: Adapted from Sierra Water (https://patch.gg/rehan/sierra-water,
// commit f154e614c21097bb628c3a3f6ab4616e44db8ed8) under the MIT License
// (Copyright (c) 2026 Rehan and Sierra Water contributors).

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace GameEngine::Ocean
{

// Generates a tileable RGBA8 surface atlas matching Sierra Water's surfaceAtlas():
//   R, G: periodic multi-octave wave slopes encoded around 0.5
//   B:    periodic multi-octave wave intensity/height
//   A:    periodic Worley F2-F1 bubble cell edge distance
std::vector<uint8_t> GenerateLakeSurfaceAtlas(uint32_t size = 256u);

// 3-band spectral clear-lake Beer-Lambert transmission:
//   tau = absorption * (pathMeters + downPathMeters) + beamLoss * pathMeters + diffuseLoss * verticalDropMeters
//   T = exp(-tau / clarity)
inline Mathematics::Vector3 EvaluateLakeTransmission(float pathMeters,
                                                   float downPathMeters,
                                                   float verticalDropMeters,
                                                   float clarity,
                                                   const Mathematics::Vector3& absorption)
{
    constexpr float kBeamLoss = 0.22f;
    constexpr float kDiffuseLoss = 0.03f;
    const float safeClarity = std::max(0.05f, clarity);
    const float p = std::max(0.0f, pathMeters);
    const float d = std::max(0.0f, downPathMeters);
    const float drop = std::max(0.0f, verticalDropMeters);

    const float tauX = std::max(0.0f, absorption.x) * (p + d) + kBeamLoss * p + kDiffuseLoss * drop;
    const float tauY = std::max(0.0f, absorption.y) * (p + d) + kBeamLoss * p + kDiffuseLoss * drop;
    const float tauZ = std::max(0.0f, absorption.z) * (p + d) + kBeamLoss * p + kDiffuseLoss * drop;
    return {
        std::exp(-tauX / safeClarity),
        std::exp(-tauY / safeClarity),
        std::exp(-tauZ / safeClarity),
    };
}

// Physical air-water dielectric Fresnel (n = 1.333) with optional polarizing filter
// attenuation and Sierra Water's shallow shore transparency fade.
inline float EvaluateLakeFresnel(float ndotv, bool polarizingFilter, float pathMeters, float s2 = 0.15f)
{
    constexpr float kN = 1.333f;
    constexpr float kEta2 = 0.56278f; // (1 / 1.333)^2
    const float v = Math::Clamp01(ndotv);
    const float t = std::sqrt((1.0f - kEta2) + kEta2 * v * v);
    const float rs = (v - kN * t) / std::max(1e-5f, v + kN * t);
    const float rp = (t - kN * v) / std::max(1e-5f, t + kN * v);
    float f = 0.5f * (rs * rs + rp * rp);
    if (polarizingFilter)
    {
        const float pol = rp * rp + (rs * rs - rp * rp) * Math::Clamp01(s2);
        f = f + 0.94f * (pol - f);
    }
    const float shoreFade = 0.43f + 0.57f * Math::SmoothStep(0.0f, 0.13f, pathMeters);
    return f * shoreFade;
}

// Regularized Euler pressure-balance whirlpool depression (negative meters below lake level).
inline float EvaluateLakeWhirlpoolDrop(float distMeters,
                                       float radiusMeters,
                                       float depthMeters,
                                       float strength)
{
    if (strength <= 0.0f || radiusMeters <= 1e-4f || depthMeters <= 0.0f)
        return 0.0f;
    const float r = std::max(0.0f, distMeters) / radiusMeters;
    if (r >= 20.0f)
        return 0.0f;
    const float d2 = r * r;
    const float v = d2 / 2.43f;
    const float profile = 0.67f / (1.0f + d2 / 12.25f) + 0.33f / (1.0f + v * v * v);
    const float rim = 1.0f - Math::SmoothStep(11.0f, 20.0f, r);
    return -rim * profile * depthMeters * std::clamp(strength, 0.0f, 2.0f);
}

// Evaluates Sierra Water's 4 incommensurate fetch-limited directional gravity swell modes
// rotated by windBearingRad and attenuated smoothly at shorelines (`shoreFade` in [0, 1]).
inline float EvaluateLakeSwellHeight(float localX,
                                     float localZ,
                                     float timeSeconds,
                                     float windBearingRad,
                                     float windForce,
                                     float swellAmplitude,
                                     float shoreFade)
{
    struct Mode
    {
        float kx;
        float kz;
        float amp;
        float phase;
    };
    // Gravity dispersion omega = sqrt(9.81 * k).
    constexpr std::array<Mode, 4> kModes{{
        {0.96f, -0.36f, 0.01904f, 0.35f},
        {1.15f, -0.09f, 0.01680f, 2.48f},
        {0.81f,  0.31f, 0.02240f, 3.11f},
        {1.27f,  0.55f, 0.01344f, 5.80f},
    }};
    const float c = std::cos(windBearingRad);
    const float s = std::sin(windBearingRad);
    const float rx = c * localX + s * localZ;
    const float rz = -s * localX + c * localZ;

    float h = 0.0f;
    for (const Mode& m : kModes)
    {
        const float k = std::hypot(m.kx, m.kz);
        const float omega = std::sqrt(9.81f * k);
        const float a = m.kx * rx + m.kz * rz + m.phase - omega * timeSeconds;
        h += m.amp * std::cos(a);
    }
    return h * std::max(0.0f, windForce) * std::max(0.0f, swellAmplitude) * Math::Clamp01(shoreFade);
}

inline constexpr uint32_t kMaxLakeSplinePolygonPoints = 32u;

struct LakeSurfaceSample
{
    bool Valid = false;
    float Height = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 VelocityWS{0.0f, 0.0f, 0.0f};
    float DistanceToShore = 0.0f;
    uint64_t LakeEntityBits = 0u;
};

// Signed 2D distance to a closed polygon in XZ (negative inside, positive outside).
inline float EvaluatePolygonSignedDistance2D(float px, float pz, std::span<const Mathematics::Vector2> poly)
{
    const size_t n = poly.size();
    if (n < 3u)
        return std::numeric_limits<float>::max();

    float minDistSq = std::numeric_limits<float>::max();
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++)
    {
        const float ax = poly[j].x;
        const float az = poly[j].y;
        const float bx = poly[i].x;
        const float bz = poly[i].y;

        const float ex = bx - ax;
        const float ez = bz - az;
        const float wx = px - ax;
        const float wz = pz - az;
        const float denom = ex * ex + ez * ez;
        const float t = (denom > 1e-10f) ? Math::Clamp01((wx * ex + wz * ez) / denom) : 0.0f;
        const float dx = wx - ex * t;
        const float dz = wz - ez * t;
        minDistSq = std::min(minDistSq, dx * dx + dz * dz);

        const bool crosses = ((az > pz) != (bz > pz));
        if (crosses)
        {
            const float xIntersect = ax + (pz - az) * ex / (bz - az);
            if (px < xIntersect)
                inside = !inside;
        }
    }
    const float dist = std::sqrt(minDistSq);
    return inside ? -dist : dist;
}

// Analytical tangential swirl + inward pull velocity (m/s) in lake-local XZ around a whirlpool core.
inline Mathematics::Vector2 EvaluateLakeWhirlpoolVelocityXZ(float dx,
                                                             float dz,
                                                             float radiusMeters,
                                                             float strength)
{
    if (strength <= 0.0f || radiusMeters <= 1e-4f)
        return {0.0f, 0.0f};
    const float dist = std::hypot(dx, dz);
    const float r = dist / radiusMeters;
    if (r >= 20.0f || dist <= 1e-4f)
        return {0.0f, 0.0f};

    const float rim = 1.0f - Math::SmoothStep(11.0f, 20.0f, r);
    const float coreTaper = Math::SmoothStep(0.08f, 0.75f, r);
    const float falloff = rim * coreTaper / (1.0f + 0.35f * r * r);
    const float invDist = 1.0f / dist;
    const float rx = dx * invDist;
    const float rz = dz * invDist;
    // Right-handed clockwise/counter-clockwise tangent matching theta + log(r) - omega*t spiral.
    const float tx = -rz;
    const float tz = rx;
    const float clampedStrength = std::clamp(strength, 0.0f, 2.0f);
    const float swirlSpeed = 2.4f * clampedStrength * falloff;
    const float radialPull = 0.65f * clampedStrength * falloff;
    return {tx * swirlSpeed - rx * radialPull, tz * swirlSpeed - rz * radialPull};
}

} // namespace GameEngine::Ocean
