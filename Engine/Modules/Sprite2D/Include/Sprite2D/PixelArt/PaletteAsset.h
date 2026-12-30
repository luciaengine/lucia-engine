#pragma once

#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Sprite2D::PixelArt
{

struct PaletteColor
{
    uint8 R = 0;
    uint8 G = 0;
    uint8 B = 0;
    uint8 A = 255;

    bool operator==(const PaletteColor&) const = default;
    uint32 ToPackedRgb() const { return (uint32{R} << 16) | (uint32{G} << 8) | uint32{B}; }
};

struct PaletteAsset
{
    std::string Name;
    std::vector<PaletteColor> Colors;

    static bool ParseGpl(std::string_view text, PaletteAsset& outPalette);
    static bool ParseHex(std::string_view text, PaletteAsset& outPalette);
    static bool ParseLospecJson(std::string_view jsonText, PaletteAsset& outPalette);

    std::string ToGpl() const;
    std::string ToHex() const;

    /// Returns index of nearest color in Euclidean RGB space.
    size_t FindNearestColor(const PaletteColor& color) const;
    bool ContainsColor(const PaletteColor& color) const;
};

/// Remaps an RGBA8 image onto `palette`, optionally applying Bayer 4x4 ordered dithering.
void ApplyPalette(std::vector<uint8>& rgbaPixels,
                  int32 width,
                  int32 height,
                  const PaletteAsset& palette,
                  bool orderedDither = false,
                  float32 ditherStrength = 0.25f);

/// Validates that a swap palette matches the source palette length and reports missing/duplicate colors.
bool ValidatePaletteSwap(const PaletteAsset& source,
                         const PaletteAsset& swapTarget,
                         std::string* outReason = nullptr);

} // namespace GameEngine::Sprite2D::PixelArt
