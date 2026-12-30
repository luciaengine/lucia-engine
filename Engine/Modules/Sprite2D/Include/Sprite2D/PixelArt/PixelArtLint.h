#pragma once

#include "Sprite2D/PixelArt/PaletteAsset.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::Sprite2D::PixelArt
{

enum class PixelArtIssueKind : uint8
{
    OffPaletteColor = 0,
    OrphanPixel,
    SemiTransparentEdge,
};

struct PixelArtIssue
{
    PixelArtIssueKind Kind = PixelArtIssueKind::OffPaletteColor;
    int32 X = 0;
    int32 Y = 0;
    std::string Message;
};

struct PixelArtLintOptions
{
    const PaletteAsset* Palette = nullptr;
    bool CheckOffPalette = true;
    bool CheckOrphanPixels = true;
    bool CheckSemiTransparentAlpha = true;
};

/// Scans an RGBA8 pixel-art image for off-palette colors, isolated orphan pixels, and blurry alpha edges.
std::vector<PixelArtIssue> LintPixelArt(const std::vector<uint8>& rgbaPixels,
                                        int32 width,
                                        int32 height,
                                        const PixelArtLintOptions& options = {});

/// Fixes off-palette colors (nearest palette entry) and binarizes semi-transparent alpha at cutoff 128.
size_t FixPixelArt(std::vector<uint8>& rgbaPixels,
                   int32 width,
                   int32 height,
                   const PixelArtLintOptions& options = {});

} // namespace GameEngine::Sprite2D::PixelArt
