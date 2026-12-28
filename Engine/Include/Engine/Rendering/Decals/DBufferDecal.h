#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace GameEngine::Engine::Renderer
{

/// Bitmask controlling which pre-lighting DBuffer channels a decal modifies.
enum class DecalChannelMask : uint32_t
{
    None = 0u,
    Albedo = 1u << 0u,
    Normal = 1u << 1u,
    RoughnessMetallicAO = 1u << 2u,
    Emissive = 1u << 3u,
    All = Albedo | Normal | RoughnessMetallicAO | Emissive,
};

constexpr DecalChannelMask operator|(DecalChannelMask a, DecalChannelMask b)
{
    return static_cast<DecalChannelMask>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

constexpr DecalChannelMask operator&(DecalChannelMask a, DecalChannelMask b)
{
    return static_cast<DecalChannelMask>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

constexpr DecalChannelMask& operator|=(DecalChannelMask& a, DecalChannelMask b)
{
    a = a | b;
    return a;
}

constexpr bool HasDecalChannel(DecalChannelMask mask, DecalChannelMask bit)
{
    return (static_cast<uint32_t>(mask) & static_cast<uint32_t>(bit)) != 0u;
}

/// Explicit decal compositing blend mode stored in the low nibble of the GPU flags lane.
enum class DecalBlendMode : uint32_t
{
    Alpha = 0u,
    Multiply = 1u,
    Additive = 2u,
    Stain = 3u,
};

/// Sort tie-breaker priority for decals sharing the same authored SortOrder.
constexpr uint32_t DecalBlendSortPriority(DecalBlendMode mode)
{
    switch (mode)
    {
    case DecalBlendMode::Alpha:
        return 0u;
    case DecalBlendMode::Multiply:
        return 1u;
    case DecalBlendMode::Stain:
        return 2u;
    case DecalBlendMode::Additive:
        return 3u;
    default:
        return 0u;
    }
}

/// Packs blend mode (bits 0..3) and channel mask (bits 4..7) into an integer-exact float.
/// Legacy callers passing raw 0.0 / 1.0 / 2.0 keep bits 4..7 as zero, which decodes as All channels.
constexpr uint32_t PackDecalModeAndMask(DecalBlendMode mode, DecalChannelMask channels)
{
    const uint32_t modeBits = static_cast<uint32_t>(mode) & 0x0Fu;
    const uint32_t maskBits = static_cast<uint32_t>(channels) & 0x0Fu;
    return modeBits | (maskBits << 4u);
}

constexpr float PackDecalModeAndMaskFloat(DecalBlendMode mode, DecalChannelMask channels)
{
    return static_cast<float>(PackDecalModeAndMask(mode, channels));
}

constexpr DecalBlendMode UnpackDecalBlendMode(uint32_t packed)
{
    const uint32_t raw = packed & 0x0Fu;
    return (raw <= static_cast<uint32_t>(DecalBlendMode::Stain))
        ? static_cast<DecalBlendMode>(raw)
        : DecalBlendMode::Alpha;
}

constexpr DecalChannelMask UnpackDecalChannelMask(uint32_t packed)
{
    const uint32_t maskBits = (packed >> 4u) & 0x0Fu;
    // Zero upper nibble preserves backward compatibility for legacy records encoding only blend mode.
    return (maskBits == 0u) ? DecalChannelMask::All : static_cast<DecalChannelMask>(maskBits);
}

constexpr uint32_t UnpackDecalFlagsFromFloat(float encoded)
{
    if (!(encoded > 0.0f))
        return 0u;
    const float rounded = (encoded < 255.0f) ? encoded + 0.5f : 255.0f;
    return static_cast<uint32_t>(rounded);
}

/// Packs four normalized [0..1] floats into a little-endian RGBA8 UNORM uint32_t.
inline uint32_t PackDBufferRGBA8(const Mathematics::Vector4& value)
{
    const auto toByte = [](float c) -> uint32_t
    {
        return static_cast<uint32_t>(std::lround(Math::Clamp01(c) * 255.0f));
    };
    return (toByte(value.x)) | (toByte(value.y) << 8u) | (toByte(value.z) << 16u) | (toByte(value.w) << 24u);
}

inline Mathematics::Vector4 UnpackDBufferRGBA8(uint32_t packed)
{
    constexpr float kInv255 = 1.0f / 255.0f;
    return Mathematics::Vector4(
        static_cast<float>(packed & 0xFFu) * kInv255,
        static_cast<float>((packed >> 8u) & 0xFFu) * kInv255,
        static_cast<float>((packed >> 16u) & 0xFFu) * kInv255,
        static_cast<float>((packed >> 24u) & 0xFFu) * kInv255);
}

/// DBuffer A packing: linear RGB albedo + coverage alpha.
inline Mathematics::Vector4 PackDBufferAlbedo(const Mathematics::Vector3& albedo, float alpha)
{
    return Mathematics::Vector4(
        std::max(albedo.x, 0.0f),
        std::max(albedo.y, 0.0f),
        std::max(albedo.z, 0.0f),
        Math::Clamp01(alpha));
}

inline Mathematics::Vector3 UnpackDBufferAlbedo(const Mathematics::Vector4& packed, float& outAlpha)
{
    outAlpha = Math::Clamp01(packed.w);
    return Mathematics::Vector3(
        std::max(packed.x, 0.0f),
        std::max(packed.y, 0.0f),
        std::max(packed.z, 0.0f));
}

/// DBuffer B packing: unit world/surface normal mapped [-1, 1] -> [0, 1] + coverage alpha.
inline Mathematics::Vector4 PackDBufferNormal(const Mathematics::Vector3& normal, float alpha)
{
    const Mathematics::Vector3 unit = normal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    return Mathematics::Vector4(
        Math::Clamp01(unit.x * 0.5f + 0.5f),
        Math::Clamp01(unit.y * 0.5f + 0.5f),
        Math::Clamp01(unit.z * 0.5f + 0.5f),
        Math::Clamp01(alpha));
}

inline Mathematics::Vector3 UnpackDBufferNormal(const Mathematics::Vector4& packed, float& outAlpha)
{
    outAlpha = Math::Clamp01(packed.w);
    const Mathematics::Vector3 decoded(
        packed.x * 2.0f - 1.0f,
        packed.y * 2.0f - 1.0f,
        packed.z * 2.0f - 1.0f);
    return decoded.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

/// DBuffer C packing: R = roughness, G = metallic, B = ambient occlusion, A = coverage alpha.
inline Mathematics::Vector4 PackDBufferOrm(float roughness, float metallic, float ao, float alpha)
{
    return Mathematics::Vector4(
        Math::Clamp01(roughness),
        Math::Clamp01(metallic),
        Math::Clamp01(ao),
        Math::Clamp01(alpha));
}

inline void UnpackDBufferOrm(
    const Mathematics::Vector4& packed,
    float& outRoughness,
    float& outMetallic,
    float& outAo,
    float& outAlpha)
{
    outRoughness = Math::Clamp01(packed.x);
    outMetallic = Math::Clamp01(packed.y);
    outAo = Math::Clamp01(packed.z);
    outAlpha = Math::Clamp01(packed.w);
}

/// Distance attenuation where @p fadeStartFraction is in [0..1] of @p drawDistance (0 = unlimited).
constexpr float EvaluateDecalDistanceFade(float distance, float drawDistance, float fadeStartFraction)
{
    if (drawDistance <= 0.0f)
        return 1.0f;
    if (distance >= drawDistance)
        return 0.0f;
    const float startDist = Math::Clamp01(fadeStartFraction) * drawDistance;
    if (distance <= startDist)
        return 1.0f;
    const float denom = drawDistance - startDist;
    return (denom > 1.0e-5f) ? Math::Clamp01((drawDistance - distance) / denom) : 0.0f;
}

/// Normal-to-projector angle fade using SmoothStep across [minNdotD, minNdotD + fadeWidth].
inline float EvaluateDecalAngleFade(
    const Mathematics::Vector3& worldNormal,
    const Mathematics::Vector3& decalForward,
    float minNdotD,
    float fadeWidth = 0.15f)
{
    if (minNdotD <= 0.0f)
        return 1.0f;
    const Mathematics::Vector3 n = worldNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 f = decalForward.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const float nDotD = Mathematics::Vector3::Dot(n, f);
    const float endEdge = std::min(minNdotD + std::max(fadeWidth, 1.0e-3f), 1.0f);
    return Math::SmoothStep(minNdotD, endEdge, nDotD);
}

/// OBB unit-cube inward edge feather fade matching visbuffer_decal.comp.
inline float EvaluateDecalEdgeFade(const Mathematics::Vector3& localPos, float edgeFeather)
{
    const float ax = std::abs(localPos.x);
    const float ay = std::abs(localPos.y);
    const float az = std::abs(localPos.z);
    const float maxAxis = std::max(ax, std::max(ay, az));
    if (maxAxis > 0.5f)
        return 0.0f;
    const float feather = std::clamp(edgeFeather, 0.001f, 0.49f);
    return 1.0f - Math::SmoothStep(0.5f - feather, 0.5f, maxAxis);
}

/// Pre-lighting DBuffer GPU decal record mirroring std430/std140 shader layout (160 bytes).
struct alignas(16) DBufferDecalGPU
{
    Mathematics::Matrix4x4 WorldToLocal{};                       // offset 0
    Mathematics::Vector4 AlbedoOpacity{1.0f, 1.0f, 1.0f, 1.0f};  // offset 64: rgb = albedo, a = opacity
    Mathematics::Vector4 NormalAndAo{0.0f, 1.0f, 0.0f, 1.0f};    // offset 80: xyz = surface normal, w = AO
    Mathematics::Vector4 OrmEdgeFade{0.5f, 0.0f, 0.08f, 0.25f};  // offset 96: x=rough, y=metal, z=edgeFeather, w=minNdotD
    Mathematics::Vector4 ForwardFlags{0.0f, 1.0f, 0.0f, 0.0f};   // offset 112: xyz = +Z forward, w = packed mode/mask
    Mathematics::Vector4 EmissiveAndOrder{0.0f, 0.0f, 0.0f, 0.0f}; // offset 128: rgb = emissive, w = sortOrder
    Mathematics::Vector4 FadeAndAngle{0.9f, 0.0f, 0.15f, 1.0f};  // offset 144: x=fadeStart, y=drawDist, z=angWidth, w=distFade
};
static_assert(sizeof(DBufferDecalGPU) == 160u, "DBufferDecalGPU must match std430");
static_assert(offsetof(DBufferDecalGPU, WorldToLocal) == 0u);
static_assert(offsetof(DBufferDecalGPU, AlbedoOpacity) == 64u);
static_assert(offsetof(DBufferDecalGPU, NormalAndAo) == 80u);
static_assert(offsetof(DBufferDecalGPU, OrmEdgeFade) == 96u);
static_assert(offsetof(DBufferDecalGPU, ForwardFlags) == 112u);
static_assert(offsetof(DBufferDecalGPU, EmissiveAndOrder) == 128u);
static_assert(offsetof(DBufferDecalGPU, FadeAndAngle) == 144u);

/// Pre-lighting DBuffer attachment contract for render-graph integration.
struct DBufferContract
{
    static constexpr const char* kAlbedoTargetName = "DBuffer.Albedo";
    static constexpr const char* kNormalTargetName = "DBuffer.Normal";
    static constexpr const char* kOrmTargetName = "DBuffer.ORM";
    static constexpr uint32_t kChannelCount = 3u;

    uint32_t Width = 0u;
    uint32_t Height = 0u;
    DecalChannelMask ActiveChannels = DecalChannelMask::All;
    bool PreLightingPass = true;
};

/// Unpacked surface sample representing the three pre-lighting DBuffer channels + emissive accumulator.
struct DBufferSurfaceSample
{
    Mathematics::Vector3 Albedo{0.5f, 0.5f, 0.5f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float Roughness = 0.5f;
    float Metallic = 0.0f;
    float Ao = 1.0f;
    Mathematics::Vector3 Emissive{0.0f, 0.0f, 0.0f};
};

/// Evaluates channel-masked decal blending onto a DBuffer surface sample (CPU parity with visbuffer_decal.comp).
inline void ApplyDBufferDecalToSample(DBufferSurfaceSample& sample, const DBufferDecalGPU& decal, float weight)
{
    const float w = Math::Clamp01(weight);
    if (w <= 1.0e-4f)
        return;

    const uint32_t flags = UnpackDecalFlagsFromFloat(decal.ForwardFlags.w);
    const DecalBlendMode mode = UnpackDecalBlendMode(flags);
    const DecalChannelMask mask = UnpackDecalChannelMask(flags);
    const Mathematics::Vector3 decalAlbedo(decal.AlbedoOpacity.x, decal.AlbedoOpacity.y, decal.AlbedoOpacity.z);

    if (HasDecalChannel(mask, DecalChannelMask::Albedo))
    {
        switch (mode)
        {
        case DecalBlendMode::Multiply:
            sample.Albedo = Mathematics::Vector3(
                Math::Lerp(sample.Albedo.x, sample.Albedo.x * decalAlbedo.x, w),
                Math::Lerp(sample.Albedo.y, sample.Albedo.y * decalAlbedo.y, w),
                Math::Lerp(sample.Albedo.z, sample.Albedo.z * decalAlbedo.z, w));
            break;
        case DecalBlendMode::Additive:
            sample.Albedo = sample.Albedo + decalAlbedo * w;
            break;
        case DecalBlendMode::Stain:
            sample.Albedo = Mathematics::Vector3(
                Math::Lerp(sample.Albedo.x, sample.Albedo.x * (0.45f + 0.55f * decalAlbedo.x), w),
                Math::Lerp(sample.Albedo.y, sample.Albedo.y * (0.45f + 0.55f * decalAlbedo.y), w),
                Math::Lerp(sample.Albedo.z, sample.Albedo.z * (0.45f + 0.55f * decalAlbedo.z), w));
            break;
        case DecalBlendMode::Alpha:
        default:
            sample.Albedo = Mathematics::Vector3(
                Math::Lerp(sample.Albedo.x, decalAlbedo.x, w),
                Math::Lerp(sample.Albedo.y, decalAlbedo.y, w),
                Math::Lerp(sample.Albedo.z, decalAlbedo.z, w));
            break;
        }
    }

    if (HasDecalChannel(mask, DecalChannelMask::Normal))
    {
        const Mathematics::Vector3 decalN = Mathematics::Vector3(
            decal.NormalAndAo.x, decal.NormalAndAo.y, decal.NormalAndAo.z)
            .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const Mathematics::Vector3 blended(
            Math::Lerp(sample.Normal.x, decalN.x, w),
            Math::Lerp(sample.Normal.y, decalN.y, w),
            Math::Lerp(sample.Normal.z, decalN.z, w));
        sample.Normal = blended.NormalizeOr(sample.Normal);
    }

    if (HasDecalChannel(mask, DecalChannelMask::RoughnessMetallicAO))
    {
        sample.Roughness = Math::Lerp(sample.Roughness, Math::Clamp01(decal.OrmEdgeFade.x), w);
        sample.Metallic = Math::Lerp(sample.Metallic, Math::Clamp01(decal.OrmEdgeFade.y), w);
        sample.Ao = Math::Lerp(sample.Ao, Math::Clamp01(decal.NormalAndAo.w), w);
    }

    if (HasDecalChannel(mask, DecalChannelMask::Emissive))
    {
        const Mathematics::Vector3 emissive(
            decal.EmissiveAndOrder.x, decal.EmissiveAndOrder.y, decal.EmissiveAndOrder.z);
        sample.Emissive = sample.Emissive + emissive * w;
    }
}

/// Stable sort by authored SortOrder ascending (higher draws over lower), breaking ties by blend-mode priority.
inline void SortDBufferDecals(std::span<DBufferDecalGPU> decals)
{
    std::stable_sort(decals.begin(), decals.end(), [](const DBufferDecalGPU& a, const DBufferDecalGPU& b)
    {
        if (a.EmissiveAndOrder.w != b.EmissiveAndOrder.w)
            return a.EmissiveAndOrder.w < b.EmissiveAndOrder.w;
        const uint32_t prioA = DecalBlendSortPriority(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(a.ForwardFlags.w)));
        const uint32_t prioB = DecalBlendSortPriority(UnpackDecalBlendMode(UnpackDecalFlagsFromFloat(b.ForwardFlags.w)));
        return prioA < prioB;
    });
}

} // namespace GameEngine::Engine::Renderer
