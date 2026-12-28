// Ported from jeantimex/Intertidal web/src/sim/waves.ts (MIT License).
// Copyright (c) 2026 Yong Su (jeantimex). See Packages/intertidal/Licenses/Intertidal-MIT.txt.
#include "IntertidalWaves.h"

#include "IntertidalSettings.h"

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
constexpr float kWaveDepth = 0.28f;
constexpr float kRefX = 1.5f;
constexpr float kRefY = 0.15f;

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

struct FarSwellSpec
{
    float DirX;
    float DirY;
    float Wavenumber;
    float Amplitude;
    float Speed;
    float Phase;
};

// Long-wavelength multi-directional open-sea swells faded in outside the 3D splash pocket.
constexpr std::array<FarSwellSpec, 8> kFarSwells{{
    {-0.420f,  0.907f, 0.31f, 0.0165f,  1.74f, 0.4f},
    {-0.766f,  0.643f, 0.47f, 0.01125f, 1.42f, 1.9f},
    { 0.139f,  0.990f, 0.23f, 0.0150f,  2.08f, 3.1f},
    {-0.940f,  0.342f, 0.69f, 0.0075f,  1.18f, 4.7f},
    { 0.574f,  0.819f, 0.53f, 0.00825f, 1.33f, 2.5f},
    {-0.174f,  0.985f, 0.89f, 0.00525f, 1.05f, 5.3f},
    { 0.866f,  0.500f, 0.39f, 0.00675f, 1.56f, 0.9f},
    {-0.643f, -0.766f, 0.61f, 0.0045f,  1.25f, 3.8f},
}};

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

float WrapTwoPi(float angle) noexcept
{
    const float w = std::fmod(angle, kTwoPi);
    return (w < 0.0f) ? (w + kTwoPi) : w;
}

} // namespace

IntertidalWaveState BuildWaveState(float time,
                                   float size,
                                   float foam,
                                   float originOffsetX,
                                   float originOffsetY) noexcept
{
    IntertidalWaveState state{};
    const float waveSpeed = std::sqrt(kGravity * kWaveDepth);
    const float delayOffset = (originOffsetX * kDirX + originOffsetY * kDirY) / waveSpeed;

    state.Swell[0] = WrapTwoPi(time * 5.1f + 0.6f - delayOffset * 5.1f);
    state.Swell[1] = WrapTwoPi(time * 8.3f - delayOffset * 8.3f);
    state.Swell[2] = size;
    state.Swell[3] = foam;

    std::size_t used = 0u;
    const float shiftedTime = time - delayOffset;
    const int firstSet = static_cast<int>(std::floor((shiftedTime - 9.0f) / kWavePeriodSeconds));
    const int lastSet = static_cast<int>(std::ceil((shiftedTime + 3.0f) / kWavePeriodSeconds));
    for (int set = firstSet; set <= lastSet && used < kMaxSurges; ++set)
    {
        if (set < 0)
            continue;
        for (std::size_t i = 0; i < kSurges.size() && used < kMaxSurges; ++i)
        {
            const SurgeSpec& surge = kSurges[i];
            const float sinceAtRef = shiftedTime - (surge.Arrival + static_cast<float>(set) * kWavePeriodSeconds);
            if (sinceAtRef < -2.6f || sinceAtRef > 2.6f)
                continue;
            const float variation =
                (set != 0)
                    ? (0.88f + 0.24f * std::abs(std::sin(static_cast<float>(set) * 12.9f +
                                                         static_cast<float>(i) * 4.1f)))
                    : 1.0f;
            // shared/waves.wgsl subtracts local delay; passing sinceAtRef matches world phase exactly.
            state.Surges[used] = {sinceAtRef, surge.Height * size * variation, surge.Duration, 0.0f};
            ++used;
        }
    }

    const auto& chop = GetChopWaves();
    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        state.ChopWaves[i] = {chop[i].Kx, chop[i].Ky, chop[i].Wavenumber, chop[i].Frequency};
        const float originPhase = chop[i].Kx * originOffsetX + chop[i].Ky * originOffsetY;
        state.ChopState[i] = {
            chop[i].Amplitude * size,
            WrapTwoPi(chop[i].Phase - chop[i].Frequency * time + originPhase),
            0.0f,
            0.0f,
        };
    }

    return state;
}

void WriteWaves(float* paramsFloats,
                float time,
                float size,
                float foam,
                float originOffsetX,
                float originOffsetY) noexcept
{
    const IntertidalWaveState state = BuildWaveState(time, size, foam, originOffsetX, originOffsetY);
    std::copy(state.Swell.begin(), state.Swell.end(), paramsFloats + kParamSwellWord);
    for (std::size_t i = 0; i < kMaxSurges; ++i)
    {
        const std::size_t base = kParamSurgeWord + 4u * i;
        std::copy(state.Surges[i].begin(), state.Surges[i].end(), paramsFloats + base);
    }
    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        const std::size_t waveBase = kParamChopWavesWord + 4u * i;
        const std::size_t stateBase = kParamChopStateWord + 4u * i;
        std::copy(state.ChopWaves[i].begin(), state.ChopWaves[i].end(), paramsFloats + waveBase);
        std::copy(state.ChopState[i].begin(), state.ChopState[i].end(), paramsFloats + stateBase);
    }
}

void EvaluateWaveHeightAndNormal(const IntertidalWaveState& state,
                                 float xI,
                                 float yI,
                                 float farFieldBlend,
                                 float openSeaWaveHeight,
                                 float& outHeightZ,
                                 Mathematics::Vector3& outNormalZUp,
                                 Mathematics::Vector3* outVelocityZUp) noexcept
{
    const float waveSpeed = std::sqrt(kGravity * kWaveDepth);
    const float delay = ((xI - kRefX) * kDirX + (yI - kRefY) * kDirY) / waveSpeed;
    const float dDelayDx = kDirX / waveSpeed;
    const float dDelayDy = kDirY / waveSpeed;

    const float phaseA = state.Swell[0] - delay * 5.1f;
    const float phaseB = state.Swell[1] - delay * 8.3f;
    const float swellScale = state.Swell[2];
    float hLong = (0.016f * std::sin(phaseA) + 0.009f * std::sin(phaseB)) * swellScale;
    float dhLongDt = (0.016f * 5.1f * std::cos(phaseA) + 0.009f * 8.3f * std::cos(phaseB)) * swellScale;
    float dhLongDDelay = -dhLongDt;

    for (std::size_t i = 0; i < kMaxSurges; ++i)
    {
        const auto& surge = state.Surges[i];
        if (surge[1] == 0.0f)
            continue;
        const float since = surge[0] - delay;
        const float dur = std::max(surge[2], 1e-3f);
        const float s0 = std::clamp(since / dur, -20.0f, 20.0f);
        const float s1 = std::clamp((since + 2.6f * dur) / (1.5f * dur), -20.0f, 20.0f);
        const float s2 = std::clamp((since - 3.0f * dur) / (1.6f * dur), -20.0f, 20.0f);

        const float sech0 = 1.0f / std::cosh(s0);
        const float sech1 = 1.0f / std::cosh(s1);
        const float sech2 = 1.0f / std::cosh(s2);
        const float sechSq0 = sech0 * sech0;
        const float sechSq1 = sech1 * sech1;
        const float sechSq2 = sech2 * sech2;

        const float a0 = surge[1];
        const float a1 = -0.30f * surge[1];
        const float a2 = -0.15f * surge[1];

        hLong += a0 * sechSq0 + a1 * sechSq1 + a2 * sechSq2;
        const float dtTerm =
            a0 * (-2.0f * sechSq0 * std::tanh(s0)) / dur +
            a1 * (-2.0f * sechSq1 * std::tanh(s1)) / (1.5f * dur) +
            a2 * (-2.0f * sechSq2 * std::tanh(s2)) / (1.6f * dur);
        dhLongDt += dtTerm;
        dhLongDDelay -= dtTerm;
    }

    float dhDx = dhLongDDelay * dDelayDx;
    float dhDy = dhLongDDelay * dDelayDy;
    float h = kSeaLevelMeters + hLong;

    Mathematics::Vector3 vel{0.0f, 0.0f, 0.0f};
    if (outVelocityZUp)
    {
        const float longSpeed = waveSpeed * hLong / std::max(0.05f, kWaveDepth + hLong);
        vel = {kDirX * longSpeed, kDirY * longSpeed, dhLongDt};
    }

    for (std::size_t i = 0; i < kChopWaveCount; ++i)
    {
        const auto& cw = state.ChopWaves[i];
        const auto& cs = state.ChopState[i];
        const float phase = cw[0] * xI + cw[1] * yI + cs[1];
        const float c = std::cos(phase);
        const float s = std::sin(phase);
        h += cs[0] * c;
        dhDx -= cs[0] * cw[0] * s;
        dhDy -= cs[0] * cw[1] * s;
        if (outVelocityZUp && cw[2] > 1e-5f)
        {
            const float orbitSpeed = cs[0] * cw[3];
            vel.x += (cw[0] / cw[2]) * orbitSpeed * c;
            vel.y += (cw[1] / cw[2]) * orbitSpeed * c;
            vel.z += orbitSpeed * s;
        }
    }

    const float farAmp = std::max(0.0f, farFieldBlend) * std::max(0.0f, openSeaWaveHeight) * swellScale;
    if (farAmp > 1e-4f)
    {
        // Recover continuous time from swell[0] isn't needed for static gradient queries unless passed;
        // far-field swells use wave-state chop/swell orientation for stable buoyancy blending.
        const float phaseBase = state.Swell[0] / 5.1f;
        for (const auto& sw : kFarSwells)
        {
            const float k = sw.Wavenumber;
            const float ph = (sw.DirX * xI + sw.DirY * yI) * k - phaseBase * sw.Speed + sw.Phase;
            const float a = sw.Amplitude * farAmp;
            const float s = std::sin(ph);
            const float c = std::cos(ph);
            h += a * s;
            dhDx += a * sw.DirX * k * c;
            dhDy += a * sw.DirY * k * c;
        }
    }

    outHeightZ = h;
    outNormalZUp = Mathematics::Vector3{-dhDx, -dhDy, 1.0f}.NormalizeOr({0.0f, 0.0f, 1.0f});
    if (outVelocityZUp)
        *outVelocityZUp = vel;
}

} // namespace GameEngine::Intertidal
