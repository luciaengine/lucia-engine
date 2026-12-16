#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Engine::Renderer
{

struct alignas(16) VirtualShadowMarkProjectionGPU
{
    // Transform camera clip coordinates into this sun clip level, spot cone,
    // or point cube face. The CPU folds the inverse camera VP into this matrix.
    Mathematics::Matrix4x4 ViewClipToLightClip;
    uint32_t FirstPage;
    uint32_t PagesPerAxis;
    uint32_t LastMip;
    float FilterRadiusUV;
    // Component bounds for a world-space normal offset in light clip space.
    Mathematics::Vector4 NormalBiasClipBounds;
};
static_assert(sizeof(VirtualShadowMarkProjectionGPU) == 96);
static_assert(offsetof(VirtualShadowMarkProjectionGPU, FirstPage) == 64);
static_assert(offsetof(VirtualShadowMarkProjectionGPU, NormalBiasClipBounds) == 80);

struct alignas(16) VirtualShadowMarkParamsGPU
{
    uint32_t Width;
    uint32_t Height;
    uint32_t ProjectionCount;
    uint32_t RequestWordCount;
    uint32_t ViewportX;
    uint32_t ViewportY;
    uint32_t DirectionalProjectionCount;
    float DirectionalMaxDistance;
    // Last row of inverse camera VP: homogeneous world W at a depth sample.
    Mathematics::Vector4 CameraInverseW;
    // View-depth row folded with inverse camera VP for directional distance cutoff.
    Mathematics::Vector4 DirectionalDepthClip;
    // Per-directional-level screen-resolution distance caps in view meters (<= 0 means uncapped).
    Mathematics::Vector4 DirectionalLevelMaxDistance{};
};
static_assert(sizeof(VirtualShadowMarkParamsGPU) == 80);
static_assert(offsetof(VirtualShadowMarkParamsGPU, CameraInverseW) == 32);
static_assert(offsetof(VirtualShadowMarkParamsGPU, DirectionalDepthClip) == 48);
static_assert(offsetof(VirtualShadowMarkParamsGPU, DirectionalLevelMaxDistance) == 64);

inline constexpr float kVirtualShadowFineLevelOversample = 1.5f;

/// Returns the linear view distance cutoff (in meters) for a fine directional clip level
/// whose next coarser sibling provides `nextLevelWorldPerTexel` meters per shadow texel,
/// or 0 when the view is orthographic / inputs are invalid (uncapped).
inline float ComputeVirtualShadowDirectionalLevelMaxDistance(float nextLevelWorldPerTexel, float proj00,
                                                             float proj11, float proj33,
                                                             uint32_t viewportWidth, uint32_t viewportHeight,
                                                             float globalMaxDistance)
{
    if (!(nextLevelWorldPerTexel > 0.0f) || viewportWidth == 0u || viewportHeight == 0u ||
        std::abs(proj33) > 0.5f || !(std::abs(proj00) > 1e-6f) || !(std::abs(proj11) > 1e-6f))
        return 0.0f;
    const float pixelSlope = std::min(
        2.0f / (std::abs(proj00) * static_cast<float>(viewportWidth)),
        2.0f / (std::abs(proj11) * static_cast<float>(viewportHeight)));
    const float distance = kVirtualShadowFineLevelOversample * nextLevelWorldPerTexel / pixelSlope;
    if (!std::isfinite(distance) || distance <= 0.0f)
        return 0.0f;
    return globalMaxDistance > 0.0f ? std::min(distance, globalMaxDistance) : distance;
}

inline constexpr uint32_t kVirtualShadowMarkMaxPagesPerAxis = 128u;
inline constexpr uint32_t kVirtualShadowMarkMaxProjectionPages =
    (4u * kVirtualShadowMarkMaxPagesPerAxis * kVirtualShadowMarkMaxPagesPerAxis - 1u) / 3u;
inline constexpr uint32_t kVirtualShadowMarkMaxProjectionWords =
    (kVirtualShadowMarkMaxProjectionPages + 62u) / 32u;

inline uint32_t VirtualShadowProjectionPageCount(uint32_t pagesPerAxis, uint32_t lastMip)
{
    uint32_t offset = 0u;
    for (uint32_t level = 0u; level <= lastMip; ++level)
    {
        const uint32_t side = pagesPerAxis >> level;
        offset += side * side;
    }
    return offset;
}

/// Returns the Z workgroup count for virtual_shadow_mark.comp: collapses multiple directional
/// projections into workgroup slice 0 when their packed request words fit in shared memory.
inline uint32_t ComputeVirtualShadowMarkDispatchZ(std::span<const VirtualShadowMarkProjectionGPU> projections,
                                                  uint32_t directionalCount, uint32_t requestWordCount)
{
    const uint32_t projectionCount = static_cast<uint32_t>(projections.size());
    if (directionalCount <= 1u || directionalCount > projectionCount)
        return projectionCount;

    const uint32_t endWord = std::min(requestWordCount, 1u << 27u);
    const uint32_t dirFirstWord = projections[0].FirstPage >> 5u;
    if (dirFirstWord >= endWord)
        return projectionCount;

    uint32_t dirMaxEndWord = dirFirstWord;
    for (uint32_t i = 0u; i < directionalCount; ++i)
    {
        const auto& p = projections[i];
        if (p.PagesPerAxis == 0u || p.PagesPerAxis > kVirtualShadowMarkMaxPagesPerAxis ||
            (p.PagesPerAxis & (p.PagesPerAxis - 1u)) != 0u)
            return projectionCount;
        if (p.LastMip > static_cast<uint32_t>(std::countr_zero(p.PagesPerAxis)) ||
            !(p.FilterRadiusUV >= 0.0f && p.FilterRadiusUV <= 0.25f))
            return projectionCount;

        const uint32_t firstWord = p.FirstPage >> 5u;
        if (firstWord < dirFirstWord || firstWord >= endWord)
            return projectionCount;
        const uint32_t pageCount = VirtualShadowProjectionPageCount(p.PagesPerAxis, p.LastMip);
        const uint32_t projEndWord = std::min(firstWord + ((pageCount + (p.FirstPage & 31u) + 31u) >> 5u), endWord);
        dirMaxEndWord = std::max(dirMaxEndWord, projEndWord);
    }

    if (dirMaxEndWord <= dirFirstWord || dirMaxEndWord - dirFirstWord > kVirtualShadowMarkMaxProjectionWords)
        return projectionCount;

    return 1u + (projectionCount - directionalCount);
}

} // namespace GameEngine::Engine::Renderer
