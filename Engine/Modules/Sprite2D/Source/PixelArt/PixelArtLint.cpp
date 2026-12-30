#include "Sprite2D/PixelArt/PixelArtLint.h"

namespace GameEngine::Sprite2D::PixelArt
{

std::vector<PixelArtIssue> LintPixelArt(const std::vector<uint8>& rgbaPixels,
                                        int32 width,
                                        int32 height,
                                        const PixelArtLintOptions& options)
{
    std::vector<PixelArtIssue> issues;
    if (width <= 0 || height <= 0 || rgbaPixels.size() < static_cast<size_t>(width) * height * 4u)
        return issues;

    auto alphaAt = [&](int32 x, int32 y) -> uint8 {
        if (x < 0 || y < 0 || x >= width || y >= height)
            return 0;
        return rgbaPixels[(static_cast<size_t>(y) * width + x) * 4u + 3];
    };

    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            const uint8 a = rgbaPixels[idx + 3];
            if (a == 0)
                continue;

            if (options.CheckSemiTransparentAlpha && a > 0 && a < 255)
            {
                issues.push_back(PixelArtIssue{
                    PixelArtIssueKind::SemiTransparentEdge, x, y,
                    "Semi-transparent pixel detected in crisp pixel art."});
            }

            if (options.CheckOffPalette && options.Palette && !options.Palette->Colors.empty())
            {
                const PaletteColor c{rgbaPixels[idx + 0], rgbaPixels[idx + 1], rgbaPixels[idx + 2], a};
                if (!options.Palette->ContainsColor(c))
                {
                    issues.push_back(PixelArtIssue{
                        PixelArtIssueKind::OffPaletteColor, x, y,
                        "Pixel color is not present in the active palette."});
                }
            }

            if (options.CheckOrphanPixels)
            {
                int32 opaqueNeighbors = 0;
                for (int32 dy = -1; dy <= 1; ++dy)
                {
                    for (int32 dx = -1; dx <= 1; ++dx)
                    {
                        if (dx == 0 && dy == 0)
                            continue;
                        if (alphaAt(x + dx, y + dy) > 0)
                            ++opaqueNeighbors;
                    }
                }
                if (opaqueNeighbors == 0)
                {
                    issues.push_back(PixelArtIssue{
                        PixelArtIssueKind::OrphanPixel, x, y,
                        "Isolated single pixel with no opaque neighbors."});
                }
            }
        }
    }
    return issues;
}

size_t FixPixelArt(std::vector<uint8>& rgbaPixels,
                   int32 width,
                   int32 height,
                   const PixelArtLintOptions& options)
{
    if (width <= 0 || height <= 0 || rgbaPixels.size() < static_cast<size_t>(width) * height * 4u)
        return 0;

    size_t fixed = 0;
    for (int32 y = 0; y < height; ++y)
    {
        for (int32 x = 0; x < width; ++x)
        {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4u;
            uint8& a = rgbaPixels[idx + 3];
            if (options.CheckSemiTransparentAlpha && a > 0 && a < 255)
            {
                a = (a >= 128) ? 255 : 0;
                ++fixed;
            }
            if (a == 0)
                continue;
            if (options.CheckOffPalette && options.Palette && !options.Palette->Colors.empty())
            {
                const PaletteColor c{rgbaPixels[idx + 0], rgbaPixels[idx + 1], rgbaPixels[idx + 2], a};
                if (!options.Palette->ContainsColor(c))
                {
                    const PaletteColor& nearest = options.Palette->Colors[options.Palette->FindNearestColor(c)];
                    rgbaPixels[idx + 0] = nearest.R;
                    rgbaPixels[idx + 1] = nearest.G;
                    rgbaPixels[idx + 2] = nearest.B;
                    ++fixed;
                }
            }
        }
    }
    return fixed;
}

} // namespace GameEngine::Sprite2D::PixelArt
