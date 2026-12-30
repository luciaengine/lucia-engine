// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Binary .ase/.aseprite reader informed by the Aseprite Document IO library (MIT).

#pragma once

#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Sprite2D::PixelArt
{

enum class AseColorDepth : uint16
{
    Indexed = 8,
    Grayscale = 16,
    Rgba = 32,
};

enum class AseLoopDirection : uint8
{
    Forward = 0,
    Reverse = 1,
    PingPong = 2,
    PingPongReverse = 3,
};

struct AseColor
{
    uint8 R = 0;
    uint8 G = 0;
    uint8 B = 0;
    uint8 A = 255;
};

struct AseLayer
{
    std::string Name;
    uint16 Flags = 0; // bit 0 = visible
    uint16 Type = 0;  // 0 = normal, 1 = group
    uint16 ChildLevel = 0;
    uint16 BlendMode = 0;
    uint8 Opacity = 255;

    bool IsVisible() const { return (Flags & 1u) != 0; }
};

struct AseCel
{
    uint16 LayerIndex = 0;
    int16 X = 0;
    int16 Y = 0;
    uint16 Width = 0;
    uint16 Height = 0;
    uint8 Opacity = 255;
    std::vector<uint8> PixelsRgba; // Width * Height * 4
};

struct AseFrame
{
    uint16 DurationMs = 100;
    std::vector<AseCel> Cels;
    std::vector<uint8> CompositedRgba; // Canvas Width * Height * 4
};

struct AseTag
{
    std::string Name;
    uint16 FromFrame = 0;
    uint16 ToFrame = 0;
    AseLoopDirection Direction = AseLoopDirection::Forward;
};

struct AseDocument
{
    uint16 Width = 0;
    uint16 Height = 0;
    AseColorDepth Depth = AseColorDepth::Rgba;
    uint8 TransparentIndex = 0;
    std::vector<AseColor> Palette;
    std::vector<AseLayer> Layers;
    std::vector<AseFrame> Frames;
    std::vector<AseTag> Tags;
};

/// Parses a binary `.ase` / `.aseprite` file from memory, decompressing zlib cels and compositing visible layers.
bool ParseAseprite(std::span<const uint8> bytes, AseDocument& outDoc, std::string* outError = nullptr);

} // namespace GameEngine::Sprite2D::PixelArt
