#pragma once

#include "AssetCore/GUID.h"
#include "Image/PixelImage.h"
#include "Sprite2D/SpriteFrames.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Sprite2D
{

struct SlicedSpriteRect
{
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
};

struct GridSliceOptions
{
    uint32_t CellWidthPx = 16;
    uint32_t CellHeightPx = 16;
    uint32_t MarginPx = 0;
    uint32_t SpacingPx = 0;
    bool SkipFullyTransparent = true;
    uint8_t AlphaThreshold = 1;
    bool TrimOpaqueBounds = false;
    bool AuthorPivot = false;
    float32 DefaultPivotX = 0.5f;
    float32 DefaultPivotY = 0.5f;
};

struct AutoSliceOptions
{
    uint8_t AlphaThreshold = 1;
    uint32_t MinWidthPx = 1;
    uint32_t MinHeightPx = 1;
    uint32_t MergeDistancePx = 0;
    bool AuthorPivot = false;
    float32 DefaultPivotX = 0.5f;
    float32 DefaultPivotY = 0.5f;
};

/// Slices a sprite sheet into a uniform grid using sheet dimensions alone.
std::vector<SlicedSpriteRect> SliceSpriteSheetGrid(uint32_t sheetWidth, uint32_t sheetHeight,
                                                   const GridSliceOptions& options = {});

/// Slices an RGBA8 sprite sheet into a grid, optionally skipping empty cells and trimming opaque bounds.
std::vector<SlicedSpriteRect> SliceSpriteSheetGrid(const Image::Image8& rgba, const GridSliceOptions& options = {});

/// Extracts 8-connected opaque islands from an RGBA8 sprite sheet in deterministic reading order.
std::vector<SlicedSpriteRect> SliceSpriteSheetAuto(const Image::Image8& rgba, const AutoSliceOptions& options = {});

/// Builds a SpriteFrameAnimation from sliced rectangles referencing one atlas texture GUID.
SpriteFrameAnimation BuildSpriteFrameAnimation(std::string name, bool loop, const GUID& textureGuid,
                                               std::span<const SlicedSpriteRect> rects,
                                               float32 frameDurationSeconds = 0.1f,
                                               std::string_view namePrefix = "frame_");

} // namespace GameEngine::Sprite2D
