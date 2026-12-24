#pragma once

#include "AssetCore/GUID.h"
#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Engine/Rendering/AmbientOcclusion/GtaoQuality.h"
#include "Engine/Settings/PlayerQualitySettings.h"
#include "Engine/World/UpdateBudget.h"
#include "Ocean/OceanTypes.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine
{
struct TextureCookSettings;
enum class TextureCookOutput : uint8;

namespace ECS
{
class World;
}

namespace Engine::Renderer
{
class RenderServices;
struct DeviceRenderBudget;
struct ResolvedPathTracingSettings;
struct VolumetricFogSettings;
} // namespace Engine::Renderer
} // namespace GameEngine

namespace GameEngine::Settings
{

class PlayerSettings;

/// Hardware capability tier matching Components::UpdateDeviceTier values 0..4.
enum class DeviceTier : uint8
{
    Mobile = 0,
    HandheldLow = 1,
    Handheld = 2,
    CompactDesktop = 3,
    Desktop = 4,
};

inline constexpr std::size_t kDeviceTierCount = 5u;

static_assert(static_cast<uint8>(DeviceTier::Mobile) ==
              static_cast<uint8>(Components::UpdateDeviceTier::Mobile));
static_assert(static_cast<uint8>(DeviceTier::HandheldLow) ==
              static_cast<uint8>(Components::UpdateDeviceTier::HandheldLow));
static_assert(static_cast<uint8>(DeviceTier::Handheld) ==
              static_cast<uint8>(Components::UpdateDeviceTier::Handheld));
static_assert(static_cast<uint8>(DeviceTier::CompactDesktop) ==
              static_cast<uint8>(Components::UpdateDeviceTier::CompactDesktop));
static_assert(static_cast<uint8>(DeviceTier::Desktop) ==
              static_cast<uint8>(Components::UpdateDeviceTier::Desktop));

constexpr Components::UpdateDeviceTier ToUpdateDeviceTier(DeviceTier tier)
{
    return static_cast<Components::UpdateDeviceTier>(static_cast<uint8>(tier));
}

/// Optional runtime tuning bias layered on top of the active device tier preset.
enum class PerformancePreference : uint8
{
    Auto = 0,
    Performance = 1,
    Balanced = 2,
    Quality = 3,
};

/// Target shader complexity tier selected for a device profile.
enum class ShaderQualityTier : uint8
{
    Low = 0,
    Medium = 1,
    High = 2,
    Ultra = 3,
};

/// Preferred texture block-compression family selected for a device profile.
enum class TextureCompressionFamily : uint8
{
    Auto = 0,
    BCn = 1,
    ASTC = 2,
    Uncompressed = 3,
};

const char* DeviceTierToToken(DeviceTier tier);
bool TryParseDeviceTier(std::string_view token, DeviceTier& outTier);

const char* PerformancePreferenceToToken(PerformancePreference preference);
bool TryParsePerformancePreference(std::string_view token, PerformancePreference& outPreference);

const char* ShaderQualityTierToToken(ShaderQualityTier tier);
bool TryParseShaderQualityTier(std::string_view token, ShaderQualityTier& outTier);

const char* TextureCompressionFamilyToToken(TextureCompressionFamily family);
bool TryParseTextureCompressionFamily(std::string_view token, TextureCompressionFamily& outFamily);

/// Optional platform hook allowing external platform modules to map detected hardware onto generic tiers.
using DeviceTierResolverFn = std::optional<DeviceTier>(*)();
void SetDeviceTierResolver(DeviceTierResolverFn resolver);
void ClearDeviceTierResolver();

/// Detects the active device tier.
/// Precedence: GE_DEVICE_TIER env var -> registered resolver -> GE_PLATFORM_MOBILE ->
/// PLATFORM_STEAMDECK -> Platform::Script::GetModel() / IsSteamDeckSession() -> Desktop.
DeviceTier ResolveDetectedDeviceTier();

/// Resolves the concrete texture cook output for a requested compression family.
TextureCookOutput ResolveTextureCookOutputForFamily(const TextureCookSettings& settings,
                                                    bool sourceIsHDR,
                                                    TextureCompressionFamily family,
                                                    bool deviceSupportsBC,
                                                    bool encoderAvailable);

/// Unified per-device-tier profile covering rendering, simulation budgets, and asset quality.
struct DeviceTierProfile
{
    struct DenoiserProfile
    {
        Rendering::Passes::DenoiserMode Mode = Rendering::Passes::DenoiserMode::Off;
        Rendering::Passes::DenoisedUpscaleMode UpscaleMode = Rendering::Passes::DenoisedUpscaleMode::Off;
        uint32 SpatialPasses = 1u;
        bool TemporalAccumulation = false;

        bool operator==(const DenoiserProfile&) const = default;
    };

    struct RayTracingBudgetProfile
    {
        bool Enabled = false;
        bool ShadowsAllowed = false;
        Components::RayTracedShadowQuality ShadowQuality = Components::RayTracedShadowQuality::Performance;
        bool AmbientOcclusionAllowed = false;
        uint32 AoSamplesPerPixel = 1u;
        bool ReflectionsAllowed = false;
        uint8 ReflectionMode = 0u; // 0 = ScreenSpace, 1 = RayTraced, 2 = Hybrid
        uint32 ReflectionSamplesPerPixel = 1u;
        bool PathTracingAllowed = false;
        uint32 PathTracingMaxBounces = 2u;
        uint32 PathTracingSamplesPerPixel = 1u;
        uint32 PathTracingMaxDenoisePasses = 2u;
        uint32 GiRaysPerProbe = 64u;
        uint32 GiProbesUpdatedPerFrame = 128u;
        float MaxTraceDistanceMeters = 64.0f;
        uint32 MaxBlasUpdatesPerFrame = 8u;

        bool operator==(const RayTracingBudgetProfile&) const = default;

        void ClampPathTracingSettings(Engine::Renderer::ResolvedPathTracingSettings& settings) const;
        Components::DirectionalShadowMode ResolveShadowMode(Components::DirectionalShadowMode requested,
                                                            bool deviceSupportsRT) const;
        Components::RayTracedShadowQuality ResolveShadowQuality(Components::RayTracedShadowQuality requested) const;
        uint32 ResolveAoSamplesPerPixel(uint32 requested) const;
        uint32 ResolveReflectionSamplesPerPixel(uint32 requested) const;
    };

    struct VolumetricFogProfile
    {
        bool Enabled = true;
        uint32 XyCellSizePixels = 8u;
        uint32 ZSliceCount = 128u;
        float MaxDistanceScale = 1.0f;
        bool TemporalEnabled = true;
        bool FilterEnabled = true;
        Rendering::Passes::VolumetricFroxelLightingMode FroxelLighting =
            Rendering::Passes::VolumetricFroxelLightingMode::Off;

        bool operator==(const VolumetricFogProfile&) const = default;

        void ApplyTo(Engine::Renderer::VolumetricFogSettings& settings) const;
    };

    struct OceanProfile
    {
        Ocean::OceanQuality Quality = Ocean::OceanQuality::High;
        uint32 GeometryDownSampleFactor = 1u;
        bool PlanarReflectionsAllowed = true;
        bool RefractionAllowed = true;
        bool UnderwaterCausticsAllowed = true;

        bool operator==(const OceanProfile&) const = default;
    };

    struct GrassProfile
    {
        float DensityScale = 1.0f;
        float DistanceScale = 1.0f;
        bool CastShadows = true;
        float SwayDistanceScale = 1.0f;

        bool operator==(const GrassProfile&) const = default;
    };

    struct RainProfile
    {
        bool Enabled = true;
        float IntensityScale = 1.0f;
        bool LensRainAllowed = true;

        bool operator==(const RainProfile&) const = default;
    };

    struct PostProcessProfile
    {
        bool VolumetricCloudsAllowed = true;
        int32 VolumetricCloudsMaxQuality = 3; // 0=Low, 1=Medium, 2=High, 3=Ultra
        bool SsrAllowed = true;
        int32 SsrMaxSteps = 64;
        int32 SsrMaxSampleQuality = 2; // 0=Low, 1=Medium, 2=High
        bool SsrMultiBounceAllowed = true;
        bool AoAllowed = true;
        int32 BloomMaxOctaves = 6;
        bool BloomDepthVeilAllowed = true;
        bool FogGlowAllowed = true;
        int32 FogGlowMaxQuality = 2;
        int32 FogGlowMaxOctaves = 6;
        bool DofAllowed = true;
        int32 DofMaxSamplingQuality = 2;
        bool MotionBlurAllowed = true;
        int32 MotionBlurMaxSamples = 16;
        bool SubsurfaceAllowed = true;
        int32 SubsurfaceMaxHalfKernelTaps = 8;

        bool operator==(const PostProcessProfile&) const = default;
    };

    struct ShadowAndPostProfile
    {
        Components::DirectionalShadowFilter ShadowFilter = Components::DirectionalShadowFilter::PCSS;
        float ShadowDistanceScale = 1.0f;
        bool ScreenSpaceShadowsAllowed = true;
        bool DistanceFieldShadowsAllowed = true;
        bool DistanceFieldAoAllowed = true;
        Engine::Renderer::GtaoQuality AmbientOcclusionQuality = Engine::Renderer::GtaoQuality::High;
        Components::SurfaceBlendQuality SurfaceBlendQuality = Components::SurfaceBlendQuality::High;

        bool operator==(const ShadowAndPostProfile&) const = default;
    };

    struct AssetQualityProfile
    {
        ShaderQualityTier ShaderTier = ShaderQualityTier::High;
        float MeshLodBias = 0.0f;
        uint32 MaxTextureSize = 4096u;
        TextureCompressionFamily CompressionFamily = TextureCompressionFamily::BCn;

        bool operator==(const AssetQualityProfile&) const = default;
    };

    float TargetFps = 60.0f;
    PlayerQualitySettings Quality{};
    Components::UpdateBudget UpdateBudget = Components::UpdateBudget::Default();
    DenoiserProfile Denoiser{};
    RayTracingBudgetProfile RayTracing{};
    VolumetricFogProfile VolumetricFog{};
    OceanProfile Ocean{};
    GrassProfile Grass{};
    RainProfile Rain{};
    PostProcessProfile PostProcess{};
    ShadowAndPostProfile ShadowAndPost{};
    AssetQualityProfile AssetQuality{};

    Engine::Renderer::DeviceRenderBudget ToRenderBudget() const;
};

/// Per-tier asset substitution entry (shaders, materials, meshes, or textures).
struct AssetTierOverrideEntry
{
    GUID BaseAsset;
    DeviceTier Tier = DeviceTier::Desktop;
    GUID ReplacementAsset;

    bool operator==(const AssetTierOverrideEntry&) const = default;
};

/// Lookup table mapping base asset GUIDs to tier-specific replacement GUIDs.
class AssetTierOverrideTable
{
public:
    void SetOverride(const GUID& baseAsset, DeviceTier tier, const GUID& replacementAsset);
    void ClearOverride(const GUID& baseAsset, DeviceTier tier);
    void ClearAll() { m_Entries.clear(); }

    GUID Resolve(const GUID& baseAsset, DeviceTier tier, bool fallbackLowerTier = true) const;
    const std::vector<AssetTierOverrideEntry>& Entries() const { return m_Entries; }

    bool operator==(const AssetTierOverrideTable&) const = default;

private:
    std::vector<AssetTierOverrideEntry> m_Entries;
};

/// Full set of five device tier profiles plus optional per-tier asset overrides.
struct DeviceTierProfileSet
{
    std::array<DeviceTierProfile, kDeviceTierCount> Tiers{};
    AssetTierOverrideTable AssetOverrides;

    static DeviceTierProfileSet Defaults();
    static DeviceTierProfile ApplyPerformancePreference(const DeviceTierProfile& base,
                                                        PerformancePreference preference);

    static DeviceTierProfileSet ReadFrom(const nlohmann::json& doc);
    void WriteTo(nlohmann::json& doc) const;
};

/// Engine-owned manager resolving the active device tier, preference, and asset overrides.
class DeviceProfileManager
{
public:
    DeviceProfileManager();

    DeviceTier GetDetectedTier() const;
    DeviceTier GetActiveTier() const;
    std::optional<DeviceTier> GetManualTierOverride() const { return m_ManualTierOverride; }
    void SetManualTierOverride(std::optional<DeviceTier> tier);

    PerformancePreference GetPerformancePreference() const { return m_PerformancePreference; }
    void SetPerformancePreference(PerformancePreference preference);

    const DeviceTierProfileSet& GetProfileSet() const { return m_Profiles; }
    void SetProfileSet(DeviceTierProfileSet profileSet);

    const DeviceTierProfile& GetProfile(DeviceTier tier) const;
    void SetProfile(DeviceTier tier, const DeviceTierProfile& profile);

    DeviceTierProfile GetActiveProfile() const;
    GUID ResolveAssetForActiveTier(const GUID& baseAsset, bool fallbackLowerTier = true) const;

    void ApplyActiveProfile(PlayerSettings* playerSettings,
                            ECS::World* world = nullptr,
                            Engine::Renderer::RenderServices* renderServices = nullptr) const;

private:
    DeviceTierProfileSet m_Profiles;
    std::optional<DeviceTier> m_ManualTierOverride;
    PerformancePreference m_PerformancePreference = PerformancePreference::Auto;
};

} // namespace GameEngine::Settings
