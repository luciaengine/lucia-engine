#include "Rendering/DeviceProfileScriptApi.h"

#include "Core/Engine.h"
#include "Engine/Settings/DeviceTierProfile.h"

namespace GameEngine::Settings::Script
{
namespace
{

using NativeDeviceTier = Settings::DeviceTier;
using NativePreference = Settings::PerformancePreference;
using NativeShaderTier = Settings::ShaderQualityTier;
using NativeCompressionFamily = Settings::TextureCompressionFamily;
using NativeRtShadowQuality = Components::RayTracedShadowQuality;
using NativeFroxelMode = Rendering::Passes::VolumetricFroxelLightingMode;
using NativeOceanQuality = Ocean::OceanQuality;

using NativeRtBudget = Settings::DeviceTierProfile::RayTracingBudgetProfile;
using NativeFogProfile = Settings::DeviceTierProfile::VolumetricFogProfile;
using NativeOceanProfile = Settings::DeviceTierProfile::OceanProfile;
using NativeGrassProfile = Settings::DeviceTierProfile::GrassProfile;
using NativeAssetProfile = Settings::DeviceTierProfile::AssetQualityProfile;

static_assert(static_cast<std::uint8_t>(DeviceTier::Mobile) ==
              static_cast<std::uint8_t>(NativeDeviceTier::Mobile));
static_assert(static_cast<std::uint8_t>(DeviceTier::HandheldLow) ==
              static_cast<std::uint8_t>(NativeDeviceTier::HandheldLow));
static_assert(static_cast<std::uint8_t>(DeviceTier::Handheld) ==
              static_cast<std::uint8_t>(NativeDeviceTier::Handheld));
static_assert(static_cast<std::uint8_t>(DeviceTier::CompactDesktop) ==
              static_cast<std::uint8_t>(NativeDeviceTier::CompactDesktop));
static_assert(static_cast<std::uint8_t>(DeviceTier::Desktop) ==
              static_cast<std::uint8_t>(NativeDeviceTier::Desktop));
static_assert(static_cast<std::uint8_t>(NativeDeviceTier::Desktop) == 4u,
              "DeviceTier last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint8_t>(PerformancePreference::Auto) ==
              static_cast<std::uint8_t>(NativePreference::Auto));
static_assert(static_cast<std::uint8_t>(PerformancePreference::Performance) ==
              static_cast<std::uint8_t>(NativePreference::Performance));
static_assert(static_cast<std::uint8_t>(PerformancePreference::Balanced) ==
              static_cast<std::uint8_t>(NativePreference::Balanced));
static_assert(static_cast<std::uint8_t>(PerformancePreference::Quality) ==
              static_cast<std::uint8_t>(NativePreference::Quality));
static_assert(static_cast<std::uint8_t>(NativePreference::Quality) == 3u,
              "PerformancePreference last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint8_t>(ShaderQualityTier::Low) ==
              static_cast<std::uint8_t>(NativeShaderTier::Low));
static_assert(static_cast<std::uint8_t>(ShaderQualityTier::Medium) ==
              static_cast<std::uint8_t>(NativeShaderTier::Medium));
static_assert(static_cast<std::uint8_t>(ShaderQualityTier::High) ==
              static_cast<std::uint8_t>(NativeShaderTier::High));
static_assert(static_cast<std::uint8_t>(ShaderQualityTier::Ultra) ==
              static_cast<std::uint8_t>(NativeShaderTier::Ultra));
static_assert(static_cast<std::uint8_t>(NativeShaderTier::Ultra) == 3u,
              "ShaderQualityTier last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint8_t>(TextureCompressionFamily::Auto) ==
              static_cast<std::uint8_t>(NativeCompressionFamily::Auto));
static_assert(static_cast<std::uint8_t>(TextureCompressionFamily::BCn) ==
              static_cast<std::uint8_t>(NativeCompressionFamily::BCn));
static_assert(static_cast<std::uint8_t>(TextureCompressionFamily::ASTC) ==
              static_cast<std::uint8_t>(NativeCompressionFamily::ASTC));
static_assert(static_cast<std::uint8_t>(TextureCompressionFamily::Uncompressed) ==
              static_cast<std::uint8_t>(NativeCompressionFamily::Uncompressed));
static_assert(static_cast<std::uint8_t>(NativeCompressionFamily::Uncompressed) == 3u,
              "TextureCompressionFamily last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint32_t>(NativeRtShadowQuality::Performance) == 0u);
static_assert(static_cast<std::uint32_t>(NativeRtShadowQuality::Quality) == 1u,
              "RayTracedShadowQuality last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint8_t>(NativeFroxelMode::Off) == 0u);
static_assert(static_cast<std::uint8_t>(NativeFroxelMode::Unified) == 1u,
              "VolumetricFroxelLightingMode last value differs; update DeviceProfileScriptApi.h.");

static_assert(static_cast<std::uint32_t>(NativeOceanQuality::Low) == 0u);
static_assert(static_cast<std::uint32_t>(NativeOceanQuality::Medium) == 1u);
static_assert(static_cast<std::uint32_t>(NativeOceanQuality::High) == 2u,
              "OceanQuality last value differs; update DeviceProfileScriptApi.h.");

// No default case: a new enumerator on a native enum fails the build until DeviceProfileScriptApi.h adds it.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(error : 4062)
#elif defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic error "-Wswitch"
#endif

constexpr DeviceTier FromNativeTier(NativeDeviceTier tier)
{
    switch (tier)
    {
    case NativeDeviceTier::Mobile:
        return DeviceTier::Mobile;
    case NativeDeviceTier::HandheldLow:
        return DeviceTier::HandheldLow;
    case NativeDeviceTier::Handheld:
        return DeviceTier::Handheld;
    case NativeDeviceTier::CompactDesktop:
        return DeviceTier::CompactDesktop;
    case NativeDeviceTier::Desktop:
        return DeviceTier::Desktop;
    }
    return static_cast<DeviceTier>(tier);
}

constexpr NativeDeviceTier ToNativeTier(DeviceTier tier)
{
    switch (tier)
    {
    case DeviceTier::Mobile:
        return NativeDeviceTier::Mobile;
    case DeviceTier::HandheldLow:
        return NativeDeviceTier::HandheldLow;
    case DeviceTier::Handheld:
        return NativeDeviceTier::Handheld;
    case DeviceTier::CompactDesktop:
        return NativeDeviceTier::CompactDesktop;
    case DeviceTier::Desktop:
        return NativeDeviceTier::Desktop;
    }
    return static_cast<NativeDeviceTier>(tier);
}

constexpr PerformancePreference FromNativePreference(NativePreference preference)
{
    switch (preference)
    {
    case NativePreference::Auto:
        return PerformancePreference::Auto;
    case NativePreference::Performance:
        return PerformancePreference::Performance;
    case NativePreference::Balanced:
        return PerformancePreference::Balanced;
    case NativePreference::Quality:
        return PerformancePreference::Quality;
    }
    return static_cast<PerformancePreference>(preference);
}

constexpr NativePreference ToNativePreference(PerformancePreference preference)
{
    switch (preference)
    {
    case PerformancePreference::Auto:
        return NativePreference::Auto;
    case PerformancePreference::Performance:
        return NativePreference::Performance;
    case PerformancePreference::Balanced:
        return NativePreference::Balanced;
    case PerformancePreference::Quality:
        return NativePreference::Quality;
    }
    return static_cast<NativePreference>(preference);
}

constexpr ShaderQualityTier FromNativeShaderTier(NativeShaderTier tier)
{
    switch (tier)
    {
    case NativeShaderTier::Low:
        return ShaderQualityTier::Low;
    case NativeShaderTier::Medium:
        return ShaderQualityTier::Medium;
    case NativeShaderTier::High:
        return ShaderQualityTier::High;
    case NativeShaderTier::Ultra:
        return ShaderQualityTier::Ultra;
    }
    return static_cast<ShaderQualityTier>(tier);
}

constexpr TextureCompressionFamily FromNativeCompressionFamily(NativeCompressionFamily family)
{
    switch (family)
    {
    case NativeCompressionFamily::Auto:
        return TextureCompressionFamily::Auto;
    case NativeCompressionFamily::BCn:
        return TextureCompressionFamily::BCn;
    case NativeCompressionFamily::ASTC:
        return TextureCompressionFamily::ASTC;
    case NativeCompressionFamily::Uncompressed:
        return TextureCompressionFamily::Uncompressed;
    }
    return static_cast<TextureCompressionFamily>(family);
}

#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

static_assert(sizeof(RayTracingBudgetSettings) == sizeof(NativeRtBudget),
              "RayTracingBudgetSettings size differs from native RayTracingBudgetProfile.");
static_assert(sizeof(VolumetricFogQualitySettings) == sizeof(NativeFogProfile),
              "VolumetricFogQualitySettings size differs from native VolumetricFogProfile.");
static_assert(sizeof(OceanQualitySettings) == sizeof(NativeOceanProfile),
              "OceanQualitySettings size differs from native OceanProfile.");
static_assert(sizeof(GrassQualitySettings) == sizeof(NativeGrassProfile),
              "GrassQualitySettings size differs from native GrassProfile.");
static_assert(sizeof(AssetQualitySettings) == sizeof(NativeAssetProfile),
              "AssetQualitySettings size differs from native AssetQualityProfile.");

static_assert(RayTracingBudgetSettings{}.Enabled == NativeRtBudget{}.Enabled);
static_assert(RayTracingBudgetSettings{}.ShadowsAllowed == NativeRtBudget{}.ShadowsAllowed);
static_assert(RayTracingBudgetSettings{}.ShadowQuality == static_cast<std::uint32_t>(NativeRtBudget{}.ShadowQuality));
static_assert(RayTracingBudgetSettings{}.AmbientOcclusionAllowed == NativeRtBudget{}.AmbientOcclusionAllowed);
static_assert(RayTracingBudgetSettings{}.AoSamplesPerPixel == NativeRtBudget{}.AoSamplesPerPixel);
static_assert(RayTracingBudgetSettings{}.ReflectionsAllowed == NativeRtBudget{}.ReflectionsAllowed);
static_assert(RayTracingBudgetSettings{}.ReflectionMode == NativeRtBudget{}.ReflectionMode);
static_assert(RayTracingBudgetSettings{}.ReflectionSamplesPerPixel == NativeRtBudget{}.ReflectionSamplesPerPixel);
static_assert(RayTracingBudgetSettings{}.PathTracingAllowed == NativeRtBudget{}.PathTracingAllowed);
static_assert(RayTracingBudgetSettings{}.PathTracingMaxBounces == NativeRtBudget{}.PathTracingMaxBounces);
static_assert(RayTracingBudgetSettings{}.PathTracingSamplesPerPixel == NativeRtBudget{}.PathTracingSamplesPerPixel);
static_assert(RayTracingBudgetSettings{}.PathTracingMaxDenoisePasses == NativeRtBudget{}.PathTracingMaxDenoisePasses);
static_assert(RayTracingBudgetSettings{}.GiRaysPerProbe == NativeRtBudget{}.GiRaysPerProbe);
static_assert(RayTracingBudgetSettings{}.GiProbesUpdatedPerFrame == NativeRtBudget{}.GiProbesUpdatedPerFrame);
static_assert(RayTracingBudgetSettings{}.MaxTraceDistanceMeters == NativeRtBudget{}.MaxTraceDistanceMeters);
static_assert(RayTracingBudgetSettings{}.MaxBlasUpdatesPerFrame == NativeRtBudget{}.MaxBlasUpdatesPerFrame);

static_assert(VolumetricFogQualitySettings{}.Enabled == NativeFogProfile{}.Enabled);
static_assert(VolumetricFogQualitySettings{}.XyCellSizePixels == NativeFogProfile{}.XyCellSizePixels);
static_assert(VolumetricFogQualitySettings{}.ZSliceCount == NativeFogProfile{}.ZSliceCount);
static_assert(VolumetricFogQualitySettings{}.MaxDistanceScale == NativeFogProfile{}.MaxDistanceScale);
static_assert(VolumetricFogQualitySettings{}.TemporalEnabled == NativeFogProfile{}.TemporalEnabled);
static_assert(VolumetricFogQualitySettings{}.FilterEnabled == NativeFogProfile{}.FilterEnabled);
static_assert(VolumetricFogQualitySettings{}.FroxelLighting ==
              static_cast<std::uint8_t>(NativeFogProfile{}.FroxelLighting));

static_assert(OceanQualitySettings{}.Quality == static_cast<std::uint32_t>(NativeOceanProfile{}.Quality));
static_assert(OceanQualitySettings{}.GeometryDownSampleFactor == NativeOceanProfile{}.GeometryDownSampleFactor);
static_assert(OceanQualitySettings{}.PlanarReflectionsAllowed == NativeOceanProfile{}.PlanarReflectionsAllowed);
static_assert(OceanQualitySettings{}.RefractionAllowed == NativeOceanProfile{}.RefractionAllowed);
static_assert(OceanQualitySettings{}.UnderwaterCausticsAllowed == NativeOceanProfile{}.UnderwaterCausticsAllowed);

static_assert(GrassQualitySettings{}.DensityScale == NativeGrassProfile{}.DensityScale);
static_assert(GrassQualitySettings{}.DistanceScale == NativeGrassProfile{}.DistanceScale);
static_assert(GrassQualitySettings{}.CastShadows == NativeGrassProfile{}.CastShadows);
static_assert(GrassQualitySettings{}.SwayDistanceScale == NativeGrassProfile{}.SwayDistanceScale);

static_assert(AssetQualitySettings{}.ShaderTier == FromNativeShaderTier(NativeAssetProfile{}.ShaderTier));
static_assert(AssetQualitySettings{}.MeshLodBias == NativeAssetProfile{}.MeshLodBias);
static_assert(AssetQualitySettings{}.MaxTextureSize == NativeAssetProfile{}.MaxTextureSize);
static_assert(AssetQualitySettings{}.CompressionFamily ==
              FromNativeCompressionFamily(NativeAssetProfile{}.CompressionFamily));

RayTracingBudgetSettings FromNativeRtBudget(const NativeRtBudget& budget)
{
    RayTracingBudgetSettings out;
    out.Enabled = budget.Enabled;
    out.ShadowsAllowed = budget.ShadowsAllowed;
    out.ShadowQuality = static_cast<std::uint32_t>(budget.ShadowQuality);
    out.AmbientOcclusionAllowed = budget.AmbientOcclusionAllowed;
    out.AoSamplesPerPixel = budget.AoSamplesPerPixel;
    out.ReflectionsAllowed = budget.ReflectionsAllowed;
    out.ReflectionMode = budget.ReflectionMode;
    out.ReflectionSamplesPerPixel = budget.ReflectionSamplesPerPixel;
    out.PathTracingAllowed = budget.PathTracingAllowed;
    out.PathTracingMaxBounces = budget.PathTracingMaxBounces;
    out.PathTracingSamplesPerPixel = budget.PathTracingSamplesPerPixel;
    out.PathTracingMaxDenoisePasses = budget.PathTracingMaxDenoisePasses;
    out.GiRaysPerProbe = budget.GiRaysPerProbe;
    out.GiProbesUpdatedPerFrame = budget.GiProbesUpdatedPerFrame;
    out.MaxTraceDistanceMeters = budget.MaxTraceDistanceMeters;
    out.MaxBlasUpdatesPerFrame = budget.MaxBlasUpdatesPerFrame;
    return out;
}

VolumetricFogQualitySettings FromNativeFogProfile(const NativeFogProfile& fog)
{
    VolumetricFogQualitySettings out;
    out.Enabled = fog.Enabled;
    out.XyCellSizePixels = fog.XyCellSizePixels;
    out.ZSliceCount = fog.ZSliceCount;
    out.MaxDistanceScale = fog.MaxDistanceScale;
    out.TemporalEnabled = fog.TemporalEnabled;
    out.FilterEnabled = fog.FilterEnabled;
    out.FroxelLighting = static_cast<std::uint8_t>(fog.FroxelLighting);
    return out;
}

OceanQualitySettings FromNativeOceanProfile(const NativeOceanProfile& ocean)
{
    OceanQualitySettings out;
    out.Quality = static_cast<std::uint32_t>(ocean.Quality);
    out.GeometryDownSampleFactor = ocean.GeometryDownSampleFactor;
    out.PlanarReflectionsAllowed = ocean.PlanarReflectionsAllowed;
    out.RefractionAllowed = ocean.RefractionAllowed;
    out.UnderwaterCausticsAllowed = ocean.UnderwaterCausticsAllowed;
    return out;
}

GrassQualitySettings FromNativeGrassProfile(const NativeGrassProfile& grass)
{
    GrassQualitySettings out;
    out.DensityScale = grass.DensityScale;
    out.DistanceScale = grass.DistanceScale;
    out.CastShadows = grass.CastShadows;
    out.SwayDistanceScale = grass.SwayDistanceScale;
    return out;
}

AssetQualitySettings FromNativeAssetProfile(const NativeAssetProfile& asset)
{
    AssetQualitySettings out;
    out.ShaderTier = FromNativeShaderTier(asset.ShaderTier);
    out.MeshLodBias = asset.MeshLodBias;
    out.MaxTextureSize = asset.MaxTextureSize;
    out.CompressionFamily = FromNativeCompressionFamily(asset.CompressionFamily);
    return out;
}

} // namespace

DeviceTier GetDetectedTier()
{
    return FromNativeTier(EngineCore::GetInstance().GetDeviceProfileManager().GetDetectedTier());
}

DeviceTier GetActiveTier()
{
    return FromNativeTier(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveTier());
}

bool HasManualTierOverride()
{
    return EngineCore::GetInstance().GetDeviceProfileManager().GetManualTierOverride().has_value();
}

void SetManualTierOverride(DeviceTier tier)
{
    EngineCore::GetInstance().GetDeviceProfileManager().SetManualTierOverride(ToNativeTier(tier));
}

void ClearManualTierOverride()
{
    EngineCore::GetInstance().GetDeviceProfileManager().SetManualTierOverride(std::nullopt);
}

PerformancePreference GetPerformancePreference()
{
    return FromNativePreference(EngineCore::GetInstance().GetDeviceProfileManager().GetPerformancePreference());
}

void SetPerformancePreference(PerformancePreference preference)
{
    EngineCore::GetInstance().GetDeviceProfileManager().SetPerformancePreference(ToNativePreference(preference));
}

float GetActiveTargetFps()
{
    return EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().TargetFps;
}

RayTracingBudgetSettings GetActiveRayTracingBudget()
{
    return FromNativeRtBudget(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().RayTracing);
}

VolumetricFogQualitySettings GetActiveVolumetricFogSettings()
{
    return FromNativeFogProfile(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().VolumetricFog);
}

OceanQualitySettings GetActiveOceanSettings()
{
    return FromNativeOceanProfile(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().Ocean);
}

GrassQualitySettings GetActiveGrassSettings()
{
    return FromNativeGrassProfile(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().Grass);
}

AssetQualitySettings GetActiveAssetQuality()
{
    return FromNativeAssetProfile(EngineCore::GetInstance().GetDeviceProfileManager().GetActiveProfile().AssetQuality);
}

void ApplyActiveProfile()
{
    EngineCore& engine = EngineCore::GetInstance();
    engine.GetDeviceProfileManager().ApplyActiveProfile(
        &engine.GetPlayerSettings(),
        engine.GetPrimaryWorld(),
        engine.GetRenderServices());
}

} // namespace GameEngine::Settings::Script
