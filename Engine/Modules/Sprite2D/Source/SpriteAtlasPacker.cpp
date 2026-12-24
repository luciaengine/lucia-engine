#include "Sprite2D/SpriteAtlasPacker.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <utility>

namespace GameEngine::Sprite2D
{
namespace
{

struct RectI
{
    uint32_t X = 0;
    uint32_t Y = 0;
    uint32_t W = 0;
    uint32_t H = 0;
};

struct PreparedSprite
{
    size_t InputIndex = 0;
    uint32_t TrimLeft = 0;
    uint32_t TrimTop = 0;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t CellW = 0;
    uint32_t CellH = 0;
    bool HasPivot = false;
    float32 PivotX = 0.5f;
    float32 PivotY = 0.5f;
};

uint32_t NextPowerOfTwo(uint32_t value)
{
    if (value <= 1)
        return 1;
    uint32_t result = 1;
    while (result < value && result < (1u << 31))
        result <<= 1;
    return result;
}

bool ContainsRect(const RectI& outer, const RectI& inner)
{
    return inner.X >= outer.X && inner.Y >= outer.Y && inner.X + inner.W <= outer.X + outer.W &&
           inner.Y + inner.H <= outer.Y + outer.H;
}

bool IntersectsRect(const RectI& a, const RectI& b)
{
    return a.X < b.X + b.W && b.X < a.X + a.W && a.Y < b.Y + b.H && b.Y < a.Y + a.H;
}

void PruneContainedRects(std::vector<RectI>& freeRects)
{
    for (size_t i = 0; i < freeRects.size(); ++i)
    {
        for (size_t j = i + 1; j < freeRects.size();)
        {
            if (ContainsRect(freeRects[i], freeRects[j]))
            {
                freeRects.erase(freeRects.begin() + static_cast<ptrdiff_t>(j));
            }
            else if (ContainsRect(freeRects[j], freeRects[i]))
            {
                freeRects.erase(freeRects.begin() + static_cast<ptrdiff_t>(i));
                --i;
                break;
            }
            else
            {
                ++j;
            }
        }
    }
}

void SplitFreeRect(const RectI& freeRect, const RectI& used, std::vector<RectI>& out)
{
    if (!IntersectsRect(freeRect, used))
    {
        out.push_back(freeRect);
        return;
    }
    if (used.X > freeRect.X && used.X < freeRect.X + freeRect.W)
    {
        out.push_back({freeRect.X, freeRect.Y, used.X - freeRect.X, freeRect.H});
    }
    if (used.X + used.W < freeRect.X + freeRect.W)
    {
        const uint32_t right = used.X + used.W;
        out.push_back({right, freeRect.Y, freeRect.X + freeRect.W - right, freeRect.H});
    }
    if (used.Y > freeRect.Y && used.Y < freeRect.Y + freeRect.H)
    {
        out.push_back({freeRect.X, freeRect.Y, freeRect.W, used.Y - freeRect.Y});
    }
    if (used.Y + used.H < freeRect.Y + freeRect.H)
    {
        const uint32_t bottom = used.Y + used.H;
        out.push_back({freeRect.X, bottom, freeRect.W, freeRect.Y + freeRect.H - bottom});
    }
}

bool TryPackMaxRectsBssf(uint32_t atlasW, uint32_t atlasH, uint32_t padding, const std::vector<PreparedSprite>& sorted,
                         std::vector<RectI>& outPlacements)
{
    if (atlasW <= padding || atlasH <= padding)
        return false;

    std::vector<RectI> freeRects;
    freeRects.push_back({0, 0, atlasW - padding, atlasH - padding});
    std::vector<RectI> nextFree;
    outPlacements.assign(sorted.size(), RectI{});

    for (size_t i = 0; i < sorted.size(); ++i)
    {
        const uint32_t cw = sorted[i].CellW;
        const uint32_t ch = sorted[i].CellH;
        uint32_t bestShort = std::numeric_limits<uint32_t>::max();
        uint32_t bestLong = std::numeric_limits<uint32_t>::max();
        size_t bestIndex = freeRects.size();

        for (size_t f = 0; f < freeRects.size(); ++f)
        {
            const RectI& fr = freeRects[f];
            if (fr.W < cw || fr.H < ch)
                continue;
            const uint32_t remW = fr.W - cw;
            const uint32_t remH = fr.H - ch;
            const uint32_t shortSide = std::min(remW, remH);
            const uint32_t longSide = std::max(remW, remH);
            if (shortSide < bestShort || (shortSide == bestShort && longSide < bestLong))
            {
                bestShort = shortSide;
                bestLong = longSide;
                bestIndex = f;
            }
        }
        if (bestIndex == freeRects.size())
            return false;

        const RectI placed{freeRects[bestIndex].X, freeRects[bestIndex].Y, cw, ch};
        outPlacements[i] = placed;

        nextFree.clear();
        for (const RectI& fr : freeRects)
            SplitFreeRect(fr, placed, nextFree);
        PruneContainedRects(nextFree);
        freeRects.swap(nextFree);
    }
    return true;
}

void CopyPixel(const Image::Image8& src, uint32_t sx, uint32_t sy, Image::Image8& dst, uint32_t dx, uint32_t dy)
{
    const size_t sIdx = (static_cast<size_t>(sy) * static_cast<size_t>(src.Width) + static_cast<size_t>(sx)) * 4u;
    const size_t dIdx = (static_cast<size_t>(dy) * static_cast<size_t>(dst.Width) + static_cast<size_t>(dx)) * 4u;
    std::memcpy(&dst.Pixels[dIdx], &src.Pixels[sIdx], 4u);
}

void BlitWithExtrusion(const Image::Image8& src, uint32_t trimLeft, uint32_t trimTop, uint32_t w, uint32_t h,
                       Image::Image8& dst, uint32_t dstX, uint32_t dstY, uint32_t extrude)
{
    for (uint32_t y = 0; y < h; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
            CopyPixel(src, trimLeft + x, trimTop + y, dst, dstX + x, dstY + y);
    }
    for (uint32_t e = 1; e <= extrude; ++e)
    {
        // Top and bottom edges
        for (uint32_t x = 0; x < w; ++x)
        {
            CopyPixel(src, trimLeft + x, trimTop, dst, dstX + x, dstY - e);
            CopyPixel(src, trimLeft + x, trimTop + h - 1, dst, dstX + x, dstY + h - 1 + e);
        }
        // Left and right edges
        for (uint32_t y = 0; y < h; ++y)
        {
            CopyPixel(src, trimLeft, trimTop + y, dst, dstX - e, dstY + y);
            CopyPixel(src, trimLeft + w - 1, trimTop + y, dst, dstX + w - 1 + e, dstY + y);
        }
        // All four corners
        for (uint32_t ex = 1; ex <= extrude; ++ex)
        {
            CopyPixel(src, trimLeft, trimTop, dst, dstX - ex, dstY - e);
            CopyPixel(src, trimLeft + w - 1, trimTop, dst, dstX + w - 1 + ex, dstY - e);
            CopyPixel(src, trimLeft, trimTop + h - 1, dst, dstX - ex, dstY + h - 1 + e);
            CopyPixel(src, trimLeft + w - 1, trimTop + h - 1, dst, dstX + w - 1 + ex, dstY + h - 1 + e);
        }
    }
}

} // namespace

AtlasPackResult PackSpriteAtlas(std::span<const AtlasPackInput> inputs, const AtlasPackOptions& options)
{
    AtlasPackResult result;
    if (inputs.empty())
    {
        result.Error = "No input sprites provided to pack.";
        return result;
    }
    if (options.MaxWidth == 0 || options.MaxHeight == 0)
    {
        result.Error = "Atlas maximum dimensions must be non-zero.";
        return result;
    }

    std::vector<PreparedSprite> prepared;
    prepared.reserve(inputs.size());
    uint64_t totalCellArea = 0;
    uint32_t maxCellW = 0;
    uint32_t maxCellH = 0;

    for (size_t i = 0; i < inputs.size(); ++i)
    {
        const Image::Image8& img = inputs[i].Image;
        const size_t expected = static_cast<size_t>(img.Width) * static_cast<size_t>(img.Height) * 4u;
        if (!img.Valid || img.Channels != 4 || img.Width == 0 || img.Height == 0 || img.Pixels.size() < expected)
        {
            result.Error = "Input sprite '" + inputs[i].Name + "' is not a valid RGBA8 image.";
            return result;
        }

        PreparedSprite prep{};
        prep.InputIndex = i;
        prep.Width = img.Width;
        prep.Height = img.Height;
        prep.HasPivot = inputs[i].HasCustomPivot;
        prep.PivotX = inputs[i].PivotX;
        prep.PivotY = inputs[i].PivotY;

        if (options.TrimTransparent)
        {
            bool found = false;
            uint32_t minX = img.Width;
            uint32_t minY = img.Height;
            uint32_t maxX = 0;
            uint32_t maxY = 0;
            for (uint32_t y = 0; y < img.Height; ++y)
            {
                for (uint32_t x = 0; x < img.Width; ++x)
                {
                    const size_t aIdx =
                        (static_cast<size_t>(y) * static_cast<size_t>(img.Width) + static_cast<size_t>(x)) * 4u + 3u;
                    if (img.Pixels[aIdx] >= options.AlphaThreshold)
                    {
                        found = true;
                        minX = std::min(minX, x);
                        minY = std::min(minY, y);
                        maxX = std::max(maxX, x);
                        maxY = std::max(maxY, y);
                    }
                }
            }
            if (!found)
            {
                prep.TrimLeft = 0;
                prep.TrimTop = 0;
                prep.Width = 1;
                prep.Height = 1;
            }
            else
            {
                prep.TrimLeft = minX;
                prep.TrimTop = minY;
                prep.Width = maxX - minX + 1;
                prep.Height = maxY - minY + 1;
            }
            const bool trimmed =
                prep.TrimLeft != 0 || prep.TrimTop != 0 || prep.Width != img.Width || prep.Height != img.Height;
            if (trimmed)
            {
                const float32 anchorPxX = inputs[i].PivotX * static_cast<float32>(img.Width);
                const float32 anchorPxY = (1.0f - inputs[i].PivotY) * static_cast<float32>(img.Height);
                prep.PivotX = (anchorPxX - static_cast<float32>(prep.TrimLeft)) / static_cast<float32>(prep.Width);
                prep.PivotY =
                    1.0f - (anchorPxY - static_cast<float32>(prep.TrimTop)) / static_cast<float32>(prep.Height);
                prep.HasPivot = true;
            }
        }

        const uint64_t cw = static_cast<uint64_t>(prep.Width) + 2ull * options.ExtrudePx + options.PaddingPx;
        const uint64_t ch = static_cast<uint64_t>(prep.Height) + 2ull * options.ExtrudePx + options.PaddingPx;
        if (cw + options.PaddingPx > options.MaxWidth || ch + options.PaddingPx > options.MaxHeight)
        {
            result.Error = "Sprite '" + inputs[i].Name + "' exceeds the atlas maximum dimensions.";
            return result;
        }
        prep.CellW = static_cast<uint32_t>(cw);
        prep.CellH = static_cast<uint32_t>(ch);
        totalCellArea += cw * ch;
        maxCellW = std::max(maxCellW, prep.CellW);
        maxCellH = std::max(maxCellH, prep.CellH);
        prepared.push_back(prep);
    }

    std::sort(prepared.begin(), prepared.end(), [](const PreparedSprite& a, const PreparedSprite& b) {
        const uint32_t maxA = std::max(a.CellW, a.CellH);
        const uint32_t maxB = std::max(b.CellW, b.CellH);
        if (maxA != maxB)
            return maxA > maxB;
        const uint64_t areaA = static_cast<uint64_t>(a.CellW) * static_cast<uint64_t>(a.CellH);
        const uint64_t areaB = static_cast<uint64_t>(b.CellW) * static_cast<uint64_t>(b.CellH);
        if (areaA != areaB)
            return areaA > areaB;
        return a.InputIndex < b.InputIndex;
    });

    const uint32_t minW = std::min(options.MaxWidth, maxCellW + options.PaddingPx);
    const uint32_t minH = std::min(options.MaxHeight, maxCellH + options.PaddingPx);
    const uint32_t sideEstimate = static_cast<uint32_t>(
        std::ceil(std::sqrt(static_cast<double>(totalCellArea)))) + options.PaddingPx;
    uint32_t candW = options.PowerOfTwo ? NextPowerOfTwo(std::max(minW, sideEstimate)) : std::max(minW, sideEstimate);
    uint32_t candH = options.PowerOfTwo ? NextPowerOfTwo(std::max(minH, sideEstimate)) : std::max(minH, sideEstimate);
    candW = std::min(candW, options.MaxWidth);
    candH = std::min(candH, options.MaxHeight);

    std::vector<RectI> placements;
    bool packed = false;
    while (true)
    {
        if (TryPackMaxRectsBssf(candW, candH, options.PaddingPx, prepared, placements))
        {
            packed = true;
            break;
        }
        if (candW >= options.MaxWidth && candH >= options.MaxHeight)
            break;
        if (candW <= candH && candW < options.MaxWidth)
        {
            candW = options.PowerOfTwo ? std::min(options.MaxWidth, NextPowerOfTwo(candW + 1))
                                       : std::min(options.MaxWidth, candW + std::max(16u, candW / 4));
        }
        else if (candH < options.MaxHeight)
        {
            candH = options.PowerOfTwo ? std::min(options.MaxHeight, NextPowerOfTwo(candH + 1))
                                       : std::min(options.MaxHeight, candH + std::max(16u, candH / 4));
        }
        else
        {
            candW = options.PowerOfTwo ? std::min(options.MaxWidth, NextPowerOfTwo(candW + 1))
                                       : std::min(options.MaxWidth, candW + std::max(16u, candW / 4));
        }
    }

    if (!packed)
    {
        result.Error = "Sprites do not fit within the maximum atlas dimensions.";
        return result;
    }

    result.AtlasImage.Width = candW;
    result.AtlasImage.Height = candH;
    result.AtlasImage.Channels = 4;
    result.AtlasImage.Pixels.assign(static_cast<size_t>(candW) * static_cast<size_t>(candH) * 4u, 0u);
    result.AtlasImage.Valid = true;
    result.Entries.resize(inputs.size());

    const float32 invW = 1.0f / static_cast<float32>(candW);
    const float32 invH = 1.0f / static_cast<float32>(candH);
    uint64_t usedPixelArea = 0;

    for (size_t i = 0; i < prepared.size(); ++i)
    {
        const PreparedSprite& prep = prepared[i];
        const AtlasPackInput& srcInput = inputs[prep.InputIndex];
        const RectI& placed = placements[i];
        const uint32_t dstX = placed.X + options.PaddingPx + options.ExtrudePx;
        const uint32_t dstY = placed.Y + options.PaddingPx + options.ExtrudePx;

        BlitWithExtrusion(srcInput.Image, prep.TrimLeft, prep.TrimTop, prep.Width, prep.Height, result.AtlasImage, dstX,
                          dstY, options.ExtrudePx);

        PackedSpriteEntry entry{};
        entry.Name = srcInput.Name;
        entry.X = dstX;
        entry.Y = dstY;
        entry.Width = prep.Width;
        entry.Height = prep.Height;
        entry.SourceWidth = srcInput.Image.Width;
        entry.SourceHeight = srcInput.Image.Height;
        entry.TrimLeft = prep.TrimLeft;
        entry.TrimTop = prep.TrimTop;
        entry.U0 = static_cast<float32>(dstX) * invW;
        entry.V0 = static_cast<float32>(dstY) * invH;
        entry.U1 = static_cast<float32>(dstX + prep.Width) * invW;
        entry.V1 = static_cast<float32>(dstY + prep.Height) * invH;
        entry.HasPivot = prep.HasPivot;
        entry.PivotX = prep.PivotX;
        entry.PivotY = prep.PivotY;
        entry.DurationSeconds = std::max(0.0f, srcInput.DurationSeconds);
        result.Entries[prep.InputIndex] = std::move(entry);
        usedPixelArea += static_cast<uint64_t>(prep.Width) * static_cast<uint64_t>(prep.Height);
    }

    result.Occupancy = static_cast<float32>(
        static_cast<double>(usedPixelArea) / (static_cast<double>(candW) * static_cast<double>(candH)));
    result.Success = true;
    return result;
}

SpriteFrameAnimation BuildAnimationFromPackedAtlas(std::string name, bool loop, const GUID& atlasTextureGuid,
                                                   std::span<const PackedSpriteEntry> entries)
{
    SpriteFrameAnimation animation;
    animation.Name = std::move(name);
    animation.Loop = loop;
    animation.Frames.reserve(entries.size());
    for (const PackedSpriteEntry& entry : entries)
    {
        SpriteFrame frame;
        frame.TextureGuid = atlasTextureGuid;
        frame.Name = entry.Name;
        frame.DurationSeconds = std::max(0.0f, entry.DurationSeconds);
        frame.U0 = entry.U0;
        frame.V0 = entry.V0;
        frame.U1 = entry.U1;
        frame.V1 = entry.V1;
        frame.HasPivot = entry.HasPivot;
        frame.PivotX = entry.PivotX;
        frame.PivotY = entry.PivotY;
        animation.Frames.push_back(std::move(frame));
    }
    return animation;
}

} // namespace GameEngine::Sprite2D
