// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Light effects, presets, and patterns adapted from Dynamic Lighting by Henry de Jongh
// (https://github.com/Henry00IS/DynamicLighting, MIT) and Arakuma-Studio/JasperEngine.

#include "Rendering/Lighting/DynamicLightEffects.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Rendering::DynamicLighting
{
namespace
{

uint32 HashU32(uint32 x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float32 Hash01(uint32 seed, int64 step)
{
    const uint32 h = HashU32(seed ^ static_cast<uint32>(step * 0x9E3779B9u));
    return static_cast<float32>(h & 0xFFFFFFu) / static_cast<float32>(0xFFFFFFu);
}

float32 Frac(float64 x)
{
    return static_cast<float32>(x - std::floor(x));
}

// Triangle-wave smooth pulse in [0, 1] without libm sin/cos for cross-platform determinism.
float32 SmoothWave01(float64 t)
{
    const float32 f = Frac(t);
    const float32 tri = (f < 0.5f) ? (f * 2.0f) : (2.0f - f * 2.0f);
    return tri * tri * (3.0f - 2.0f * tri);
}

float32 SmoothNoise01(uint32 seed, float64 t)
{
    const int64 i = static_cast<int64>(std::floor(t));
    const float32 f = static_cast<float32>(t - static_cast<float64>(i));
    const float32 u = f * f * (3.0f - 2.0f * f);
    const float32 a = Hash01(seed, i);
    const float32 b = Hash01(seed, i + 1);
    return a + (b - a) * u;
}

} // namespace

uint32 ResolveLightEffectSeed(uint32 authoredSeed, uint64 entityId)
{
    if (authoredSeed != 0)
        return authoredSeed;
    const uint32 mixed = HashU32(static_cast<uint32>(entityId & 0xFFFFFFFFu) ^
                                 static_cast<uint32>((entityId >> 32) * 0x9E3779B9u));
    return (mixed != 0) ? mixed : 1u;
}

float32 EvaluateLightEffect(LightEffect effect,
                            const LightEffectParams& params,
                            uint32 seed,
                            float64 seconds)
{
    if (effect == LightEffect::None)
        return 1.0f;

    const float32 minVal = std::clamp(params.Minimum, 0.0f, 1.0f);
    const float32 speed = (std::isfinite(params.Speed) && params.Speed > 0.0f) ? params.Speed : 0.0f;
    const float32 rate = std::clamp(params.RateHz, 1.0f, 120.0f);
    const float64 t = seconds * static_cast<float64>(speed) + static_cast<float64>(params.Phase);

    float32 factor = 1.0f;
    switch (effect)
    {
        case LightEffect::None:
            return 1.0f;
        case LightEffect::Flicker:
            factor = Hash01(seed, static_cast<int64>(std::floor(t * rate)));
            break;
        case LightEffect::Pulse:
            factor = SmoothWave01(t * 0.5);
            break;
        case LightEffect::Strobe:
            factor = (Frac(t * rate * 0.25) < 0.5f) ? 1.0f : 0.0f;
            break;
        case LightEffect::Candle:
            factor = 0.6f * SmoothNoise01(seed, t * 6.0) + 0.4f * SmoothNoise01(seed + 17u, t * 14.0);
            break;
        case LightEffect::Fire:
            factor = 0.5f * SmoothNoise01(seed, t * 8.0) + 0.3f * SmoothNoise01(seed + 31u, t * 19.0) +
                     0.2f * Hash01(seed + 7u, static_cast<int64>(std::floor(t * 24.0)));
            break;
        case LightEffect::Fluorescent:
        {
            const float32 gate = Hash01(seed, static_cast<int64>(std::floor(t * 4.0)));
            const float32 hum = (Frac(t * 60.0) < 0.85f) ? 1.0f : 0.2f;
            factor = (gate < 0.12f) ? hum : 1.0f;
            break;
        }
        case LightEffect::Lightning:
        {
            const int64 cycle = static_cast<int64>(std::floor(t * 0.35));
            const float32 local = Frac(t * 0.35);
            const float32 trigger = Hash01(seed, cycle);
            factor = (trigger > 0.65f && (local < 0.05f || (local > 0.08f && local < 0.12f))) ? 1.0f : 0.0f;
            break;
        }
        case LightEffect::Random:
            factor = Hash01(seed + 91u, static_cast<int64>(std::floor(t * rate * 0.2)));
            break;
        case LightEffect::Emergency:
            factor = (SmoothWave01(t * 1.5) > 0.6f) ? 1.0f : 0.1f;
            break;
        case LightEffect::Heartbeat:
        {
            const float32 f = Frac(t * 1.1);
            if (f < 0.12f) factor = f / 0.12f;
            else if (f < 0.24f) factor = 1.0f - (f - 0.12f) / 0.12f;
            else if (f < 0.32f) factor = (f - 0.24f) / 0.08f * 0.7f;
            else if (f < 0.44f) factor = 0.7f * (1.0f - (f - 0.32f) / 0.12f);
            else factor = 0.0f;
            break;
        }
        case LightEffect::Torch:
            factor = 0.45f + 0.55f * (0.65f * SmoothNoise01(seed, t * 5.0) + 0.35f * SmoothNoise01(seed + 53u, t * 13.0));
            break;
        case LightEffect::Welder:
        {
            const float32 burst = Hash01(seed, static_cast<int64>(std::floor(t * 3.0)));
            factor = (burst > 0.5f) ? Hash01(seed + 13u, static_cast<int64>(std::floor(t * 45.0))) : 0.05f;
            break;
        }
        case LightEffect::FadeInOut:
            factor = SmoothWave01(t * 0.25);
            break;
    }

    factor = std::clamp(factor, 0.0f, 1.0f);
    return minVal + (1.0f - minVal) * factor;
}

const std::vector<LightPreset>& GetLightPresets()
{
    static const std::vector<LightPreset> kPresets = {
        {"candle", "Candle Light", LightEffect::Candle, 1.0f, 0.45f, {1.0f, 0.72f, 0.35f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 5.0f, 1.5f},
        {"fire", "Campfire", LightEffect::Fire, 1.1f, 0.35f, {1.0f, 0.52f, 0.18f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 10.0f, 2.5f},
        {"torch", "Wall Torch", LightEffect::Torch, 1.0f, 0.5f, {1.0f, 0.65f, 0.28f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 8.0f, 2.0f},
        {"strobe", "Strobe", LightEffect::Strobe, 1.0f, 0.0f, {1.0f, 1.0f, 1.0f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 12.0f, 3.0f},
        {"fluorescent", "Faulty Fluorescent", LightEffect::Fluorescent, 1.0f, 0.15f, {0.82f, 0.94f, 1.0f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 9.0f, 1.8f},
        {"lightning", "Lightning Flash", LightEffect::Lightning, 1.0f, 0.0f, {0.78f, 0.88f, 1.0f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 40.0f, 5.0f},
        {"emergency", "Emergency Beacon", LightEffect::Emergency, 1.2f, 0.1f, {1.0f, 0.12f, 0.08f, 1.0f}, LightPattern::Rotor, 1.5f, 2.0f, 14.0f, 3.0f},
        {"police_blue", "Police Blue", LightEffect::Emergency, 1.6f, 0.05f, {0.1f, 0.35f, 1.0f, 1.0f}, LightPattern::Rotor, 2.0f, 2.0f, 14.0f, 3.0f},
        {"amber_warning", "Amber Warning", LightEffect::Pulse, 1.2f, 0.15f, {1.0f, 0.65f, 0.05f, 1.0f}, LightPattern::Rotor, 1.2f, 1.0f, 12.0f, 2.5f},
        {"heartbeat", "Heartbeat Pulse", LightEffect::Heartbeat, 1.0f, 0.1f, {1.0f, 0.15f, 0.15f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 8.0f, 2.0f},
        {"welder", "Arc Welder", LightEffect::Welder, 1.0f, 0.05f, {0.72f, 0.88f, 1.0f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 10.0f, 4.0f},
        {"disco", "Disco Ball", LightEffect::None, 1.0f, 1.0f, {1.0f, 0.9f, 1.0f, 1.0f}, LightPattern::Disco, 0.8f, 6.0f, 16.0f, 2.5f},
        {"water_shimmer", "Water Shimmer", LightEffect::None, 1.0f, 1.0f, {0.45f, 0.85f, 1.0f, 1.0f}, LightPattern::WaterShimmer, 1.0f, 3.0f, 15.0f, 2.0f},
        {"caustics", "Pool Caustics", LightEffect::None, 1.0f, 1.0f, {0.5f, 0.92f, 1.0f, 1.0f}, LightPattern::Caustics, 0.9f, 4.0f, 14.0f, 2.2f},
        {"wave", "Rolling Wave", LightEffect::None, 1.0f, 1.0f, {0.6f, 0.8f, 1.0f, 1.0f}, LightPattern::Wave, 1.0f, 2.0f, 12.0f, 1.8f},
        {"scanline", "Security Scanline", LightEffect::None, 1.0f, 1.0f, {0.2f, 1.0f, 0.4f, 1.0f}, LightPattern::Scanline, 1.2f, 4.0f, 10.0f, 2.0f},
        {"blinds", "Venetian Blinds", LightEffect::None, 1.0f, 1.0f, {1.0f, 0.93f, 0.8f, 1.0f}, LightPattern::Blinds, 0.1f, 6.0f, 12.0f, 1.6f},
        {"grid", "Tech Grid", LightEffect::None, 1.0f, 1.0f, {0.2f, 0.85f, 1.0f, 1.0f}, LightPattern::Grid, 0.4f, 5.0f, 12.0f, 1.8f},
        {"flicker_lamp", "Flickering Lamp", LightEffect::Flicker, 0.4f, 0.3f, {1.0f, 0.88f, 0.68f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 8.0f, 1.4f},
        {"soft_pulse", "Soft Breathing", LightEffect::FadeInOut, 0.8f, 0.25f, {0.85f, 0.92f, 1.0f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 10.0f, 1.2f},
        {"random_spark", "Random Spark", LightEffect::Random, 0.8f, 0.1f, {1.0f, 0.82f, 0.45f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 6.0f, 2.0f},
        {"rotor_white", "Lighthouse Beam", LightEffect::None, 1.0f, 1.0f, {1.0f, 0.98f, 0.9f, 1.0f}, LightPattern::Rotor, 0.5f, 1.0f, 35.0f, 4.0f},
        {"neon_pulse", "Neon Sign Pulse", LightEffect::Pulse, 1.4f, 0.4f, {1.0f, 0.2f, 0.75f, 1.0f}, LightPattern::None, 1.0f, 1.0f, 8.0f, 2.2f},
    };
    return kPresets;
}

const LightPreset* FindLightPreset(std::string_view id)
{
    for (const auto& preset : GetLightPresets())
    {
        if (id == preset.Id)
            return &preset;
    }
    return nullptr;
}

float32 EvaluateLightPattern(LightPattern pattern,
                             float32 timeSeconds,
                             float32 speed,
                             float32 frequency,
                             const LightPatternFrame& frame,
                             const Mathematics::Vector3& worldPos)
{
    if (pattern == LightPattern::None)
        return 1.0f;

    const Mathematics::Vector3 rel = worldPos - frame.Position;
    const float32 dist = rel.Length();
    if (dist <= 1e-5f)
        return 1.0f;

    const Mathematics::Vector3 dir = rel * (1.0f / dist);
    const float32 phase = timeSeconds * speed;
    const float32 freq = std::max(0.1f, frequency);

    switch (pattern)
    {
        case LightPattern::None:
            return 1.0f;
        case LightPattern::Rotor:
        {
            const float32 ang = std::atan2(dir.x, dir.z) + phase * 2.0f;
            return std::clamp(0.5f + 0.5f * std::cos(ang * freq), 0.0f, 1.0f);
        }
        case LightPattern::Wave:
            return std::clamp(0.5f + 0.5f * std::sin(dist * freq - phase * 3.0f), 0.0f, 1.0f);
        case LightPattern::Disco:
        {
            const float32 a = std::sin(dir.x * freq * 3.0f + phase * 2.0f);
            const float32 b = std::sin(dir.y * freq * 3.0f - phase * 1.7f);
            const float32 c = std::sin(dir.z * freq * 3.0f + phase * 1.3f);
            return std::clamp((a * b * c) > 0.15f ? 1.0f : 0.15f, 0.0f, 1.0f);
        }
        case LightPattern::WaterShimmer:
        {
            const float32 w = std::sin(rel.x * freq + phase * 1.8f) * std::cos(rel.z * freq - phase * 1.4f);
            return std::clamp(0.65f + 0.35f * w, 0.0f, 1.0f);
        }
        case LightPattern::Caustics:
        {
            const float32 c1 = std::sin(rel.x * freq * 1.7f + phase);
            const float32 c2 = std::sin(rel.z * freq * 1.9f - phase * 1.2f);
            return std::clamp(std::pow(std::fabs(c1 + c2) * 0.5f, 1.5f), 0.0f, 1.0f);
        }
        case LightPattern::Scanline:
            return std::clamp(0.5f + 0.5f * std::sin(rel.y * freq * 4.0f - phase * 4.0f), 0.1f, 1.0f);
        case LightPattern::Blinds:
            return (std::sin(rel.y * freq * 5.0f + phase) > 0.0f) ? 1.0f : 0.15f;
        case LightPattern::Grid:
        {
            const float32 gx = std::fabs(std::sin(rel.x * freq * 2.0f + phase));
            const float32 gz = std::fabs(std::sin(rel.z * freq * 2.0f + phase));
            return (gx > 0.9f || gz > 0.9f) ? 1.0f : 0.2f;
        }
    }
    return 1.0f;
}

std::vector<uint8> MixedLightBakeData::SerializeBinary() const
{
    const size_t headerSize = 4u + 8u + 4u + 4u;
    std::vector<uint8> bytes(headerSize + Samples.size() * sizeof(MixedLightSample), 0u);
    uint8* ptr = bytes.data();
    const uint32 ver = kFormatVersion;
    const uint32 sampleCount = static_cast<uint32>(Samples.size());
    std::memcpy(ptr, &ver, 4); ptr += 4;
    std::memcpy(ptr, &SceneStateHash, 8); ptr += 8;
    std::memcpy(ptr, &LightCount, 4); ptr += 4;
    std::memcpy(ptr, &sampleCount, 4); ptr += 4;
    if (!Samples.empty())
        std::memcpy(ptr, Samples.data(), Samples.size() * sizeof(MixedLightSample));
    return bytes;
}

bool MixedLightBakeData::DeserializeBinary(const std::vector<uint8>& bytes, MixedLightBakeData& outData)
{
    const size_t headerSize = 4u + 8u + 4u + 4u;
    if (bytes.size() < headerSize)
        return false;
    const uint8* ptr = bytes.data();
    uint32 ver = 0;
    uint32 sampleCount = 0;
    MixedLightBakeData parsed{};
    std::memcpy(&ver, ptr, 4); ptr += 4;
    if (ver != kFormatVersion)
        return false;
    std::memcpy(&parsed.SceneStateHash, ptr, 8); ptr += 8;
    std::memcpy(&parsed.LightCount, ptr, 4); ptr += 4;
    std::memcpy(&sampleCount, ptr, 4); ptr += 4;
    const size_t expected = headerSize + static_cast<size_t>(sampleCount) * sizeof(MixedLightSample);
    if (bytes.size() != expected)
        return false;
    parsed.Samples.resize(sampleCount);
    if (sampleCount > 0)
        std::memcpy(parsed.Samples.data(), ptr, static_cast<size_t>(sampleCount) * sizeof(MixedLightSample));
    outData = std::move(parsed);
    return true;
}

} // namespace GameEngine::Rendering::DynamicLighting
