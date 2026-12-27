// Ported from jeantimex/Intertidal web/src/sim/waves.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalWaves.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace GameEngine::Intertidal
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kGravity = 9.81f;
constexpr float kDirX = -0.42f;
constexpr float kDirY = 0.907f;

struct SurgeSpec
{
    float Arrival = 0.0f;
    float Height = 0.0f;
    float Duration = 0.16f;
};

constexpr std::array<SurgeSpec, 7> kSurges{{
    {-1.15f, 0.035f, 0.17f},
    {-0.02f, 0.052f, 0.16f},
    {1.52f, 0.066f, 0.17f},
    {3.05f, 0.024f, 0.16f},
    {4.42f, 0.055f, 0.17f},
    {5.75f, 0.03f, 0.16f},
    {6.85f, 0.034f, 0.16f},
}};

struct ChopWave
{
    float Kx = 0.0f;
    float Ky = 0.0f;
    float Wavenumber = 0.0f;
    float Frequency = 0.0f;
    float Amplitude = 0.0f;
    float Phase = 0.0f;
};

const std::array<ChopWave, kChopWaveCount>& GetChopWaves() noexcept
{
    static const std::array<ChopWave, kChopWaveCount> kWaves = []() {
        std::uint32_t seed = 77u;
        auto nextRandom = [&seed]() -> float {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed) / 4294967296.0f;
        };

        std::array<ChopWave, kChopWaveCount> waves{};
        for (std::size_t i = 0; i < kChopWaveCount; ++i)
        {
            const float wavelength =
                0.1f * (1.0f + 4.5f * std::pow(static_cast<float>(i) / 11.0f, 1.5f)) *
                (0.9f + 0.2f * nextRandom());
            const float wavenumber = kTwoPi / wavelength;
            const float angle = 1.15f * (nextRandom() * 2.0f - 1.0f);
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            waves[i] = ChopWave{
                (kDirX * c - kDirY * s) * wavenumber,
                (kDirX * s + kDirY * c) * wavenumber,
                wavenumber,
                std::sqrt(kGravity * wavenumber * std::tanh(wavenumber * 0.3f)),
                0.0105f * wavelength,
                nextRandom() * 6.283f,
            };
        }
        return waves;
    }();
    return kWaves;
}

} // namespace

void WriteWaves(float* paramsFloats, float time, float size, float foam) noexcept
{
    paramsFloats[kParamSwellWord + 0u] = std::fmod(time * 5.1f + 0.6f, kTwoPi);
    paramsFloats[kParamSwellWord + 1u] = std::fmod(time * 8.3f, kTwoPi);
    paramsFloats[kParamSwellWord + 2u] = size;
    paramsFloats[kParamSwellWord + 3u] = foam;

    std::fill_n(paramsFloats + kParamSurgeWord, 4u * kMaxSurges, 0.0f);
    std::size_t used = 0u;
    const int firstSet = static_cast<int>(std::floor((time - 9.0f) / kWavePeriodSeconds));
    const int lastSet = static_cast<int>(std::ceil((time + 3.0f) / kWavePeriodSeconds));
    for (int set = firstSet; set <= lastSet && used < kMaxSurges; ++set)
    {
        if (set < 0)
            continue;
        for (std::size_t i = 0; i < kSurges.size() && used < kMaxSurges; ++i)
        {
            const SurgeSpec& surge = kSurges[i];
            const float since = time - (surge.Arrival + static_cast<float>(set) * kWavePeriodSeconds);
            if (since < -2.6f || since > 2.6f)
                continue;
            const float variation =
                (set != 0)
                    ? (0.88f + 0.24f * std::abs(std::sin(static_cast<float>(set) * 12.9f +
                                                         static_cast<float>(i) * 4.1f)))
                    : 1.0f;
            const std::size_t base = kParamSurgeWord + 4u * used++;
            paramsFloats[base + 0u] = since;
            paramsFloats[base + 1u] = surge.Height * size * variation;
            paramsFloats[base + 2u] = surge.Duration;
            paramsFloats[base + 3u] = 0.0f;
        }
    }

    const auto& chop = GetChopWaves();
    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        const std::size_t waveBase = kParamChopWavesWord + 4u * i;
        paramsFloats[waveBase + 0u] = chop[i].Kx;
        paramsFloats[waveBase + 1u] = chop[i].Ky;
        paramsFloats[waveBase + 2u] = chop[i].Wavenumber;
        paramsFloats[waveBase + 3u] = chop[i].Frequency;

        const std::size_t stateBase = kParamChopStateWord + 4u * i;
        paramsFloats[stateBase + 0u] = chop[i].Amplitude * size;
        paramsFloats[stateBase + 1u] = std::fmod(chop[i].Phase - chop[i].Frequency * time, kTwoPi);
        paramsFloats[stateBase + 2u] = 0.0f;
        paramsFloats[stateBase + 3u] = 0.0f;
    }
}

} // namespace GameEngine::Intertidal
