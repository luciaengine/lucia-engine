#pragma once

// AF-NTC Anisotropic Footprint-Conditioned Neural Texture Compression types.
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).

#include "Types/FlatMap.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Afntc
{

inline constexpr char kAfntcMagic[4] = {'A', 'F', 'N', 'C'};
inline constexpr std::uint16_t kAfntcVersion = 1;

enum class EntropyMode : std::uint8_t
{
    Bitpack = 0,
    PlanarAvg,
    PlanarMed
};

enum class MipStorage : std::uint8_t
{
    All = 0,
    BaseOnly
};

enum class SpanMode : std::uint8_t
{
    Linear = 0,
    ExcessSqrt,
    ExcessBlend
};

enum class LevelBlendMode : std::uint8_t
{
    Trilinear = 0,
    Learned2Lvl
};

enum class AggMode : std::uint8_t
{
    Mean = 0,
    MeanSpread
};

enum class CondMode : std::uint8_t
{
    Raw3 = 0,
    Trig4,
    Jacobian4,
    Trig6
};

enum class Activation : std::uint8_t
{
    Relu = 0,
    Silu,
    Relu2,
    Gelu,
    Sin
};

enum class NormalMode : std::uint8_t
{
    XyDirect = 0,
    Oct
};

enum class WeightDtype : std::uint8_t
{
    Fp16 = 0,
    Int8
};

enum class CompressionMode : std::uint8_t
{
    Raw = 0,
    Zlib
};

struct LevelMeta
{
    std::uint32_t Height = 0;
    std::uint32_t Width = 0;
    std::uint32_t Channels = 0;
    std::uint32_t NumBytes = 0;
};

struct WeightSpec
{
    std::string Name;
    std::vector<std::uint32_t> Shape;
    WeightDtype Dtype = WeightDtype::Fp16;
    float Scale = 1.0f;
    std::uint32_t NumBytes = 0;
};

struct Vec4Layout
{
    std::size_t OffsetVec4 = 0;
    std::uint32_t InGroups = 0;
    std::uint32_t OutDim = 0;
};

struct MipLevel
{
    std::uint32_t Width = 0;
    std::uint32_t Height = 0;
    std::uint32_t Channels = 0;
    std::vector<std::uint8_t> Data;
};

struct AfntcHeader
{
    std::string MaterialId;
    std::string GenId;
    std::uint32_t BaseRes = 1024;
    std::uint32_t PyrRes = 512;
    std::uint32_t PyrChannels = 4;
    std::uint32_t AuxRes = 0;
    std::uint32_t AuxChannels = 0;
    bool LearnableMips = false;
    std::string MipMode = "box";
    std::uint32_t QuantBits = 8;
    std::uint32_t AuxQuantBits = 0;
    std::vector<std::uint32_t> PyrChannelBits;
    std::vector<std::uint32_t> AuxChannelBits;
    bool MipU8Full = false;
    EntropyMode Entropy = EntropyMode::PlanarMed;
    MipStorage Storage = MipStorage::BaseOnly;
    std::uint32_t PyrNumMips = 0;
    std::uint32_t AuxNumMips = 0;
    std::uint32_t TapCount = 2;
    std::uint32_t AuxTapCount = 0;
    std::string TapScheme = "uniform";
    std::vector<float> TapOffsets;
    std::vector<float> TapWeights;
    std::vector<float> AuxOffsets;
    std::vector<float> AuxWeights;
    float SpanScale = 0.85f;
    float AuxSpanScale = 0.0f;
    SpanMode Span = SpanMode::Linear;
    float LodBiasShift = 0.0f;
    LevelBlendMode LevelBlend = LevelBlendMode::Trilinear;
    AggMode Agg = AggMode::Mean;
    CondMode Cond = CondMode::Raw3;
    std::uint32_t MlpHidden = 32;
    std::uint32_t MlpLayers = 3;
    Activation Act = Activation::Relu;
    bool UseSkip = false;
    bool UseFilm = false;
    bool DirectSkip = false;
    NormalMode Normal = NormalMode::XyDirect;
    WeightDtype WeightQuant = WeightDtype::Fp16;
    std::uint32_t WgslMacsPerPixel = 0;
    std::uint32_t WgslTapsPerPixel = 0;
    std::vector<LevelMeta> PyrLevels;
    std::vector<LevelMeta> AuxLevels;
    std::vector<WeightSpec> Weights;
    CompressionMode Compression = CompressionMode::Zlib;
    std::uint32_t RawPayloadBytes = 0;
    std::uint32_t CompressedPayloadBytes = 0;
};

struct AfntcAsset
{
    AfntcHeader Header;
    std::size_t EncodedBytes = 0;
    std::vector<MipLevel> PyramidLevels;
    std::vector<MipLevel> AuxLevels;
    FlatMap<std::string, std::vector<float>> Weights;
    FlatMap<std::string, std::vector<std::uint32_t>> WeightShapes;
    std::vector<float> WeightVec4Buffer;
    std::size_t WeightVec4Count = 0;
    FlatMap<std::string, Vec4Layout> WeightVec4Layout;
};

struct Footprint
{
    float MinorLod = 0.0f;
    float Aspect = 1.0f;
    float Theta = 0.0f;
};

struct DecodedPbr
{
    std::array<float, 3> Albedo{0.0f, 0.0f, 0.0f};
    float Roughness = 0.0f;
    float Metallic = 0.0f;
    std::array<float, 2> NormalEnc{0.5f, 0.5f};
    std::array<float, 3> NormalRgb{0.5f, 0.5f, 1.0f};
    float AoHeight = 1.0f;
};

struct WgslCost
{
    std::uint32_t Macs = 0;
    std::uint32_t Taps = 0;
};

struct EncodeInput
{
    AfntcHeader Header;
    std::vector<MipLevel> PyramidQuantLevels;
    std::vector<MipLevel> AuxQuantLevels;
    FlatMap<std::string, std::vector<float>> Weights;
    FlatMap<std::string, std::vector<std::uint32_t>> WeightShapes;
    std::vector<std::string> WeightOrder;
    bool Compress = true;
};

} // namespace GameEngine::Afntc
