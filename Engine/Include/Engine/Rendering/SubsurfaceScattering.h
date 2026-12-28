#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector4.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Built-in multi-profile subsurface scattering preset identifiers.
enum class SubsurfaceProfileId : uint32_t
{
    HumanSkin = 0u,
    ThinEarCartilage = 1u,
    WarmWax = 2u,
    Marble = 3u,
    BotanicalFoliage = 4u,
    Jade = 5u,
    Count = 6u,
};

inline constexpr size_t kSubsurfaceProfileCount = static_cast<size_t>(SubsurfaceProfileId::Count);

/// Maximum inverse surface radius (1 / m) mapped to the top row of the pre-integrated SSS LUT.
inline constexpr float kSubsurfaceLutMaxCurvature = 40.0f;

/// Dual-lobe specular parameters pairing a base dielectric lobe with a sharper oil/sheen lobe.
struct SubsurfaceDualLobeSpecular
{
    float PrimaryRoughness = 0.35f;
    float PrimaryF0 = 0.028f;
    float SecondaryRoughness = 0.14f;
    float SecondaryF0 = 0.045f;
    float SecondaryMix = 0.15f;

    /// Weighted effective F0 at normal incidence across both specular lobes.
    constexpr float EvaluateEffectiveF0() const
    {
        const float w = Math::Clamp01(SecondaryMix);
        return Math::Lerp(PrimaryF0, SecondaryF0, w);
    }

    /// Evaluates the blended GGX normal distribution across primary and secondary lobes.
    float EvaluateDualLobeGgx(float nDotH) const
    {
        constexpr float kPi = 3.14159265359f;
        const float nh = Math::Clamp01(nDotH);
        const auto ggx = [nh](float roughness)
        {
            const float r = std::max(roughness, 0.005f);
            const float a = r * r;
            const float a2 = a * a;
            const float d = (nh * nh) * (a2 - 1.0f) + 1.0f;
            return a2 / std::max(kPi * d * d, 1.0e-6f);
        };
        const float w = Math::Clamp01(SecondaryMix);
        return Math::Lerp(ggx(PrimaryRoughness), ggx(SecondaryRoughness), w);
    }
};

/// Physically-based normalized Burley subsurface diffusion profile (Christensen & Burley 2015).
struct SubsurfaceProfile
{
    /// World-space RGB mean free path (in meters). Red penetrates furthest in skin/organic tissue.
    Mathematics::Vector3 MeanFreePathMeters{0.012f, 0.004f, 0.002f};
    /// Global multiplier on MeanFreePathMeters.
    float ScatterScale = 1.0f;
    /// Stiffness (1 / m^2) of Gaussian depth edge-stopping across surface contours.
    float DepthFalloff = 120.0f;
    /// Hard cutoff (meters) preventing foreground/background silhouette bleeding.
    float MaxDepthDeltaMeters = 0.05f;
    /// Maximum screen-space kernel radius (pixels) when very close to camera.
    float MaxScreenRadiusPixels = 24.0f;
    /// Per-channel RGB scatter blend weights applied during separable diffusion compositing.
    Mathematics::Vector3 ScatterWeights{1.0f, 1.0f, 1.0f};
    /// Dual-lobe specular preset paired with this scattering material.
    SubsurfaceDualLobeSpecular DualLobe{};

    static constexpr SubsurfaceProfile HumanSkin()
    {
        return SubsurfaceProfile{
            {0.012f, 0.004f, 0.002f},
            1.0f,
            120.0f,
            0.05f,
            24.0f,
            {1.0f, 0.78f, 0.56f},
            {0.38f, 0.028f, 0.14f, 0.045f, 0.18f},
        };
    }
    static constexpr SubsurfaceProfile ThinEarCartilage()
    {
        return SubsurfaceProfile{
            {0.020f, 0.005f, 0.0018f},
            1.25f,
            100.0f,
            0.06f,
            28.0f,
            {1.0f, 0.65f, 0.35f},
            {0.34f, 0.028f, 0.12f, 0.045f, 0.22f},
        };
    }
    static constexpr SubsurfaceProfile WarmWax()
    {
        return SubsurfaceProfile{
            {0.018f, 0.012f, 0.006f},
            1.0f,
            90.0f,
            0.06f,
            24.0f,
            {1.0f, 0.88f, 0.62f},
            {0.28f, 0.036f, 0.10f, 0.048f, 0.20f},
        };
    }
    static constexpr SubsurfaceProfile Marble()
    {
        return SubsurfaceProfile{
            {0.0045f, 0.0052f, 0.0060f},
            1.0f,
            180.0f,
            0.04f,
            16.0f,
            {0.85f, 0.90f, 0.95f},
            {0.18f, 0.040f, 0.06f, 0.055f, 0.25f},
        };
    }
    static constexpr SubsurfaceProfile BotanicalFoliage()
    {
        return SubsurfaceProfile{
            {0.005f, 0.014f, 0.003f},
            1.0f,
            80.0f,
            0.08f,
            20.0f,
            {0.68f, 1.0f, 0.42f},
            {0.42f, 0.032f, 0.15f, 0.044f, 0.16f},
        };
    }
    static constexpr SubsurfaceProfile Skin()
    {
        return HumanSkin();
    }
    static constexpr SubsurfaceProfile Wax()
    {
        return WarmWax();
    }
    static constexpr SubsurfaceProfile Jade()
    {
        return SubsurfaceProfile{
            {0.006f, 0.016f, 0.008f},
            1.0f,
            100.0f,
            0.05f,
            24.0f,
            {0.58f, 1.0f, 0.72f},
            {0.16f, 0.048f, 0.05f, 0.062f, 0.28f},
        };
    }
    static constexpr SubsurfaceProfile Foliage()
    {
        return BotanicalFoliage();
    }

    /// Evaluates the 1D separable Burley normalized diffusion kernel R(r) / d.
    static float EvaluateBurleyDiffusion1D(float radiusMeters, float meanFreePathMeters)
    {
        constexpr float kEightPi = 25.1327412f;
        const float d = std::max(meanFreePathMeters, 1e-5f);
        const float r = std::max(radiusMeters, 0.0f);
        return (std::exp(-r / d) + std::exp(-r / (3.0f * d))) / (kEightPi * d);
    }

    /// Evaluates the weighted RGB Burley diffusion profile at @p radiusMeters.
    Mathematics::Vector3 EvaluateBurleyDiffusionRGB(float radiusMeters) const
    {
        const float scale = std::max(ScatterScale, 1e-4f);
        return Mathematics::Vector3(
            EvaluateBurleyDiffusion1D(radiusMeters, MeanFreePathMeters.x * scale) * ScatterWeights.x,
            EvaluateBurleyDiffusion1D(radiusMeters, MeanFreePathMeters.y * scale) * ScatterWeights.y,
            EvaluateBurleyDiffusion1D(radiusMeters, MeanFreePathMeters.z * scale) * ScatterWeights.z);
    }

    static constexpr SubsurfaceProfile FromPreset(SubsurfaceProfileId id)
    {
        switch (id)
        {
        case SubsurfaceProfileId::HumanSkin:
            return HumanSkin();
        case SubsurfaceProfileId::ThinEarCartilage:
            return ThinEarCartilage();
        case SubsurfaceProfileId::WarmWax:
            return WarmWax();
        case SubsurfaceProfileId::Marble:
            return Marble();
        case SubsurfaceProfileId::BotanicalFoliage:
            return BotanicalFoliage();
        case SubsurfaceProfileId::Jade:
            return Jade();
        case SubsurfaceProfileId::Count:
        default:
            return HumanSkin();
        }
    }
};

/// Named entry in the built-in multi-profile subsurface scattering table.
struct SubsurfaceProfileEntry
{
    SubsurfaceProfileId Id = SubsurfaceProfileId::HumanSkin;
    const char* Name = "HumanSkin";
    SubsurfaceProfile Profile{};
};

inline constexpr std::array<SubsurfaceProfileEntry, kSubsurfaceProfileCount> kSubsurfaceProfilePresets = {{
    {SubsurfaceProfileId::HumanSkin, "HumanSkin", SubsurfaceProfile::HumanSkin()},
    {SubsurfaceProfileId::ThinEarCartilage, "ThinEarCartilage", SubsurfaceProfile::ThinEarCartilage()},
    {SubsurfaceProfileId::WarmWax, "WarmWax", SubsurfaceProfile::WarmWax()},
    {SubsurfaceProfileId::Marble, "Marble", SubsurfaceProfile::Marble()},
    {SubsurfaceProfileId::BotanicalFoliage, "BotanicalFoliage", SubsurfaceProfile::BotanicalFoliage()},
    {SubsurfaceProfileId::Jade, "Jade", SubsurfaceProfile::Jade()},
}};

constexpr std::span<const SubsurfaceProfileEntry> GetSubsurfaceProfilePresets()
{
    return kSubsurfaceProfilePresets;
}

constexpr std::array<SubsurfaceProfile, kSubsurfaceProfileCount> BuildDefaultSubsurfaceProfileTable()
{
    return {{
        SubsurfaceProfile::HumanSkin(),
        SubsurfaceProfile::ThinEarCartilage(),
        SubsurfaceProfile::WarmWax(),
        SubsurfaceProfile::Marble(),
        SubsurfaceProfile::BotanicalFoliage(),
        SubsurfaceProfile::Jade(),
    }};
}

constexpr bool TryParseSubsurfaceProfileId(std::string_view name, SubsurfaceProfileId& outId)
{
    for (const auto& entry : kSubsurfaceProfilePresets)
    {
        if (EqualsIgnoreCase(name, entry.Name))
        {
            outId = entry.Id;
            return true;
        }
    }
    return false;
}

/// GPU-aligned multi-profile subsurface scattering record (64 bytes, std430/std140 compatible).
struct alignas(16) SubsurfaceProfileGPU
{
    Mathematics::Vector4 MeanFreePathAndScale{0.012f, 0.004f, 0.002f, 1.0f};
    Mathematics::Vector4 ScatterWeightsAndFalloff{1.0f, 0.78f, 0.56f, 120.0f};
    Mathematics::Vector4 DualLobeParams{0.38f, 0.028f, 0.14f, 0.045f};
    Mathematics::Vector4 ExtraParams{0.18f, 0.05f, 24.0f, 0.0f};

    static SubsurfaceProfileGPU FromProfile(const SubsurfaceProfile& profile, SubsurfaceProfileId id)
    {
        return SubsurfaceProfileGPU{
            Mathematics::Vector4(profile.MeanFreePathMeters.x, profile.MeanFreePathMeters.y,
                                 profile.MeanFreePathMeters.z, profile.ScatterScale),
            Mathematics::Vector4(profile.ScatterWeights.x, profile.ScatterWeights.y,
                                 profile.ScatterWeights.z, profile.DepthFalloff),
            Mathematics::Vector4(profile.DualLobe.PrimaryRoughness, profile.DualLobe.PrimaryF0,
                                 profile.DualLobe.SecondaryRoughness, profile.DualLobe.SecondaryF0),
            Mathematics::Vector4(profile.DualLobe.SecondaryMix, profile.MaxDepthDeltaMeters,
                                 profile.MaxScreenRadiusPixels, static_cast<float>(id)),
        };
    }
};
static_assert(sizeof(SubsurfaceProfileGPU) == 64u, "SubsurfaceProfileGPU must match std430");
static_assert(offsetof(SubsurfaceProfileGPU, MeanFreePathAndScale) == 0u);
static_assert(offsetof(SubsurfaceProfileGPU, ScatterWeightsAndFalloff) == 16u);
static_assert(offsetof(SubsurfaceProfileGPU, DualLobeParams) == 32u);
static_assert(offsetof(SubsurfaceProfileGPU, ExtraParams) == 48u);

/// Output pixel format for pre-integrated subsurface scattering 2D LUT generation.
enum class SubsurfaceLutFormat : uint32_t
{
    RGBA8 = 0u,
    RGBA16F = 1u,
};

/// CPU-generated pre-integrated Skin SSS 2D lookup table (U = 0.5 * NdotL + 0.5, V = curvature / maxCurvature).
struct SubsurfaceLutData
{
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    SubsurfaceLutFormat Format = SubsurfaceLutFormat::RGBA8;
    std::vector<uint8_t> Pixels;

    bool IsValid() const
    {
        const size_t bytesPerPixel = (Format == SubsurfaceLutFormat::RGBA16F) ? 8u : 4u;
        return Width > 0u && Height > 0u && Pixels.size() == size_t(Width) * Height * bytesPerPixel;
    }
};

/// Integrates diffuse irradiance across a curved surface ring using the Burley diffusion profile.
/// At zero curvature (flat surface), returns clamped Lambertian max(nDotL, 0).
Mathematics::Vector3 IntegratePreIntegratedSkinScatter(
    float nDotL,
    float curvature,
    const SubsurfaceProfile& profile);

/// Deterministically generates a pre-integrated 2D subsurface scattering LUT on the CPU.
/// Alpha stores the normalized red-vs-blue terminator bleed ratio in [0, 1].
SubsurfaceLutData GenerateSubsurfaceProfileLut(
    const SubsurfaceProfile& profile,
    uint32_t width = 64u,
    uint32_t height = 32u,
    SubsurfaceLutFormat format = SubsurfaceLutFormat::RGBA8);

/// Frame-level separable screen-space subsurface scattering settings.
struct SubsurfaceScatteringSettings
{
    bool Enabled = false;
    /// Half-kernel tap count per axis (total taps = 1 + 2 * HalfKernelTaps).
    uint32_t HalfKernelTaps = 8u;
    SubsurfaceProfile Profile = SubsurfaceProfile::Skin();
    /// Active preset index when UseProfileTable is true.
    SubsurfaceProfileId ProfileId = SubsurfaceProfileId::HumanSkin;
    /// When false, Profile is used directly (backward compatible with single-profile callers).
    bool UseProfileTable = false;
    /// Multi-profile table indexed by SubsurfaceProfileId.
    std::array<SubsurfaceProfile, kSubsurfaceProfileCount> ProfileTable = BuildDefaultSubsurfaceProfileTable();

    const SubsurfaceProfile& ResolveActiveProfile() const
    {
        if (!UseProfileTable)
            return Profile;
        const size_t idx = std::min(static_cast<size_t>(ProfileId), kSubsurfaceProfileCount - 1u);
        return ProfileTable[idx];
    }
};

} // namespace GameEngine::Engine::Renderer
