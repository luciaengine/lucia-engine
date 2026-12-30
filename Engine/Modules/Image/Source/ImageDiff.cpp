#include "Image/ImageDiff.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Image
{

bool ImageDiffResult::Matches(double minPsnrDb, double maxChangedPercent) const
{
    return Compatible && PsnrDb >= minPsnrDb && ChangedPixelPercent <= maxChangedPercent;
}

ImageDiffResult CompareRgba8(std::span<const uint8_t> imgA,
                             std::span<const uint8_t> imgB,
                             int32_t width,
                             int32_t height,
                             uint8_t channelThreshold,
                             bool buildHeatmap)
{
    ImageDiffResult res{};
    if (width <= 0 || height <= 0)
        return res;

    const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t expectedBytes = pixelCount * 4u;
    if (imgA.size() < expectedBytes || imgB.size() < expectedBytes)
        return res;

    res.Compatible = true;
    res.Width = width;
    res.Height = height;

    double mseSum = 0.0;
    double maeSum = 0.0;
    size_t changedPixels = 0u;
    if (buildHeatmap)
        res.HeatmapRgba8.assign(expectedBytes, 0u);

    for (int32_t y = 0; y < height; ++y)
    {
        for (int32_t x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4u;
            uint8_t pxMaxDiff = 0u;
            for (size_t c = 0; c < 3u; ++c)
            {
                const int32_t d = std::abs(static_cast<int32_t>(imgA[idx + c]) - static_cast<int32_t>(imgB[idx + c]));
                const double norm = static_cast<double>(d) / 255.0;
                mseSum += norm * norm;
                maeSum += norm;
                pxMaxDiff = std::max(pxMaxDiff, static_cast<uint8_t>(d));
            }
            res.MaxChannelDiff = std::max(res.MaxChannelDiff, pxMaxDiff);

            if (pxMaxDiff > channelThreshold)
            {
                ++changedPixels;
                if (res.DirtyMinX < 0)
                {
                    res.DirtyMinX = res.DirtyMaxX = x;
                    res.DirtyMinY = res.DirtyMaxY = y;
                }
                else
                {
                    res.DirtyMinX = std::min(res.DirtyMinX, x);
                    res.DirtyMaxX = std::max(res.DirtyMaxX, x);
                    res.DirtyMinY = std::min(res.DirtyMinY, y);
                    res.DirtyMaxY = std::max(res.DirtyMaxY, y);
                }
            }

            if (buildHeatmap)
            {
                const uint8_t amp = static_cast<uint8_t>(std::min<int32_t>(255, static_cast<int32_t>(pxMaxDiff) * 4));
                res.HeatmapRgba8[idx + 0u] = amp;
                res.HeatmapRgba8[idx + 1u] = static_cast<uint8_t>(amp / 3u);
                res.HeatmapRgba8[idx + 2u] = static_cast<uint8_t>(255u - amp);
                res.HeatmapRgba8[idx + 3u] = 255u;
            }
        }
    }

    const double sampleCount = static_cast<double>(pixelCount) * 3.0;
    const double mse = mseSum / sampleCount;
    res.MeanAbsoluteError = maeSum / sampleCount;
    res.ChangedPixelPercent = (static_cast<double>(changedPixels) / static_cast<double>(pixelCount)) * 100.0;
    res.PsnrDb = (mse <= 1e-12) ? 99.0 : (10.0 * std::log10(1.0 / mse));
    return res;
}

} // namespace GameEngine::Image
