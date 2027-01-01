// Audio regression analysis & WAV diff utilities adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Types/Types.h"

#include <filesystem>
#include <span>
#include <vector>

namespace GameEngine::Audio
{

struct PcmComparison
{
    bool Matches = false;
    float32 RmsA = 0.0f;
    float32 RmsB = 0.0f;
    float32 PeakAbsDiff = 0.0f;
    float32 RmsDiff = 0.0f;
};

float32 ComputeRms(std::span<const float32> samples);
float32 ComputePeakAbs(std::span<const float32> samples);
float32 ComputeBandEnergy(std::span<const float32> samples, uint32 sampleRate,
                          float32 minHz, float32 maxHz);
float32 EstimateDominantFrequency(std::span<const float32> samples, uint32 sampleRate);
PcmComparison ComparePcm(std::span<const float32> a, std::span<const float32> b,
                         float32 tolerance = 1.0e-4f);

std::vector<uint8> EncodeWavPcm16(std::span<const float32> monoSamples, uint32 sampleRate);
bool WriteWavPcm16(const std::filesystem::path& path, std::span<const float32> monoSamples,
                   uint32 sampleRate = 48000u);
bool ReadWavPcm16(const std::filesystem::path& path, std::vector<float32>& outSamples,
                  uint32& outSampleRate);

} // namespace GameEngine::Audio
