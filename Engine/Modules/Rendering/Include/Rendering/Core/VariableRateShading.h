#pragma once

#include "Mathematics/Interpolation.h"
#include "Rendering/Core/Handle.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace GameEngine::Rendering
{

/// Per-draw or per-tile fragment shading rate (screen pixels per shaded fragment: WxH).
enum class ShadingRate : uint8_t
{
    Rate1x1 = 0,
    Rate1x2 = 1,
    Rate2x1 = 2,
    Rate2x2 = 3,
    Rate2x4 = 4,
    Rate4x2 = 5,
    Rate4x4 = 6,
};

/// Combiner operation between pipeline, primitive, and attachment shading rates.
enum class ShadingRateCombiner : uint8_t
{
    Keep = 0,
    Replace = 1,
    Min = 2,
    Max = 3,
    Mul = 4,
};

/// Encodes a ShadingRate into the Khronos fragment shading rate attachment texel format:
/// bits [3:2] = log2(width), bits [1:0] = log2(height).
constexpr uint8_t EncodeFragmentShadingRate(ShadingRate rate)
{
    switch (rate)
    {
    case ShadingRate::Rate1x1: return 0x0u;
    case ShadingRate::Rate1x2: return 0x1u;
    case ShadingRate::Rate2x1: return 0x4u;
    case ShadingRate::Rate2x2: return 0x5u;
    case ShadingRate::Rate2x4: return 0x6u;
    case ShadingRate::Rate4x2: return 0x9u;
    case ShadingRate::Rate4x4: return 0xAu;
    }
    return 0x0u;
}

/// Decodes a ShadingRate into pixel step sizes (width, height).
constexpr void DecodeFragmentShadingRate(ShadingRate rate, uint32_t& outWidth, uint32_t& outHeight)
{
    switch (rate)
    {
    case ShadingRate::Rate1x1: outWidth = 1u; outHeight = 1u; return;
    case ShadingRate::Rate1x2: outWidth = 1u; outHeight = 2u; return;
    case ShadingRate::Rate2x1: outWidth = 2u; outHeight = 1u; return;
    case ShadingRate::Rate2x2: outWidth = 2u; outHeight = 2u; return;
    case ShadingRate::Rate2x4: outWidth = 2u; outHeight = 4u; return;
    case ShadingRate::Rate4x2: outWidth = 4u; outHeight = 2u; return;
    case ShadingRate::Rate4x4: outWidth = 4u; outHeight = 4u; return;
    }
    outWidth = 1u;
    outHeight = 1u;
}

/// Variable rasterization rate map description (1D separable horizontal and vertical rates in (0, 1]).
struct RasterizationRateMapDesc
{
    uint32_t ScreenWidth = 0;
    uint32_t ScreenHeight = 0;
    std::vector<float> HorizontalRates;
    std::vector<float> VerticalRates;

    bool operator==(const RasterizationRateMapDesc&) const = default;

    /// Builds a radial foveated rate map that keeps 1.0 rate inside @p centerRadiusNormalized
    /// and tapers toward @p peripheryRate at the screen borders.
    static RasterizationRateMapDesc CreateFoveated(uint32_t screenWidth, uint32_t screenHeight, uint32_t tileSize,
                                                   float centerRadiusNormalized, float peripheryRate)
    {
        RasterizationRateMapDesc desc{};
        desc.ScreenWidth = screenWidth;
        desc.ScreenHeight = screenHeight;
        if (screenWidth == 0u || screenHeight == 0u)
            return desc;

        const uint32_t safeTile = std::max(1u, tileSize);
        const uint32_t cols = std::max(1u, (screenWidth + safeTile - 1u) / safeTile);
        const uint32_t rows = std::max(1u, (screenHeight + safeTile - 1u) / safeTile);
        const float radius = std::clamp(centerRadiusNormalized, 0.0f, 0.99f);
        const float edgeRate = std::clamp(peripheryRate, 0.25f, 1.0f);

        auto buildAxis = [radius, edgeRate](uint32_t count)
        {
            std::vector<float> rates(count, 1.0f);
            for (uint32_t i = 0; i < count; ++i)
            {
                const float normDist = std::abs(((static_cast<float>(i) + 0.5f) / static_cast<float>(count)) * 2.0f - 1.0f);
                if (normDist <= radius)
                {
                    rates[i] = 1.0f;
                }
                else
                {
                    const float t = Math::Clamp01((normDist - radius) / std::max(1e-4f, 1.0f - radius));
                    rates[i] = 1.0f + (edgeRate - 1.0f) * t;
                }
            }
            return rates;
        };

        desc.HorizontalRates = buildAxis(cols);
        desc.VerticalRates = buildAxis(rows);
        return desc;
    }

    /// Computes analytical separable screen-to-physical pixel coordinate lookup tables
    /// (`screenWidth` X samples at pixel centers + `screenHeight` Y samples at pixel centers).
    bool BuildScreenToPhysicalLut(std::vector<float>& outMapX, std::vector<float>& outMapY) const
    {
        if (ScreenWidth == 0u || ScreenHeight == 0u || HorizontalRates.empty() || VerticalRates.empty())
            return false;

        auto integrateAxis = [](uint32_t screenExtent, const std::vector<float>& rates, std::vector<float>& outMap)
        {
            const uint32_t count = static_cast<uint32_t>(rates.size());
            const float tileScreenSpan = static_cast<float>(screenExtent) / static_cast<float>(count);
            std::vector<float> prefix(static_cast<size_t>(count) + 1u, 0.0f);
            for (uint32_t i = 0; i < count; ++i)
                prefix[i + 1u] = prefix[i] + tileScreenSpan * std::clamp(rates[i], 0.1f, 1.0f);

            outMap.resize(screenExtent);
            for (uint32_t s = 0; s < screenExtent; ++s)
            {
                const float center = static_cast<float>(s) + 0.5f;
                const uint32_t tile = std::min(count - 1u, static_cast<uint32_t>(center / tileScreenSpan));
                const float localT = Math::Clamp01((center - static_cast<float>(tile) * tileScreenSpan) / tileScreenSpan);
                outMap[s] = prefix[tile] + localT * (prefix[tile + 1u] - prefix[tile]);
            }
        };

        integrateAxis(ScreenWidth, HorizontalRates, outMapX);
        integrateAxis(ScreenHeight, VerticalRates, outMapY);
        return true;
    }
};

/// Backend-owned variable rasterization rate map (MTLRasterizationRateMap on Metal).
class IRasterizationRateMap
{
  public:
    virtual ~IRasterizationRateMap() = default;

    virtual uint32_t ScreenWidth() const = 0;
    virtual uint32_t ScreenHeight() const = 0;
    virtual uint32_t PhysicalWidth() const = 0;
    virtual uint32_t PhysicalHeight() const = 0;
    virtual size_t ParameterDataSizeBytes() const = 0;
    virtual bool CopyParameterData(BufferHandle dstBuffer, size_t offsetBytes = 0) const = 0;
    virtual bool BuildScreenToPhysicalLut(std::vector<float>& outMapX, std::vector<float>& outMapY) const = 0;
};

} // namespace GameEngine::Rendering
