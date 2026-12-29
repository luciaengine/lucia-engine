#pragma once

// GPU weight-table packer and MaterialDocument builder for AF-NTC assets.
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).

#include "AfntcTypes.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
struct MaterialDocument;
}

namespace GameEngine::Afntc
{

inline constexpr std::uint32_t kAfntcWeightTexWidth = 256u;
inline constexpr std::uint32_t kAfntcMaxMlpLayers = 4u;
inline constexpr std::uint32_t kAfntcMaxMlpHidden = 64u;

struct PackedAfntcTextureMip
{
    std::uint32_t Width = 0u;
    std::uint32_t Height = 0u;
    std::vector<std::uint8_t> Rgba8;
};

struct PackedAfntcLayerLayout
{
    std::int32_t BaseRow = -1;
    std::uint32_t InDim = 0u;
    std::uint32_t OutDim = 0u;
};

struct PackedAfntcWeightTable
{
    std::uint32_t Width = kAfntcWeightTexWidth;
    std::uint32_t Height = 1u;
    std::vector<std::uint16_t> Rgba16f;
    std::array<PackedAfntcLayerLayout, kAfntcMaxMlpLayers> Hidden{};
    std::array<PackedAfntcLayerLayout, kAfntcMaxMlpLayers> Film{};
    PackedAfntcLayerLayout Out{};
    PackedAfntcLayerLayout Direct{};
    PackedAfntcLayerLayout Blend0{};
    PackedAfntcLayerLayout Blend1{};
};

struct PackedAfntcGpuData
{
    std::vector<PackedAfntcTextureMip> Pyr0Mips;
    std::vector<PackedAfntcTextureMip> Pyr1Mips;
    PackedAfntcWeightTable Weights;
    bool HasAux = false;
};

/// Packs decoded AF-NTC feature pyramids into RGBA8 mip chains and MLP weights into an
/// R16G16B16A16_FLOAT lookup table of width `kAfntcWeightTexWidth`.
bool PackAfntcGpuData(const AfntcAsset& asset,
                      PackedAfntcGpuData& out,
                      std::string* outError = nullptr);

/// Builds a MaterialDocument pointing at `Surfaces/afntc_pbr.glsl` with all packed AF-NTC
/// uniform properties matching `packed`.
MaterialDocument BuildAfntcMaterialDocument(const AfntcAsset& asset,
                                            const PackedAfntcGpuData& packed,
                                            std::string_view materialName,
                                            std::array<float, 4> uvParams = {1.0f, 1.0f, 0.0f, 0.0f},
                                            float lodBiasShiftOffset = 0.0f);

/// Evaluates the packed FP16 weight table and RGBA8 pyramid textures on the CPU using the
/// exact texel addressing scheme of `afntc_pbr.glsl`, for parity testing against `EvaluateAfntc`.
bool EvaluatePackedAfntcGpuData(const AfntcAsset& asset,
                                const PackedAfntcGpuData& packed,
                                float u,
                                float v,
                                float minorLod,
                                float aspect,
                                float theta,
                                DecodedPbr& outPbr,
                                std::string* outError = nullptr);

} // namespace GameEngine::Afntc
