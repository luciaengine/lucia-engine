// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Multi-scale example-based texture synthesis ported in design from Embark Studios'
// texture-synthesis (MIT) and Arakuma-Studio/JasperEngine.

#pragma once

#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::TextureSynthesis
{

enum class SynthesisMode : uint8
{
    Extend = 0,
    MakeTileable,
    Inpaint,
    Guided,
};

struct RgbaBuffer
{
    int32 Width = 0;
    int32 Height = 0;
    int32 Channels = 4; // 1..4, 8-bit interleaved
    std::vector<uint8> Data;

    bool Empty() const { return Width <= 0 || Height <= 0 || Channels <= 0 || Data.empty(); }
    size_t PixelCount() const { return static_cast<size_t>(Width) * static_cast<size_t>(Height); }
    static RgbaBuffer Create(int32 width, int32 height, int32 channels = 4);
};

struct SourceCoord
{
    int32 X = 0;
    int32 Y = 0;
    int32 ExampleIndex = 0;
};

struct SynthesisParams
{
    SynthesisMode Mode = SynthesisMode::Extend;
    int32 OutputWidth = 0;  // 0 defaults to example width
    int32 OutputHeight = 0; // 0 defaults to example height
    int32 PyramidLevels = 4;
    int32 NearestNeighbors = 16;
    int32 RandomCandidates = 16;
    int32 BacktrackStages = 1;
    int32 PatchRadius = 2; // neighborhood window is (2r+1)x(2r+1)
    float32 CauchyDispersion = 1.0f;
    float32 GuideWeight = 0.8f;
    float32 InpaintBorderFraction = 0.15f; // used by MakeTileable
    bool Tiling = true;
    uint64 Seed = Hashing::kGoldenRatio64;
};

struct SynthesisRequest
{
    std::vector<RgbaBuffer> Examples;
    std::vector<RgbaBuffer> ExampleGuides; // optional, matches Examples
    RgbaBuffer TargetGuide;                // optional, output size
    std::vector<uint8> InpaintMask;        // output size: 1 = regenerate, 0 = keep from Examples[0]
    std::vector<RgbaBuffer> CompanionMaps; // optional paired PBR maps (normal/roughness/height) matching Examples[0]
    SynthesisParams Params{};
};

struct SynthesisResult
{
    RgbaBuffer Output;
    std::vector<RgbaBuffer> SynthesizedCompanions;
    std::vector<SourceCoord> Coordinates;
    std::string Error;

    bool Succeeded() const { return Error.empty() && !Output.Empty(); }
};

struct SynthesisRecipe
{
    static constexpr uint32 kFormatVersion = 1;

    std::string ExamplePath;
    SynthesisParams Params{};

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText, SynthesisRecipe& outRecipe, std::string* outError = nullptr);
};

/// Runs deterministic multi-scale patch-matching texture synthesis and transfers coordinate map to companion PBR maps.
SynthesisResult Synthesize(const SynthesisRequest& request);

/// Copies texels from `source` to output dimensions using a synthesized coordinate map.
RgbaBuffer ApplyCoordinateMap(const RgbaBuffer& source,
                              const std::vector<SourceCoord>& coords,
                              int32 outWidth,
                              int32 outHeight);

} // namespace GameEngine::TextureSynthesis
