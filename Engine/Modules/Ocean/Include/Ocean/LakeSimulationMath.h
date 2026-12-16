#pragma once

// Provenance: Adapted from Sierra Water (https://patch.gg/rehan/sierra-water,
// commit f154e614c21097bb628c3a3f6ab4616e44db8ed8) under the MIT License
// (Copyright (c) 2026 Rehan and Sierra Water contributors).

#include "Mathematics/Vector3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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
    const float v = std::clamp(ndotv, 0.0f, 1.0f);
    const float t = std::sqrt((1.0f - kEta2) + kEta2 * v * v);
    const float rs = (v - kN * t) / std::max(1e-5f, v + kN * t);
    const float rp = (t - kN * v) / std::max(1e-5f, t + kN * v);
    float f = 0.5f * (rs * rs + rp * rp);
    if (polarizingFilter)
    {
        const float pol = rp * rp + (rs * rs - rp * rp) * std::clamp(s2, 0.0f, 1.0f);
        f = f + 0.94f * (pol - f);
    }
    const float edge = std::clamp(pathMeters / 0.13f, 0.0f, 1.0f);
    const float shoreFade = 0.43f + 0.57f * (edge * edge * (3.0f - 2.0f * edge));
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
    const float rimT = std::clamp((r - 11.0f) / 9.0f, 0.0f, 1.0f);
    const float rim = 1.0f - rimT * rimT * (3.0f - 2.0f * rimT);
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
    return h * std::max(0.0f, windForce) * std::max(0.0f, swellAmplitude) * std::clamp(shoreFade, 0.0f, 1.0f);
}

} // namespace GameEngine::Ocean
