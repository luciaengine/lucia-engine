#include "Rendering/RayTracing/RTReflectionsSettings.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{
namespace
{

constexpr float32 kInv24BitScale = 1.0f / 16777216.0f;
constexpr float32 kMinDirectionalAlbedo = 1.0e-3f;
constexpr float32 kMinThresholdSpan = 1.0e-4f;

uint32 BitReverse32(uint32 value)
{
    value = (value << 16u) | (value >> 16u);
    value = ((value & 0x55555555u) << 1u) | ((value & 0xAAAAAAAAu) >> 1u);
    value = ((value & 0x33333333u) << 2u) | ((value & 0xCCCCCCCCu) >> 2u);
    value = ((value & 0x0F0F0F0Fu) << 4u) | ((value & 0xF0F0F0F0u) >> 4u);
    value = ((value & 0x00FF00FFu) << 8u) | ((value & 0xFF00FF00u) >> 8u);
    return value;
}

uint32 LaineKarrasPermutation(uint32 value, uint32 seed)
{
    value += seed;
    value ^= value * 0x6c50b47cu;
    value ^= value * 0xb82f1e52u;
    value ^= value * 0xc7afe638u;
    value ^= value * 0x8d22f6e6u;
    return value;
}

uint32 NestedUniformScramble(uint32 value, uint32 seed)
{
    value = BitReverse32(value);
    value = LaineKarrasPermutation(value, seed);
    return BitReverse32(value);
}

uint32 SobolDimension1(uint32 index)
{
    uint32 result = 0u;
    uint32 direction = 0x80000000u;
    for (uint32 bits = index; bits != 0u; bits >>= 1u)
    {
        if ((bits & 1u) != 0u)
        {
            result ^= direction;
        }
        direction ^= direction >> 1u;
    }
    return result;
}

} // namespace

ReflectionMode ResolveEffectiveReflectionMode(ReflectionMode requested, bool deviceSupportsRayTracing)
{
    if (!deviceSupportsRayTracing &&
        (requested == ReflectionMode::RayTraced || requested == ReflectionMode::Hybrid))
    {
        return ReflectionMode::ScreenSpace;
    }
    return requested;
}

bool ShouldTraceReflectionRay(float32 roughness, const RTReflectionsConfig& config)
{
    return roughness <= Math::Clamp01(config.RoughnessCutoff);
}

Mathematics::Vector3 SampleGGXVndfReflectionDir(const Mathematics::Vector3& viewDirWS,
                                               const Mathematics::Vector3& normalWS,
                                               float32 roughness,
                                               float32 u1,
                                               float32 u2)
{
    const Mathematics::Vector3 N = normalWS.NormalizeOr({0.0f, 1.0f, 0.0f});
    const Mathematics::Vector3 V = viewDirWS.NormalizeOr(N);
    const float32 alpha = std::max(roughness * roughness, 1.0e-3f);

    const Mathematics::Vector3 ref =
        (std::abs(N.y) < 0.99f) ? Mathematics::Vector3{0.0f, 1.0f, 0.0f} : Mathematics::Vector3{1.0f, 0.0f, 0.0f};
    const Mathematics::Vector3 T = Mathematics::Vector3::Cross(ref, N).NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 B = Mathematics::Vector3::Cross(N, T).NormalizeOr({0.0f, 0.0f, 1.0f});

    // Transform view vector into tangent frame where N = +Z
    const Mathematics::Vector3 Vlocal(
        Mathematics::Vector3::Dot(V, T),
        Mathematics::Vector3::Dot(V, B),
        std::max(Mathematics::Vector3::Dot(V, N), 1.0e-4f));

    // Stretch view vector for anisotropic/isotropic GGX ellipsoid
    const Mathematics::Vector3 Vh = Mathematics::Vector3(alpha * Vlocal.x, alpha * Vlocal.y, Vlocal.z).Normalize();

    const float32 lensq = Vh.x * Vh.x + Vh.y * Vh.y;
    const Mathematics::Vector3 T1 =
        (lensq > 0.0f) ? Mathematics::Vector3(-Vh.y, Vh.x, 0.0f) * (1.0f / std::sqrt(lensq))
                       : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Vector3 T2 = Mathematics::Vector3::Cross(Vh, T1);

    const float32 r = std::sqrt(std::clamp(u1, 1.0e-6f, 0.999999f));
    const float32 phi = 2.0f * std::numbers::pi_v<float32> * Math::Clamp01(u2);
    const float32 t1 = r * std::cos(phi);
    float32 t2 = r * std::sin(phi);
    const float32 s = 0.5f * (1.0f + Vh.z);
    t2 = (1.0f - s) * std::sqrt(std::max(0.0f, 1.0f - t1 * t1)) + s * t2;

    const Mathematics::Vector3 Nh =
        T1 * t1 + T2 * t2 + Vh * std::sqrt(std::max(0.0f, 1.0f - t1 * t1 - t2 * t2));
    const Mathematics::Vector3 Hlocal =
        Mathematics::Vector3(alpha * Nh.x, alpha * Nh.y, std::max(0.0f, Nh.z)).Normalize();

    const Mathematics::Vector3 H = (T * Hlocal.x + B * Hlocal.y + N * Hlocal.z).Normalize();
    const float32 vDotH = Mathematics::Vector3::Dot(V, H);
    const Mathematics::Vector3 L = (H * (2.0f * vDotH) - V).Normalize();

    // If grazing sample dips beneath geometric normal, mirror reflection over N cleanly.
    if (Mathematics::Vector3::Dot(L, N) <= 0.0f)
    {
        const float32 vDotN = Mathematics::Vector3::Dot(V, N);
        return (N * (2.0f * vDotN) - V).Normalize();
    }
    return L;
}

Mathematics::Vector2 SampleOwenSobol2D(uint32 index, uint32 seed)
{
    const uint32 dim0 = BitReverse32(index);
    const uint32 dim1 = SobolDimension1(index);
    const uint64 dimSeeds = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, seed);
    const uint32 x = NestedUniformScramble(dim0, static_cast<uint32>(dimSeeds));
    const uint32 y = NestedUniformScramble(dim1, static_cast<uint32>(dimSeeds >> 32u));
    return Mathematics::Vector2(
        static_cast<float32>(x >> 8u) * kInv24BitScale,
        static_cast<float32>(y >> 8u) * kInv24BitScale);
}

uint32 SelectAdaptiveReflectionRayCount(float32 roughness,
                                        float32 depthEdgeFactor,
                                        uint32 frameSamples,
                                        const RTReflectionsAdaptiveConfig& config)
{
    const uint32 minCount = std::max(1u, config.MinSamples);
    const uint32 maxCount = std::max(minCount, config.MaxSamples);
    if (!std::isfinite(roughness) || !std::isfinite(depthEdgeFactor))
    {
        return std::clamp(std::max(frameSamples, 1u), minCount, maxCount);
    }

    const float32 clampedRough = Math::Clamp01(roughness);
    const float32 clampedEdge = Math::Clamp01(depthEdgeFactor);
    const float32 low = Math::Clamp01(config.LowRoughnessThreshold);
    const float32 high = std::max(low + kMinThresholdSpan, Math::Clamp01(config.HighRoughnessThreshold));
    const float32 roughT = Math::Clamp01((clampedRough - low) / (high - low));

    const float32 floorCount = static_cast<float32>(std::clamp(std::max(frameSamples, 1u), minCount, maxCount));
    const float32 targetMax = static_cast<float32>(maxCount);
    float32 adaptive = Math::Lerp(floorCount, targetMax, roughT);
    if (clampedRough <= low)
    {
        adaptive = static_cast<float32>(minCount);
    }

    const float32 edgeThreshold = Math::Clamp01(config.EdgeBoostThreshold);
    if (clampedEdge >= edgeThreshold && maxCount > minCount)
    {
        const float32 edgeSpan = std::max(kMinThresholdSpan, 1.0f - edgeThreshold);
        const float32 edgeT = Math::Clamp01((clampedEdge - edgeThreshold) / edgeSpan);
        adaptive += edgeT * static_cast<float32>(maxCount - minCount) * 0.5f;
    }

    const uint32 rounded = static_cast<uint32>(std::lround(adaptive));
    return std::clamp(rounded, minCount, maxCount);
}

bool CanReuseScreenSpaceHit(bool screenHitValid,
                            float32 screenConfidence,
                            float32 minConfidence,
                            float32 roughness,
                            float32 maxReuseRoughness)
{
    if (!screenHitValid)
    {
        return false;
    }
    if (!std::isfinite(screenConfidence) || !std::isfinite(minConfidence) ||
        !std::isfinite(roughness) || !std::isfinite(maxReuseRoughness))
    {
        return false;
    }
    const float32 clampedMinConfidence = Math::Clamp01(minConfidence);
    const float32 clampedRough = Math::Clamp01(roughness);
    const float32 clampedMaxRough = Math::Clamp01(maxReuseRoughness);
    return screenConfidence > 0.0f &&
           screenConfidence >= clampedMinConfidence &&
           clampedRough <= clampedMaxRough;
}

float32 EvaluateDielectricMultiScatterAlbedo(float32 f0,
                                             float32 directionalAlbedo,
                                             float32 roughness)
{
    if (!std::isfinite(f0) || !std::isfinite(directionalAlbedo) || !std::isfinite(roughness))
    {
        return 1.0f;
    }
    const float32 clampedF0 = Math::Clamp01(f0);
    const float32 clampedE = std::clamp(directionalAlbedo, kMinDirectionalAlbedo, 1.0f);
    const float32 roughWeight = Math::Clamp01(roughness);
    const float32 compensation = 1.0f + clampedF0 * (1.0f / clampedE - 1.0f);
    const float32 blended = Math::Lerp(1.0f, compensation, roughWeight * roughWeight);
    return std::clamp(blended, 1.0f, 1.0f / clampedE);
}

} // namespace Rendering
} // namespace GameEngine
