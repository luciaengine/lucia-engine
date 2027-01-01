#pragma once
// Adapted from RayEngine Couple.hlsl, CoupleGain.hlsli and GlassLimits.h
// (v0.1.14-alpha, c80ff154). Copyright 2026 Tyler Ray and RayEngine contributors.
// Apache-2.0, see Licenses/RayEngine.
// Pure CPU mirrors for RayDenoiser spatial light coupling and glass lamp firefly clamping.

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer::RayDenoiserCoupling
{

inline constexpr float kFloor = 0.0018f;
inline constexpr float kEven = 0.02f;
inline constexpr float kUsable = 0.02f;
inline constexpr int kWideRadius = 24;
inline constexpr float kMaxHalfGain = 65504.0f;

struct RgbGain
{
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

[[nodiscard]] constexpr uint32_t MirroredIndex(int i, uint32_t count)
{
    if (count == 0u)
        return 0u;
    const int last = static_cast<int>(count) - 1;
    const int m = (i < 0) ? -i : (i > last ? 2 * last - i : i);
    return static_cast<uint32_t>(std::clamp(m, 0, last));
}

[[nodiscard]] constexpr float CoupleGainRatio(float raw, float net, float coverage)
{
    const float even = kEven * coverage;
    const float denom = std::max(net + even, 1e-6f);
    return std::min((raw + even) / denom, kMaxHalfGain);
}

[[nodiscard]] inline RgbGain SampleCouplingGainBilinear(
    const RgbGain* cells, uint32_t cellsAcross, uint32_t cellsDown, uint32_t pixelX, uint32_t pixelY)
{
    if (!cells || cellsAcross == 0u || cellsDown == 0u)
        return {};
    const float cx = std::clamp((static_cast<float>(pixelX) + 0.5f) / 4.0f - 0.5f, 0.0f,
                                static_cast<float>(cellsAcross - 1u));
    const float cy = std::clamp((static_cast<float>(pixelY) + 0.5f) / 4.0f - 0.5f, 0.0f,
                                static_cast<float>(cellsDown - 1u));
    const uint32_t x0 = static_cast<uint32_t>(cx);
    const uint32_t y0 = static_cast<uint32_t>(cy);
    const uint32_t x1 = std::min(x0 + 1u, cellsAcross - 1u);
    const uint32_t y1 = std::min(y0 + 1u, cellsDown - 1u);
    const float fx = cx - static_cast<float>(x0);
    const float fy = cy - static_cast<float>(y0);
    const RgbGain& g00 = cells[size_t(y0) * cellsAcross + x0];
    const RgbGain& g10 = cells[size_t(y0) * cellsAcross + x1];
    const RgbGain& g01 = cells[size_t(y1) * cellsAcross + x0];
    const RgbGain& g11 = cells[size_t(y1) * cellsAcross + x1];
    auto interp = [fx, fy](float a, float b, float c, float d) {
        return Math::Lerp(Math::Lerp(a, b, fx), Math::Lerp(c, d, fx), fy);
    };
    return {
        interp(g00.r, g10.r, g01.r, g11.r),
        interp(g00.g, g10.g, g01.g, g11.g),
        interp(g00.b, g10.b, g01.b, g11.b),
    };
}

[[nodiscard]] constexpr float LampInGlassScale(float luminance, float limit)
{
    return (limit > 0.0f && luminance > limit) ? (limit / luminance) : 1.0f;
}

} // namespace GameEngine::Engine::Renderer::RayDenoiserCoupling
