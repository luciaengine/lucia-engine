// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Adapted from Hugo Duprez's spritefusion-sprite-normals (MIT) and Arakuma-Studio/JasperEngine.

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::SpriteNormals
{

/// RGBA8 image buffer, row-major top-to-bottom.
struct RgbaImage
{
    int32 Width = 0;
    int32 Height = 0;
    std::vector<uint8> Pixels; // Width * Height * 4

    bool Empty() const { return Width <= 0 || Height <= 0 || Pixels.empty(); }
    size_t PixelCount() const { return static_cast<size_t>(Width) * static_cast<size_t>(Height); }
    static RgbaImage Create(int32 width, int32 height, uint8 fillR = 0, uint8 fillG = 0, uint8 fillB = 0, uint8 fillA = 0);
};

enum class Preset : uint8
{
    Soft = 0,
    Default,
    Crisp,
    Detailed,
    Chunky,
    Toon,
    Painted,
    Props,
    Tile,
    Stones,
};

enum class Profile : uint8
{
    Rounded = 0,
    Dome,
    Bevel,
    Inflate,
    Auto,
};

enum class Edges : uint8
{
    Transparent = 0,
    Wrap,
    Extend,
};

struct RegionRule
{
    std::vector<uint32> ColorsRgb; // 0xRRGGBB
    float32 Tolerance = 0.03f;     // Oklab Euclidean distance
    float32 Detail = 1.0f;
    float32 Lift = 0.0f;
    bool Flat = false;
};

struct QuantizeSettings
{
    int32 Directions = 0; // 0 = off, else 4/6/8/12/16
    int32 Tilts = 1;      // 1..4
    float32 FlatDeg = 15.0f;
    float32 RotationDeg = 0.0f;

    bool IsEnabled() const { return Directions > 0; }
};

struct GapSettings
{
    float32 Share = 0.0f; // 0 = off, else darkest quantile in (0, 0.9]
    bool IsEnabled() const { return Share > 0.0f; }
};

inline constexpr int32 kHiresSideThreshold = 128;
inline constexpr float32 kGapContrastMin = 0.02f;

struct Settings
{
    Preset SourcePreset = Preset::Default;
    Profile ShapeProfile = Profile::Auto;
    Edges EdgeMode = Edges::Transparent;
    float32 Strength = 1.5f;
    float32 Detail = 3.0f;
    float32 Smoothing = 1.0f;
    float32 Softness = 1.0f;
    float32 Radius = 0.0f; // <= 0 selects auto radius (0.3 * max inscribed distance)
    float32 AlphaCutoff = 0.5f;
    bool ResolutionScaleAuto = true;
    bool SoftEdgeAuto = true;
    bool DirectXConvention = false; // false = OpenGL green up
    QuantizeSettings Quantize{};
    GapSettings Gaps{};
    std::vector<RegionRule> Regions;
};

enum class WarningCode : uint8
{
    None = 0,
    Boxy,
    Creased,
    GapsUnmatched,
    StaleRecipe,
    GreenConventionMismatch,
};

struct AssessmentWarning
{
    WarningCode Code = WarningCode::None;
    std::string Message;
};

struct GenerationResult
{
    RgbaImage NormalMap;
    bool UsedInflate = false;
    float32 EffectiveRadius = 0.0f;
    int32 IslandCount = 0;
    std::vector<AssessmentWarning> Warnings;
};

/// Signed tangent-space delta layer surviving sprite normal regeneration.
struct PaintDeltaLayer
{
    int32 Width = 0;
    int32 Height = 0;
    std::vector<float32> DeltaXYZ; // Width * Height * 3, additive before re-normalization
    std::vector<uint8> Mask;       // Width * Height, 1 where painted

    bool Empty() const { return Width <= 0 || Height <= 0 || Mask.empty(); }
    static PaintDeltaLayer Create(int32 width, int32 height);
    void RecordStroke(int32 x, int32 y, const Mathematics::Vector3& baseNormal, const Mathematics::Vector3& paintedNormal);
    void ApplyTo(RgbaImage& normalMap, bool directX = false) const;
};

struct Recipe
{
    static constexpr uint32 kFormatVersion = 2;

    std::string SourceHash;
    int32 SourceWidth = 0;
    int32 SourceHeight = 0;
    Settings Config{};

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText, Recipe& outRecipe, std::string* outError = nullptr);
};

/// Returns tuned defaults for `preset`.
Settings GetPresetSettings(Preset preset);

/// Generates a tangent-space normal map from `color` using distance-field or multigrid Poisson inflation.
GenerationResult Generate(const RgbaImage& color, const Settings& settings = GetPresetSettings(Preset::Default));

/// Renders a CPU lit preview of `color` + `normalMap` with an optional Light Steps cel-shading band count.
RgbaImage RenderLitPreview(const RgbaImage& color,
                           const RgbaImage& normalMap,
                           const Mathematics::Vector3& lightDir,
                           float32 ambient = 0.2f,
                           int32 lightSteps = 0,
                           bool directX = false);

/// Returns true if `recipe` is out of date relative to `currentSourceHash`, width, or height.
bool IsRecipeStale(const Recipe& recipe, std::string_view currentSourceHash, int32 width, int32 height);

/// Checks if a normal map appears to use inverted green channel (DirectX instead of OpenGL green-up).
bool LooksLikeDirectXGreenConvention(const RgbaImage& normalMap, const RgbaImage& color);

} // namespace GameEngine::SpriteNormals
