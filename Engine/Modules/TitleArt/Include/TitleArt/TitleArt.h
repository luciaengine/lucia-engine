// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Title Art core document, bounded Jump-Flood SDF compositor, and baker adapted in design
// from Arakuma-Studio/JasperEngine docs/specs/S80-title-art-core.md.

#pragma once

#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::TitleArt
{

enum class BlendMode : uint8
{
    Normal = 0,
    Multiply,
    Screen,
    Overlay,
    Darken,
    Lighten,
    ColorDodge,
    ColorBurn,
    HardLight,
    SoftLight,
    Difference,
    Exclusion,
    Add,
    Subtract,
    Hue,
    Saturation,
    Color,
    Luminosity,
};

enum class LayerKind : uint8
{
    RoundedRect = 0,
    Ellipse,
    Image,
    Group,
};

enum class BevelProfile : uint8
{
    Smooth = 0,
    Chisel,
    Dome,
    Flat,
};

struct GradientStop
{
    float32 Position = 0.0f; // [0, 1]
    ColorLinear Color{1.0f, 1.0f, 1.0f, 1.0f};
};

struct LayerEffects
{
    bool OutlineEnabled = false;
    float32 OutlineWidth = 2.0f;
    ColorLinear OutlineColor{0.0f, 0.0f, 0.0f, 1.0f};

    bool OuterGlowEnabled = false;
    float32 OuterGlowRadius = 6.0f;
    float32 OuterGlowIntensity = 0.8f;
    ColorLinear OuterGlowColor{1.0f, 0.85f, 0.3f, 1.0f};

    bool InnerGlowEnabled = false;
    float32 InnerGlowRadius = 4.0f;
    float32 InnerGlowIntensity = 0.5f;
    ColorLinear InnerGlowColor{1.0f, 1.0f, 1.0f, 1.0f};

    bool DropShadowEnabled = false;
    float32 DropShadowOffsetX = 3.0f;
    float32 DropShadowOffsetY = 4.0f;
    float32 DropShadowBlur = 4.0f;
    ColorLinear DropShadowColor{0.0f, 0.0f, 0.0f, 0.6f};

    bool BevelEnabled = false;
    float32 BevelSize = 4.0f;
    float32 BevelStrength = 1.0f;
    BevelProfile Profile = BevelProfile::Smooth;
    float32 LightAngleDeg = 135.0f;

    bool GradientOverlayEnabled = false;
    std::vector<GradientStop> GradientStops;
    float32 GradientAngleDeg = 90.0f;
};

struct TitleLayer
{
    std::string Name;
    LayerKind Kind = LayerKind::RoundedRect;
    bool Visible = true;
    float32 Opacity = 1.0f;
    BlendMode Blend = BlendMode::Normal;
    float32 X = 0.0f;
    float32 Y = 0.0f;
    float32 Width = 128.0f;
    float32 Height = 48.0f;
    float32 CornerRadius = 8.0f;
    ColorLinear FillColor{0.9f, 0.9f, 0.95f, 1.0f};
    LayerEffects Effects{};
    // Optional RGBA8 mask/color image when Kind == LayerKind::Image.
    int32 ImageWidth = 0;
    int32 ImageHeight = 0;
    std::vector<uint8> ImageRgba;
};

struct TitleDocument
{
    static constexpr uint32 kFormatVersion = 1;

    std::string Name;
    int32 CanvasWidth = 256;
    int32 CanvasHeight = 128;
    std::vector<TitleLayer> Layers;

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText, TitleDocument& outDoc, std::string* outError = nullptr);
    std::string ComputeContentHash() const;
};

struct BakedTitleImage
{
    int32 Width = 0;
    int32 Height = 0;
    std::vector<float32> LinearRgba; // Width * Height * 4 (RGBA32F internal / RGBA16F-equivalent HDR)
    std::vector<uint8> SrgbRgba8;    // Width * Height * 4
    std::string ContentHash;
};

struct BakeSidecar
{
    static constexpr uint32 kFormatVersion = 1;

    std::string DocumentHash;
    int32 Width = 0;
    int32 Height = 0;
    std::string OutputFile;

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText, BakeSidecar& outSidecar, std::string* outError = nullptr);
    bool IsStaleFor(const TitleDocument& doc) const;
};

/// Computes a bounded signed distance field (negative inside, positive outside) via Jump-Flood Algorithm.
std::vector<float32> ComputeJumpFloodSdf(const std::vector<float32>& coverage,
                                         int32 width,
                                         int32 height,
                                         float32 maxReachPixels);

/// Applies one of the 18 Title Art blend modes to linear RGB channels.
ColorLinear ApplyBlendMode(const ColorLinear& dst, const ColorLinear& src, BlendMode mode);

/// Renders and bakes a `.titleart` document into both HDR linear float and sRGB RGBA8 buffers.
BakedTitleImage BakeDocument(const TitleDocument& doc);

} // namespace GameEngine::TitleArt
