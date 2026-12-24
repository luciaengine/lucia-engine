#pragma once

#include "AssetCore/GUID.h"
#include "Image/PixelImage.h"
#include "Sprite2D/SpriteFrames.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Sprite2D
{

struct AtlasPackInput
{
    std::string Name;
    Image::Image8 Image;
    float32 PivotX = 0.5f;
    float32 PivotY = 0.5f;
    bool HasCustomPivot = false;
    float32 DurationSeconds = 0.1f;
};

struct AtlasPackOptions
{
    uint32_t MaxWidth = 4096;
    uint32_t MaxHeight = 4096;
    uint32_t PaddingPx = 2;
    uint32_t ExtrudePx = 1;
    bool PowerOfTwo = true;
    bool TrimTransparent = true;
    uint8_t AlphaThreshold = 1;
};

struct PackedSpriteEntry
{
    std::string Name;
    uint32_t X = 0;
    uint32_t Y = 0;
    uint32_t Width = 0;
    uint32_t Height = 0;
    uint32_t SourceWidth = 0;
    uint32_t SourceHeight = 0;
    uint32_t TrimLeft = 0;
    uint32_t TrimTop = 0;
    float32 U0 = 0.0f;
    float32 V0 = 0.0f;
    float32 U1 = 1.0f;
    float32 V1 = 1.0f;
    bool HasPivot = false;
    float32 PivotX = 0.5f;
    float32 PivotY = 0.5f;
    float32 DurationSeconds = 0.1f;
};

struct AtlasPackResult
{
    bool Success = false;
    std::string Error;
    Image::Image8 AtlasImage;
    std::vector<PackedSpriteEntry> Entries;
    float32 Occupancy = 0.0f;
};

/// Packs RGBA8 sprite inputs into a single atlas using MaxRects Best Short Side Fit.
/// Entries preserve the caller's input order. Border pixels are extruded outward by ExtrudePx
/// on all edges and corners inside a PaddingPx transparent gutter.
AtlasPackResult PackSpriteAtlas(std::span<const AtlasPackInput> inputs, const AtlasPackOptions& options = {});

/// Converts packed atlas entries into a SpriteFrameAnimation referencing the packed atlas GUID.
SpriteFrameAnimation BuildAnimationFromPackedAtlas(std::string name, bool loop, const GUID& atlasTextureGuid,
                                                   std::span<const PackedSpriteEntry> entries);

} // namespace GameEngine::Sprite2D
