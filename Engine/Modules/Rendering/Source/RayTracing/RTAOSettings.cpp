#include "Rendering/RayTracing/RTAOSettings.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{
namespace
{

uint32 HashUint(uint32 x)
{
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

float32 UniformFromHash(uint32 h)
{
    return static_cast<float32>(h & 0x00FFFFFFu) / static_cast<float32>(0x01000000u);
}

} // namespace

EffectiveAOMode ResolveEffectiveAOMode(uint32 requestedMode, bool deviceSupportsRayTracing)
{
    if (requestedMode == static_cast<uint32>(EffectiveAOMode::RayTraced) && deviceSupportsRayTracing)
    {
        return EffectiveAOMode::RayTraced;
    }
    return EffectiveAOMode::GTAO;
}

std::vector<Mathematics::Vector3> GenerateCosineHemisphereSamples(const Mathematics::Vector3& normalWS,
                                                                  uint32 sampleCount,
                                                                  uint32 frameSeed)
{
    std::vector<Mathematics::Vector3> samples;
    const uint32 count = std::clamp(sampleCount, 1u, 64u);
    samples.reserve(count);

    const Mathematics::Vector3 N = normalWS.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 ref =
        (std::abs(N.y) < 0.99f) ? Mathematics::Vector3{0.0f, 1.0f, 0.0f} : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 T = Mathematics::Vector3::Cross(ref, N).NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 B = Mathematics::Vector3::Cross(N, T).NormalizeOr({0.0f, 0.0f, 1.0f});

    constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;
    for (uint32 i = 0; i < count; ++i)
    {
        const float32 u1 = std::clamp(UniformFromHash(HashUint(frameSeed * 97u + i * 193u + 1u)), 1.0e-5f, 0.99999f);
        const float32 u2 = UniformFromHash(HashUint(frameSeed * 389u + i * 769u + 17u));
        const float32 phi = kTwoPi * u2;
        const float32 r = std::sqrt(u1);
        const float32 lx = r * std::cos(phi);
        const float32 ly = r * std::sin(phi);
        const float32 lz = std::sqrt(std::max(0.0f, 1.0f - u1));

        samples.push_back((T * lx + B * ly + N * lz).Normalize());
    }
    return samples;
}

float32 ComputeRTAOVisibility(std::span<const float32> hitDistances,
                              float32 maxRadiusMeters,
                              float32 intensity)
{
    if (hitDistances.empty() || maxRadiusMeters <= 1.0e-5f)
    {
        return 1.0f;
    }

    float32 occlusionSum = 0.0f;
    for (float32 d : hitDistances)
    {
        if (d >= 0.0f && d < maxRadiusMeters)
        {
            const float32 ratio = d / maxRadiusMeters;
            occlusionSum += std::max(0.0f, 1.0f - ratio * ratio);
        }
    }
    const float32 visibility = Math::Clamp01(1.0f - (occlusionSum / static_cast<float32>(hitDistances.size())));
    return std::pow(visibility, std::max(intensity, 0.0f));
}

} // namespace Rendering
} // namespace GameEngine
