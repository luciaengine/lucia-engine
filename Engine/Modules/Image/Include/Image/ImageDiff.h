#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Image
{

struct ImageDiffResult
{
    bool Compatible = false;
    int32_t Width = 0;
    int32_t Height = 0;
    double PsnrDb = 0.0;              // +inf or 99.0 when identical
    double MeanAbsoluteError = 0.0;   // normalized [0, 1] across RGB channels
    uint8_t MaxChannelDiff = 0;       // [0, 255]
    double ChangedPixelPercent = 0.0; // [0, 100]
    int32_t DirtyMinX = -1;
    int32_t DirtyMinY = -1;
    int32_t DirtyMaxX = -1;
    int32_t DirtyMaxY = -1;
    std::vector<uint8_t> HeatmapRgba8; // populated when buildHeatmap == true

    bool Matches(double minPsnrDb, double maxChangedPercent) const;
};

/// Compares two RGBA8 images of identical dimensions, returning PSNR, MAE, dirty bounds, and an optional heatmap.
ImageDiffResult CompareRgba8(std::span<const uint8_t> imgA,
                             std::span<const uint8_t> imgB,
                             int32_t width,
                             int32_t height,
                             uint8_t channelThreshold = 2u,
                             bool buildHeatmap = false);

} // namespace GameEngine::Image
