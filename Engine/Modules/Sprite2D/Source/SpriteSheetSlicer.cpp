#include "Sprite2D/SpriteSheetSlicer.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace GameEngine::Sprite2D
{
namespace
{

struct PixelBox
{
    uint32_t X0 = 0; // inclusive
    uint32_t Y0 = 0; // inclusive
    uint32_t X1 = 0; // inclusive
    uint32_t Y1 = 0; // inclusive
};

bool IsValidRgba8(const Image::Image8& rgba)
{
    if (!rgba.Valid || rgba.Channels != 4 || rgba.Width == 0 || rgba.Height == 0)
        return false;
    const size_t expected = static_cast<size_t>(rgba.Width) * static_cast<size_t>(rgba.Height) * 4u;
    return rgba.Pixels.size() >= expected;
}

uint8_t AlphaAt(const Image::Image8& rgba, uint32_t x, uint32_t y)
{
    const size_t index = (static_cast<size_t>(y) * static_cast<size_t>(rgba.Width) + static_cast<size_t>(x)) * 4u + 3u;
    return rgba.Pixels[index];
}

bool FindOpaqueBoundsInRect(const Image::Image8& rgba, uint32_t rectX, uint32_t rectY, uint32_t rectW, uint32_t rectH,
                            uint8_t alphaThreshold, PixelBox& outBox)
{
    bool found = false;
    uint32_t minX = std::numeric_limits<uint32_t>::max();
    uint32_t minY = std::numeric_limits<uint32_t>::max();
    uint32_t maxX = 0;
    uint32_t maxY = 0;
    for (uint32_t y = rectY; y < rectY + rectH; ++y)
    {
        for (uint32_t x = rectX; x < rectX + rectW; ++x)
        {
            if (AlphaAt(rgba, x, y) >= alphaThreshold)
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
        return false;
    outBox = {minX, minY, maxX, maxY};
    return true;
}

void CompensatePivot(uint32_t sourceW, uint32_t sourceH, uint32_t trimLeft, uint32_t trimTop, uint32_t trimW,
                     uint32_t trimH, float32 pivotX, float32 pivotY, float32& outPivotX, float32& outPivotY)
{
    const float32 anchorPxX = pivotX * static_cast<float32>(sourceW);
    const float32 anchorPxY = (1.0f - pivotY) * static_cast<float32>(sourceH);
    outPivotX = (anchorPxX - static_cast<float32>(trimLeft)) / static_cast<float32>(trimW);
    outPivotY = 1.0f - (anchorPxY - static_cast<float32>(trimTop)) / static_cast<float32>(trimH);
}

SlicedSpriteRect MakeSlicedRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t srcW, uint32_t srcH,
                                uint32_t trimLeft, uint32_t trimTop, uint32_t sheetW, uint32_t sheetH, bool hasPivot,
                                float32 pivotX, float32 pivotY)
{
    SlicedSpriteRect rect{};
    rect.X = x;
    rect.Y = y;
    rect.Width = w;
    rect.Height = h;
    rect.SourceWidth = srcW;
    rect.SourceHeight = srcH;
    rect.TrimLeft = trimLeft;
    rect.TrimTop = trimTop;
    const float32 invW = 1.0f / static_cast<float32>(sheetW);
    const float32 invH = 1.0f / static_cast<float32>(sheetH);
    rect.U0 = static_cast<float32>(x) * invW;
    rect.V0 = static_cast<float32>(y) * invH;
    rect.U1 = static_cast<float32>(x + w) * invW;
    rect.V1 = static_cast<float32>(y + h) * invH;
    rect.HasPivot = hasPivot;
    rect.PivotX = pivotX;
    rect.PivotY = pivotY;
    return rect;
}

bool BoxesWithinDistance(const PixelBox& a, const PixelBox& b, uint32_t distance)
{
    // Inclusive pixel bounds separated by at most `distance` empty pixels satisfy x0 <= x1 + distance + 1.
    const uint64_t span = static_cast<uint64_t>(distance) + 1ull;
    const bool overlapX = static_cast<uint64_t>(a.X0) <= static_cast<uint64_t>(b.X1) + span &&
                          static_cast<uint64_t>(b.X0) <= static_cast<uint64_t>(a.X1) + span;
    const bool overlapY = static_cast<uint64_t>(a.Y0) <= static_cast<uint64_t>(b.Y1) + span &&
                          static_cast<uint64_t>(b.Y0) <= static_cast<uint64_t>(a.Y1) + span;
    return overlapX && overlapY;
}

void SortBoxesReadingOrder(std::vector<PixelBox>& boxes)
{
    if (boxes.size() <= 1)
        return;
    std::sort(boxes.begin(), boxes.end(), [](const PixelBox& a, const PixelBox& b) {
        if (a.Y0 != b.Y0)
            return a.Y0 < b.Y0;
        return a.X0 < b.X0;
    });
    size_t bandStart = 0;
    while (bandStart < boxes.size())
    {
        uint32_t bandBottom = boxes[bandStart].Y1;
        size_t bandEnd = bandStart + 1;
        while (bandEnd < boxes.size() && boxes[bandEnd].Y0 <= bandBottom)
        {
            bandBottom = std::max(bandBottom, boxes[bandEnd].Y1);
            ++bandEnd;
        }
        std::sort(boxes.begin() + static_cast<ptrdiff_t>(bandStart), boxes.begin() + static_cast<ptrdiff_t>(bandEnd),
                  [](const PixelBox& a, const PixelBox& b) {
                      if (a.X0 != b.X0)
                          return a.X0 < b.X0;
                      return a.Y0 < b.Y0;
                  });
        bandStart = bandEnd;
    }
}

} // namespace

std::vector<SlicedSpriteRect> SliceSpriteSheetGrid(uint32_t sheetWidth, uint32_t sheetHeight,
                                                   const GridSliceOptions& options)
{
    std::vector<SlicedSpriteRect> result;
    if (sheetWidth == 0 || sheetHeight == 0 || options.CellWidthPx == 0 || options.CellHeightPx == 0)
        return result;
    const uint64_t stepX = static_cast<uint64_t>(options.CellWidthPx) + static_cast<uint64_t>(options.SpacingPx);
    const uint64_t stepY = static_cast<uint64_t>(options.CellHeightPx) + static_cast<uint64_t>(options.SpacingPx);
    for (uint64_t y = options.MarginPx; y + options.CellHeightPx <= sheetHeight; y += stepY)
    {
        for (uint64_t x = options.MarginPx; x + options.CellWidthPx <= sheetWidth; x += stepX)
        {
            result.push_back(MakeSlicedRect(static_cast<uint32_t>(x), static_cast<uint32_t>(y), options.CellWidthPx,
                                            options.CellHeightPx, options.CellWidthPx, options.CellHeightPx, 0, 0,
                                            sheetWidth, sheetHeight, options.AuthorPivot, options.DefaultPivotX,
                                            options.DefaultPivotY));
        }
    }
    return result;
}

std::vector<SlicedSpriteRect> SliceSpriteSheetGrid(const Image::Image8& rgba, const GridSliceOptions& options)
{
    std::vector<SlicedSpriteRect> result;
    if (!IsValidRgba8(rgba) || options.CellWidthPx == 0 || options.CellHeightPx == 0)
        return result;
    const uint64_t stepX = static_cast<uint64_t>(options.CellWidthPx) + static_cast<uint64_t>(options.SpacingPx);
    const uint64_t stepY = static_cast<uint64_t>(options.CellHeightPx) + static_cast<uint64_t>(options.SpacingPx);
    for (uint64_t y = options.MarginPx; y + options.CellHeightPx <= rgba.Height; y += stepY)
    {
        for (uint64_t x = options.MarginPx; x + options.CellWidthPx <= rgba.Width; x += stepX)
        {
            const uint32_t cellX = static_cast<uint32_t>(x);
            const uint32_t cellY = static_cast<uint32_t>(y);
            uint32_t outX = cellX;
            uint32_t outY = cellY;
            uint32_t outW = options.CellWidthPx;
            uint32_t outH = options.CellHeightPx;
            uint32_t trimLeft = 0;
            uint32_t trimTop = 0;
            bool hasPivot = options.AuthorPivot;
            float32 pivotX = options.DefaultPivotX;
            float32 pivotY = options.DefaultPivotY;

            if (options.SkipFullyTransparent || options.TrimOpaqueBounds)
            {
                PixelBox bounds{};
                const bool hasOpaque = FindOpaqueBoundsInRect(rgba, cellX, cellY, options.CellWidthPx,
                                                              options.CellHeightPx, options.AlphaThreshold, bounds);
                if (!hasOpaque)
                {
                    if (options.SkipFullyTransparent)
                        continue;
                }
                else if (options.TrimOpaqueBounds)
                {
                    outX = bounds.X0;
                    outY = bounds.Y0;
                    outW = bounds.X1 - bounds.X0 + 1;
                    outH = bounds.Y1 - bounds.Y0 + 1;
                    trimLeft = outX - cellX;
                    trimTop = outY - cellY;
                    const bool trimmed =
                        trimLeft != 0 || trimTop != 0 || outW != options.CellWidthPx || outH != options.CellHeightPx;
                    if (trimmed)
                    {
                        CompensatePivot(options.CellWidthPx, options.CellHeightPx, trimLeft, trimTop, outW, outH,
                                        options.DefaultPivotX, options.DefaultPivotY, pivotX, pivotY);
                        hasPivot = true;
                    }
                }
            }

            result.push_back(MakeSlicedRect(outX, outY, outW, outH, options.CellWidthPx, options.CellHeightPx, trimLeft,
                                            trimTop, rgba.Width, rgba.Height, hasPivot, pivotX, pivotY));
        }
    }
    return result;
}

std::vector<SlicedSpriteRect> SliceSpriteSheetAuto(const Image::Image8& rgba, const AutoSliceOptions& options)
{
    std::vector<SlicedSpriteRect> result;
    if (!IsValidRgba8(rgba))
        return result;

    const uint32_t w = rgba.Width;
    const uint32_t h = rgba.Height;
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> visited(total, 0u);
    std::vector<uint32_t> queue;
    std::vector<PixelBox> boxes;

    constexpr int32_t kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    constexpr int32_t kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

    for (uint32_t y = 0; y < h; ++y)
    {
        for (uint32_t x = 0; x < w; ++x)
        {
            const size_t start = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
            if (visited[start] != 0u || AlphaAt(rgba, x, y) < options.AlphaThreshold)
                continue;
            visited[start] = 1u;
            queue.clear();
            queue.push_back(static_cast<uint32_t>(start));
            PixelBox box{x, y, x, y};
            size_t head = 0;
            while (head < queue.size())
            {
                const uint32_t idx = queue[head++];
                const uint32_t cx = idx % w;
                const uint32_t cy = idx / w;
                box.X0 = std::min(box.X0, cx);
                box.Y0 = std::min(box.Y0, cy);
                box.X1 = std::max(box.X1, cx);
                box.Y1 = std::max(box.Y1, cy);
                for (int n = 0; n < 8; ++n)
                {
                    const int64_t nx = static_cast<int64_t>(cx) + kDx[n];
                    const int64_t ny = static_cast<int64_t>(cy) + kDy[n];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
                        continue;
                    const size_t nIdx = static_cast<size_t>(ny) * static_cast<size_t>(w) + static_cast<size_t>(nx);
                    if (visited[nIdx] != 0u)
                        continue;
                    if (AlphaAt(rgba, static_cast<uint32_t>(nx), static_cast<uint32_t>(ny)) < options.AlphaThreshold)
                        continue;
                    visited[nIdx] = 1u;
                    queue.push_back(static_cast<uint32_t>(nIdx));
                }
            }
            boxes.push_back(box);
        }
    }

    if (options.MergeDistancePx > 0 && boxes.size() > 1)
    {
        bool mergedAny = true;
        while (mergedAny)
        {
            mergedAny = false;
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                for (size_t j = i + 1; j < boxes.size();)
                {
                    if (BoxesWithinDistance(boxes[i], boxes[j], options.MergeDistancePx))
                    {
                        boxes[i].X0 = std::min(boxes[i].X0, boxes[j].X0);
                        boxes[i].Y0 = std::min(boxes[i].Y0, boxes[j].Y0);
                        boxes[i].X1 = std::max(boxes[i].X1, boxes[j].X1);
                        boxes[i].Y1 = std::max(boxes[i].Y1, boxes[j].Y1);
                        boxes.erase(boxes.begin() + static_cast<ptrdiff_t>(j));
                        mergedAny = true;
                    }
                    else
                    {
                        ++j;
                    }
                }
            }
        }
    }

    std::vector<PixelBox> filtered;
    filtered.reserve(boxes.size());
    for (const PixelBox& box : boxes)
    {
        const uint32_t bw = box.X1 - box.X0 + 1;
        const uint32_t bh = box.Y1 - box.Y0 + 1;
        if (bw >= options.MinWidthPx && bh >= options.MinHeightPx)
            filtered.push_back(box);
    }

    SortBoxesReadingOrder(filtered);
    result.reserve(filtered.size());
    for (const PixelBox& box : filtered)
    {
        const uint32_t bw = box.X1 - box.X0 + 1;
        const uint32_t bh = box.Y1 - box.Y0 + 1;
        result.push_back(MakeSlicedRect(box.X0, box.Y0, bw, bh, bw, bh, 0, 0, w, h, options.AuthorPivot,
                                        options.DefaultPivotX, options.DefaultPivotY));
    }
    return result;
}

SpriteFrameAnimation BuildSpriteFrameAnimation(std::string name, bool loop, const GUID& textureGuid,
                                               std::span<const SlicedSpriteRect> rects, float32 frameDurationSeconds,
                                               std::string_view namePrefix)
{
    SpriteFrameAnimation animation;
    animation.Name = std::move(name);
    animation.Loop = loop;
    animation.Frames.reserve(rects.size());
    const float32 clampedDuration = std::max(0.0f, frameDurationSeconds);
    for (size_t i = 0; i < rects.size(); ++i)
    {
        const SlicedSpriteRect& rect = rects[i];
        SpriteFrame frame;
        frame.TextureGuid = textureGuid;
        frame.Name = std::string(namePrefix) + std::to_string(i);
        frame.DurationSeconds = clampedDuration;
        frame.U0 = rect.U0;
        frame.V0 = rect.V0;
        frame.U1 = rect.U1;
        frame.V1 = rect.V1;
        frame.HasPivot = rect.HasPivot;
        frame.PivotX = rect.PivotX;
        frame.PivotY = rect.PivotY;
        animation.Frames.push_back(std::move(frame));
    }
    return animation;
}

} // namespace GameEngine::Sprite2D
