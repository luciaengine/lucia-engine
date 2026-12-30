// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Light effects, presets, and patterns adapted from Dynamic Lighting by Henry de Jongh
// (https://github.com/Henry00IS/DynamicLighting, MIT) and Arakuma-Studio/JasperEngine.

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Rendering::DynamicLighting
{

enum class LightEffect : uint8
{
    None = 0,
    Flicker,
    Pulse,
    Strobe,
    Candle,
    Fire,
    Fluorescent,
    Lightning,
    Random,
    Emergency,
    Heartbeat,
    Torch,
    Welder,
    FadeInOut,
};

enum class LightPattern : uint8
{
    None = 0,
    Rotor,
    Wave,
    Disco,
    WaterShimmer,
    Caustics,
    Scanline,
    Blinds,
    Grid,
};

struct LightEffectParams
{
    float32 Speed = 1.0f;
    float32 Minimum = 0.25f;
    float32 Phase = 0.0f;
    float32 RateHz = 30.0f;
};

struct LightPreset
{
    const char* Id = "";
    const char* Name = "";
    LightEffect Effect = LightEffect::None;
    float32 EffectSpeed = 1.0f;
    float32 EffectMinimum = 0.25f;
    ColorSRGB Color{1.0f, 1.0f, 1.0f, 1.0f};
    LightPattern Pattern = LightPattern::None;
    float32 PatternSpeed = 1.0f;
    float32 PatternFrequency = 1.0f;
    float32 Range = 10.0f;
    float32 Intensity = 1.0f;
};

struct LightPatternFrame
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f}; // LH +Z forward
    Mathematics::Vector3 Up{0.0f, 1.0f, 0.0f};
    float32 Range = 10.0f;
};

struct MixedLightSample
{
    uint32 LightId = 0;
    uint32 TexelIndex = 0;
    float32 ShadowMask = 1.0f;       // [0, 1] baked static visibility
    ColorLinear BounceRadiance{};    // 1-bounce diffuse scaled at runtime by light's live color/intensity
};

/// Stores CPU ray-traced static shadow masks and 1-bounce diffuse per Mixed light.
struct MixedLightBakeData
{
    static constexpr uint32 kFormatVersion = 1;

    uint64 SceneStateHash = 0;
    uint32 LightCount = 0;
    std::vector<MixedLightSample> Samples;

    bool IsStale(uint64 currentSceneStateHash) const { return SceneStateHash != currentSceneStateHash; }
    std::vector<uint8> SerializeBinary() const;
    static bool DeserializeBinary(const std::vector<uint8>& bytes, MixedLightBakeData& outData);
};

/// Pure closed-form animated light intensity multiplier in [Minimum, 1.0] (no frame history, no libm sin/cos/pow).
float32 EvaluateLightEffect(LightEffect effect,
                            const LightEffectParams& params,
                            uint32 seed,
                            float64 seconds);

/// Derives a deterministic non-zero seed from an entity id when authored seed is 0.
uint32 ResolveLightEffectSeed(uint32 authoredSeed, uint64 entityId);

/// Evaluates all 23 built-in Dynamic Lighting presets.
const std::vector<LightPreset>& GetLightPresets();
const LightPreset* FindLightPreset(std::string_view id);

/// Evaluates the CPU reference factor in [0, 1] matching `Shaders/Includes/light_patterns.glsl`.
float32 EvaluateLightPattern(LightPattern pattern,
                             float32 timeSeconds,
                             float32 speed,
                             float32 frequency,
                             const LightPatternFrame& frame,
                             const Mathematics::Vector3& worldPos);

/// Computes one baked shadow-mask + 1-bounce diffuse sample using a caller-supplied occlusion query callback.
template <typename OccludedFn>
MixedLightSample BakeMixedLightSample(uint32 lightId,
                                      uint32 texelIndex,
                                      const Mathematics::Vector3& lightPos,
                                      const Mathematics::Vector3& surfacePos,
                                      const Mathematics::Vector3& surfaceNormal,
                                      const ColorLinear& surfaceAlbedo,
                                      OccludedFn&& isOccluded)
{
    MixedLightSample sample{};
    sample.LightId = lightId;
    sample.TexelIndex = texelIndex;
    const Mathematics::Vector3 toLight = lightPos - surfacePos;
    const float32 dist = toLight.Length();
    if (dist <= 1e-4f)
    {
        sample.ShadowMask = 1.0f;
        return sample;
    }
    const Mathematics::Vector3 dir = toLight * (1.0f / dist);
    const float32 ndl = Mathematics::Vector3::Dot(surfaceNormal.NormalizeOr(Mathematics::Vector3(0, 1, 0)), dir);
    if (ndl <= 0.0f)
    {
        sample.ShadowMask = 0.0f;
        return sample;
    }
    const bool blocked = isOccluded(surfacePos + surfaceNormal * 0.01f, dir, dist - 0.02f);
    sample.ShadowMask = blocked ? 0.0f : 1.0f;
    if (!blocked)
    {
        // Lambertian 1-bounce proxy scaled at runtime by the light's live color and intensity.
        const float32 invAtten = 1.0f / (1.0f + dist * dist * 0.25f);
        const float32 bounce = (ndl * invAtten) * 0.31830988f; // 1/pi
        sample.BounceRadiance = ColorLinear{
            surfaceAlbedo.r * bounce,
            surfaceAlbedo.g * bounce,
            surfaceAlbedo.b * bounce,
            1.0f,
        };
    }
    return sample;
}

} // namespace GameEngine::Rendering::DynamicLighting
