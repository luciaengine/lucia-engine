#include "Engine/Rendering/HeightMaxSlabBuilder.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{
namespace
{

HeightMaxSlabData MakeConservativeFallback()
{
    HeightMaxSlabData out{};
    out.fill(255u);
    return out;
}

HeightMaxSlabData DilateToroidal3x3(const HeightMaxSlabData& raw)
{
    constexpr size_t kDim = kHeightMaxSlabDimension;
    constexpr size_t kLast = kDim - 1;
    HeightMaxSlabData dilated{};
    for (size_t y = 0; y < kDim; ++y)
    {
        const size_t above = (y == 0 ? kLast : y - 1) * kDim;
        const size_t row = y * kDim;
        const size_t below = (y == kLast ? 0 : y + 1) * kDim;
        std::array<uint8_t, kDim> columns;
        for (size_t x = 0; x < kDim; ++x)
            columns[x] = std::max(raw[row + x], std::max(raw[above + x], raw[below + x]));

        // Wrap the two edge columns explicitly so vector loads in the interior stay within one row.
        dilated[row] = std::max(columns[kLast], std::max(columns[0], columns[1]));
        for (size_t x = 1; x < kLast; ++x)
            dilated[row + x] = std::max(columns[x - 1], std::max(columns[x], columns[x + 1]));
        dilated[row + kLast] = std::max(columns[kLast - 1], std::max(columns[kLast], columns[0]));
    }
    return dilated;
}

void AccumulateRectMax(HeightMaxSlabData& slab, uint32_t x0, uint32_t x1, uint32_t y0, uint32_t y1,
                       uint32_t width, uint32_t height, uint8_t value)
{
    constexpr uint64_t kDim = static_cast<uint64_t>(kHeightMaxSlabDimension);
    const uint64_t w = static_cast<uint64_t>(width);
    const uint64_t h = static_cast<uint64_t>(height);

    const uint32_t cx0 = static_cast<uint32_t>(std::min<uint64_t>((static_cast<uint64_t>(x0) * kDim) / w, kDim - 1u));
    const uint32_t cx1 = static_cast<uint32_t>(
        std::min<uint64_t>((static_cast<uint64_t>(x1) * kDim - 1u) / w, kDim - 1u));
    const uint32_t cy0 = static_cast<uint32_t>(std::min<uint64_t>((static_cast<uint64_t>(y0) * kDim) / h, kDim - 1u));
    const uint32_t cy1 = static_cast<uint32_t>(
        std::min<uint64_t>((static_cast<uint64_t>(y1) * kDim - 1u) / h, kDim - 1u));

    for (uint32_t cy = cy0; cy <= cy1; ++cy)
    {
        const size_t rowOffset = static_cast<size_t>(cy) * kHeightMaxSlabDimension;
        for (uint32_t cx = cx0; cx <= cx1; ++cx)
        {
            uint8_t& cell = slab[rowOffset + static_cast<size_t>(cx)];
            if (value > cell)
                cell = value;
        }
    }
}

uint8_t ComputeBc4BlockMax(const uint8_t* block)
{
    const uint8_t e0 = block[0];
    const uint8_t e1 = block[1];
    if (e0 > e1)
        return e0;

    // In 6-value mode (e0 <= e1), index 7 encodes the literal maximum 255.
    uint64_t indices = 0u;
    for (int i = 0; i < 6; ++i)
        indices |= static_cast<uint64_t>(block[2 + i]) << (i * 8);
    for (int texel = 0; texel < 16; ++texel)
    {
        if ((indices & 0x7u) == 0x7u)
            return 255u;
        indices >>= 3u;
    }
    return e1;
}

} // namespace

HeightMaxSlabData BuildHeightMaxSlabFromRgba8(const uint8_t* rgba, uint32_t width, uint32_t height,
                                              uint32_t strideBytes)
{
    if (!rgba || width == 0u || height == 0u)
        return MakeConservativeFallback();
    const uint64_t rowStride =
        strideBytes == 0u ? static_cast<uint64_t>(width) * 4u : static_cast<uint64_t>(strideBytes);
    if (rowStride < static_cast<uint64_t>(width) * 4u)
        return MakeConservativeFallback();

    HeightMaxSlabData raw{};
    for (uint32_t y = 0u; y < height; ++y)
    {
        const uint8_t* row = rgba + static_cast<size_t>(y) * static_cast<size_t>(rowStride);
        for (uint32_t x = 0u; x < width; ++x)
            AccumulateRectMax(raw, x, x + 1u, y, y + 1u, width, height, row[static_cast<size_t>(x) * 4u]);
    }
    return DilateToroidal3x3(raw);
}

HeightMaxSlabData BuildHeightMaxSlabFromRgba32f(const float* rgba, uint32_t width, uint32_t height)
{
    if (!rgba || width == 0u || height == 0u)
        return MakeConservativeFallback();

    HeightMaxSlabData raw{};
    for (uint32_t y = 0u; y < height; ++y)
    {
        const float* row = rgba + static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
        for (uint32_t x = 0u; x < width; ++x)
        {
            const float sample = row[static_cast<size_t>(x) * 4u];
            const float clamped = std::isfinite(sample) ? Math::Clamp01(sample) : 1.0f;
            const uint8_t quantized = static_cast<uint8_t>(std::clamp(std::ceil(clamped * 255.0f), 0.0f, 255.0f));
            AccumulateRectMax(raw, x, x + 1u, y, y + 1u, width, height, quantized);
        }
    }
    return DilateToroidal3x3(raw);
}

HeightMaxSlabData BuildHeightMaxSlabFromBc4(const uint8_t* bc4Blocks, size_t byteCount,
                                            uint32_t width, uint32_t height)
{
    if (!bc4Blocks || width == 0u || height == 0u)
        return MakeConservativeFallback();

    const uint32_t blocksX = (width + 3u) / 4u;
    const uint32_t blocksY = (height + 3u) / 4u;
    const uint64_t requiredBytes = static_cast<uint64_t>(blocksX) * static_cast<uint64_t>(blocksY) * 8u;
    if (byteCount < requiredBytes)
        return MakeConservativeFallback();

    HeightMaxSlabData raw{};
    for (uint32_t by = 0u; by < blocksY; ++by)
    {
        const uint32_t y0 = by * 4u;
        const uint32_t y1 = std::min(y0 + 4u, height);
        for (uint32_t bx = 0u; bx < blocksX; ++bx)
        {
            const uint32_t x0 = bx * 4u;
            const uint32_t x1 = std::min(x0 + 4u, width);
            const size_t blockOffset =
                (static_cast<size_t>(by) * static_cast<size_t>(blocksX) + static_cast<size_t>(bx)) * 8u;
            const uint8_t blockMax = ComputeBc4BlockMax(bc4Blocks + blockOffset);
            AccumulateRectMax(raw, x0, x1, y0, y1, width, height, blockMax);
        }
    }
    return DilateToroidal3x3(raw);
}

} // namespace GameEngine::Engine::Renderer
