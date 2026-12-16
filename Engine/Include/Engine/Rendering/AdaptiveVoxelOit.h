#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Configuration for Adaptive Voxel-Based Order-Independent Transparency (AVBOIT).
struct AvboitSettings
{
    bool Enabled = true;
    /// Per-pixel adaptive depth slab count allocated along [minZ, maxZ].
    uint32_t SlabCount = 8u;
    /// Alpha cutoff below which transparent fragments are discarded.
    float MinOpacity = 1e-4f;
};

/// Transparent fragment record consumed by AVBOIT bounds + accumulate passes.
struct AvboitFragment
{
    uint32_t PixelX = 0u;
    uint32_t PixelY = 0u;
    float LinearDepth = 1.0f;
    float Alpha = 0.0f;
    float ColorR = 0.0f;
    float ColorG = 0.0f;
    float ColorB = 0.0f;
    float Pad0 = 0.0f;
};
static_assert(sizeof(AvboitFragment) == 32u, "must match avboit_common.glsl AvboitFragment");

/// Per-pixel atomic min/max linear depth bounds (stored via ~bits for atomicMax min-tracking).
struct AvboitPixelBounds
{
    uint32_t InvMinDepthBits = 0u;
    uint32_t MaxDepthBits = 0u;
    uint32_t FragmentCount = 0u;
    uint32_t Pad0 = 0u;
};
static_assert(sizeof(AvboitPixelBounds) == 16u, "must match avboit_common.glsl AvboitPixelBounds");

/// Fixed-point quantized voxel accumulation cell per (pixel, slab).
struct AvboitVoxel
{
    uint32_t PremulR = 0u;
    uint32_t PremulG = 0u;
    uint32_t PremulB = 0u;
    uint32_t OpticalDepth = 0u;
    uint32_t SumAlpha = 0u;
};
static_assert(sizeof(AvboitVoxel) == 20u, "must match avboit_common.glsl AvboitVoxel");

/// Exact sorted front-to-back Porter-Duff reference over @p opaqueRgb for validation.
inline Mathematics::Vector3 AvboitCompositeReference(
    const Mathematics::Vector3& opaqueRgb,
    float opaqueLinearDepth,
    std::span<const AvboitFragment> fragments,
    float minOpacity = 1e-4f)
{
    std::vector<AvboitFragment> visible;
    visible.reserve(fragments.size());
    for (const AvboitFragment& f : fragments)
    {
        if (f.LinearDepth > 0.0f && f.LinearDepth < opaqueLinearDepth && f.Alpha > minOpacity)
            visible.push_back(f);
    }

    std::sort(visible.begin(), visible.end(),
              [](const AvboitFragment& a, const AvboitFragment& b)
              { return a.LinearDepth < b.LinearDepth; });

    Mathematics::Vector3 accum(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;
    for (const AvboitFragment& f : visible)
    {
        const float a = Math::Clamp01(f.Alpha);
        accum[0] += transmittance * f.ColorR * a;
        accum[1] += transmittance * f.ColorG * a;
        accum[2] += transmittance * f.ColorB * a;
        transmittance *= (1.0f - a);
    }

    return Mathematics::Vector3(
        accum[0] + transmittance * opaqueRgb[0],
        accum[1] + transmittance * opaqueRgb[1],
        accum[2] + transmittance * opaqueRgb[2]);
}

} // namespace GameEngine::Engine::Renderer
