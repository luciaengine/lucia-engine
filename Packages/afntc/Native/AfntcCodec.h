#pragma once

// AF-NTC binary codec, planar residual coders, deterministic mip reconstruction,
// and CPU reference evaluator.
// Adapted from https://github.com/maxliebscher/afntc (MIT License, Copyright (c) 2026 wrong-nebula).

#include "AfntcTypes.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace GameEngine::Afntc
{

float Float16ToFloat32(std::uint16_t h);
std::uint16_t Float32ToFloat16(float value);

bool PackBitsU8(std::span<const std::uint8_t> values,
                std::uint32_t bits,
                std::vector<std::uint8_t>& out,
                std::string* outError = nullptr);
bool UnpackBitsU8(std::span<const std::uint8_t> data,
                  std::size_t count,
                  std::uint32_t bits,
                  std::vector<std::uint8_t>& out,
                  std::string* outError = nullptr);

bool EncodePlanarAvgU8(std::span<const std::uint8_t> hwc,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::uint32_t bits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError = nullptr);
bool DecodePlanarAvgU8(std::span<const std::uint8_t> data,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::uint32_t bits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError = nullptr);

bool EncodePlanarMedU8(std::span<const std::uint8_t> hwc,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::span<const std::uint32_t> channelBits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError = nullptr);
bool DecodePlanarMedU8(std::span<const std::uint8_t> data,
                       std::uint32_t height,
                       std::uint32_t width,
                       std::uint32_t channels,
                       std::span<const std::uint32_t> channelBits,
                       std::vector<std::uint8_t>& out,
                       std::string* outError = nullptr);

std::vector<MipLevel> BuildDeterministicBoxMips(
    std::span<const std::uint8_t> qBase,
    std::uint32_t height,
    std::uint32_t width,
    std::uint32_t channels,
    std::span<const std::uint32_t> channelBits,
    bool mipU8Full);

std::pair<std::vector<float>, std::vector<float>> ComputeTapOffsetsAndWeights(
    std::uint32_t tapCount,
    std::string_view scheme);

WgslCost ComputeWgslCost(const AfntcHeader& header);

Footprint ComputeAnisotropicFootprint(std::array<float, 2> duvDx,
                                      std::array<float, 2> duvDy,
                                      float baseRes);

std::vector<float> EncodeFootprint(float minorLod, float aspect, float theta, CondMode mode);

float Sigmoid(float x);
float ApplyActivation(float x, Activation activation);
std::array<float, 2> DecodeOctToNxNyEnc(float u, float v);

std::vector<float> SamplePeriodicBilinear(const MipLevel& level, float u, float v);

bool SerializeAfntc(const EncodeInput& input,
                    std::vector<std::uint8_t>& outBytes,
                    AfntcHeader* outWrittenHeader = nullptr,
                    std::string* outError = nullptr);

bool ParseAfntc(std::span<const std::uint8_t> bytes,
                AfntcAsset& outAsset,
                std::string* outError = nullptr);

bool EvaluateAfntc(const AfntcAsset& asset,
                   float u,
                   float v,
                   float minorLod,
                   float aspect,
                   float theta,
                   DecodedPbr& outPbr,
                   std::string* outError = nullptr);

} // namespace GameEngine::Afntc
