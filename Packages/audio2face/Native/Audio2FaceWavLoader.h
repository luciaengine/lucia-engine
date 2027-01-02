#pragma once

#include "Types/Types.h"

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::Audio2Face
{

inline constexpr uint32 kTargetSampleRateHz = 16000u;

/// Mono float PCM buffer resampled to 16 kHz in [-1, 1].
struct LoadedWavAudio
{
    std::vector<float> Samples;
    uint32 SampleRateHz = kTargetSampleRateHz;
    uint32 OriginalSampleRateHz = 0u;
    uint32 OriginalChannels = 0u;
    float DurationSeconds = 0.0f;
};

/// Parses RIFF/WAVE bytes (PCM 8/16/24/32-bit or IEEE float 32-bit), downmixes to mono,
/// and resamples to 16 kHz using linear interpolation.
bool DecodeWavBytesMono16kHz(std::span<const uint8> bytes,
                             LoadedWavAudio& outAudio,
                             std::string* outError = nullptr);

/// Reads a WAV file from disk, downmixes to mono, and resamples to 16 kHz.
bool LoadWavMono16kHz(const std::filesystem::path& path,
                      LoadedWavAudio& outAudio,
                      std::string* outError = nullptr);

/// Generates deterministic formant-rich synthetic speech cadence PCM samples
/// cycling through vowels (/a/, /o/, /i/), fricatives (/s/, /f/), and brief pauses.
void GenerateSyntheticSpeechFrame(float timeSeconds,
                                  uint32 sampleCount,
                                  uint32 sampleRateHz,
                                  std::vector<float>& outSamples);

} // namespace GameEngine::Audio2Face
