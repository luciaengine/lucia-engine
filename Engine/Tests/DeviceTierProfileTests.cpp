#include "Assets/TextureCook.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Build/GameConfig.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ResolvedPathTracingSettings.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/VolumetricFogSettings.h"
#include "Engine/Settings/DeviceTierProfile.h"
#include "Engine/Settings/PlayerSettings.h"
#include "Engine/Settings/PlayerSettingsHost.h"
#include "Engine/World/UpdateBudget.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Scripting/ScriptingABI.h"
#include "Scripting/ScriptsConfig.h"
#include "TestTempDir.h"
#include "scripting/DeviceProfile.script.gen.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

namespace
{

using namespace GameEngine;
using namespace GameEngine::Settings;
namespace ScriptApi = GameEngine::Settings::Script;

struct ScopedDeviceTierResolver
{
    explicit ScopedDeviceTierResolver(DeviceTierResolverFn fn)
    {
        SetDeviceTierResolver(fn);
    }

    ~ScopedDeviceTierResolver()
    {
        ClearDeviceTierResolver();
    }
};

struct ScopedEnvVar
{
    std::string Name;
    std::optional<std::string> Previous;

    ScopedEnvVar(const char* name, const char* value)
        : Name(name)
    {
        if (const char* existing = std::getenv(name))
            Previous = existing;
        Set(value);
    }

    ~ScopedEnvVar()
    {
        if (Previous)
            Set(Previous->c_str());
        else
            Unset();
    }

    void Set(const char* value) const
    {
#if defined(_WIN32)
        _putenv_s(Name.c_str(), value != nullptr ? value : "");
#else
        if (value != nullptr)
            setenv(Name.c_str(), value, 1);
        else
            unsetenv(Name.c_str());
#endif
    }

    void Unset() const
    {
#if defined(_WIN32)
        _putenv_s(Name.c_str(), "");
#else
        unsetenv(Name.c_str());
#endif
    }
};

struct ScopedNextGenRenderOptions
{
    Rendering::Passes::DenoiserMode Denoiser = Rendering::Passes::GetDenoiserMode();
    Rendering::Passes::DenoisedUpscaleMode Upscale = Rendering::Passes::GetDenoisedUpscaleMode();
    Rendering::Passes::VolumetricFroxelLightingMode Froxel = Rendering::Passes::GetVolumetricFroxelLightingMode();

    ~ScopedNextGenRenderOptions()
    {
        Rendering::Passes::SetDenoiserMode(Denoiser);
        Rendering::Passes::SetDenoisedUpscaleMode(Upscale);
        Rendering::Passes::SetVolumetricFroxelLightingMode(Froxel);
    }
};

std::optional<DeviceTier> ResolveHandheldLow()
{
    return DeviceTier::HandheldLow;
}

std::optional<DeviceTier> ResolveEmpty()
{
    return std::nullopt;
}

std::optional<DeviceTier> ResolveCompactDesktop()
{
    return DeviceTier::CompactDesktop;
}

const GE_DeviceProfile_Table_v1& DeviceProfileTable()
{
    const void* table = nullptr;
    std::uint32_t size = 0;
    EXPECT_EQ(GE_DeviceProfile_GetInterface(GE_DeviceProfile_Hash, &table, &size), GE_Result_Ok);
    EXPECT_EQ(size, sizeof(GE_DeviceProfile_Table_v1));
    return *static_cast<const GE_DeviceProfile_Table_v1*>(table);
}

class DeviceTierProfileTest : public ::testing::Test
{
  protected:
    static void SetUpTestSuite()
    {
        EngineCore& engine = EngineCore::GetInstance();
        if (engine.IsInitialized())
            return;
        ApplicationConfig config{};
        config.Name = "DeviceTierProfileTest";
        config.Headless = true;
        ScriptsConfig scripts{};
        scripts.disableClr = true;
        scripts.enableHotReload = false;
        scripts.enableAsyncHotReload = false;
        scripts.enableAutoProjectGeneration = false;
        engine.SetScriptsConfig(scripts);
        ASSERT_TRUE(engine.Initialize(config));
    }

    void SetUp() override
    {
        DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
        manager.SetProfileSet(DeviceTierProfileSet::Defaults());
        manager.SetManualTierOverride(std::nullopt);
        manager.SetPerformancePreference(PerformancePreference::Auto);
        ClearDeviceTierResolver();
    }

    void TearDown() override
    {
        ClearDeviceTierResolver();
        DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
        manager.SetManualTierOverride(std::nullopt);
        manager.SetPerformancePreference(PerformancePreference::Auto);
        Settings::PlayerSettingsHost::SetTargets(EngineCore::GetInstance().GetPlayerSettings(), {});
    }
};

TEST(DeviceTierProfileDefaults, EnumTokensRoundTrip)
{
    for (const DeviceTier tier : {DeviceTier::Mobile, DeviceTier::HandheldLow, DeviceTier::Handheld,
                                  DeviceTier::CompactDesktop, DeviceTier::Desktop})
    {
        DeviceTier parsed = DeviceTier::Desktop;
        ASSERT_TRUE(TryParseDeviceTier(DeviceTierToToken(tier), parsed));
        EXPECT_EQ(parsed, tier);
    }
    DeviceTier parsedTier = DeviceTier::Desktop;
    EXPECT_TRUE(TryParseDeviceTier("compact-desktop", parsedTier));
    EXPECT_EQ(parsedTier, DeviceTier::CompactDesktop);
    EXPECT_TRUE(TryParseDeviceTier("HANDHELD_LOW", parsedTier));
    EXPECT_EQ(parsedTier, DeviceTier::HandheldLow);
    EXPECT_FALSE(TryParseDeviceTier("unknown-tier", parsedTier));
    EXPECT_EQ(parsedTier, DeviceTier::HandheldLow);

    for (const PerformancePreference pref :
         {PerformancePreference::Auto, PerformancePreference::Performance,
          PerformancePreference::Balanced, PerformancePreference::Quality})
    {
        PerformancePreference parsed = PerformancePreference::Auto;
        ASSERT_TRUE(TryParsePerformancePreference(PerformancePreferenceToToken(pref), parsed));
        EXPECT_EQ(parsed, pref);
    }

    for (const ShaderQualityTier shader :
         {ShaderQualityTier::Low, ShaderQualityTier::Medium,
          ShaderQualityTier::High, ShaderQualityTier::Ultra})
    {
        ShaderQualityTier parsed = ShaderQualityTier::Low;
        ASSERT_TRUE(TryParseShaderQualityTier(ShaderQualityTierToToken(shader), parsed));
        EXPECT_EQ(parsed, shader);
    }

    for (const TextureCompressionFamily family :
         {TextureCompressionFamily::Auto, TextureCompressionFamily::BCn,
          TextureCompressionFamily::ASTC, TextureCompressionFamily::Uncompressed})
    {
        TextureCompressionFamily parsed = TextureCompressionFamily::Auto;
        ASSERT_TRUE(TryParseTextureCompressionFamily(TextureCompressionFamilyToToken(family), parsed));
        EXPECT_EQ(parsed, family);
    }
}

TEST(DeviceTierProfileDefaults, DefaultTiersTargetAtLeast60FpsAndScaleMonotonically)
{
    const DeviceTierProfileSet defaults = DeviceTierProfileSet::Defaults();

    for (std::size_t i = 0; i < kDeviceTierCount; ++i)
    {
        const DeviceTierProfile& p = defaults.Tiers[i];
        EXPECT_GE(p.TargetFps, 60.0f) << "tier=" << DeviceTierToToken(static_cast<DeviceTier>(i));
        EXPECT_GE(p.Quality.DynamicResolutionTargetFps, 60.0f);

        if (i == 0u)
            continue;
        const DeviceTierProfile& prev = defaults.Tiers[i - 1u];

        EXPECT_GE(p.Quality.LodErrorBudgetPx, 0.0f);
        EXPECT_LE(p.Quality.LodErrorBudgetPx, prev.Quality.LodErrorBudgetPx);
        EXPECT_GE(p.Quality.VirtualMaterialPoolBudgetMB, prev.Quality.VirtualMaterialPoolBudgetMB);
        EXPECT_LE(p.Quality.VirtualMaterialMipBias, prev.Quality.VirtualMaterialMipBias);

        for (std::size_t g = 0; g < Components::UpdateBudget::kGroupCount; ++g)
        {
            EXPECT_GE(p.UpdateBudget.Groups[g].MaxFull, prev.UpdateBudget.Groups[g].MaxFull);
            EXPECT_GE(p.UpdateBudget.Groups[g].MaxReduced, prev.UpdateBudget.Groups[g].MaxReduced);
            EXPECT_GE(p.UpdateBudget.Groups[g].MaxMinimal, prev.UpdateBudget.Groups[g].MaxMinimal);
        }

        EXPECT_GE(p.Denoiser.SpatialPasses, prev.Denoiser.SpatialPasses);
        EXPECT_GE(p.RayTracing.GiRaysPerProbe, prev.RayTracing.GiRaysPerProbe);
        EXPECT_GE(p.RayTracing.GiProbesUpdatedPerFrame, prev.RayTracing.GiProbesUpdatedPerFrame);
        EXPECT_GE(p.RayTracing.MaxTraceDistanceMeters, prev.RayTracing.MaxTraceDistanceMeters);
        EXPECT_GE(p.RayTracing.MaxBlasUpdatesPerFrame, prev.RayTracing.MaxBlasUpdatesPerFrame);

        EXPECT_LE(p.VolumetricFog.XyCellSizePixels, prev.VolumetricFog.XyCellSizePixels);
        EXPECT_GE(p.VolumetricFog.ZSliceCount, prev.VolumetricFog.ZSliceCount);
        EXPECT_GE(p.VolumetricFog.MaxDistanceScale, prev.VolumetricFog.MaxDistanceScale);

        EXPECT_GE(static_cast<uint32>(p.Ocean.Quality), static_cast<uint32>(prev.Ocean.Quality));
        EXPECT_LE(p.Ocean.GeometryDownSampleFactor, prev.Ocean.GeometryDownSampleFactor);

        EXPECT_GE(p.Grass.DensityScale, prev.Grass.DensityScale);
        EXPECT_GE(p.Grass.DistanceScale, prev.Grass.DistanceScale);
        EXPECT_GE(p.Grass.SwayDistanceScale, prev.Grass.SwayDistanceScale);

        EXPECT_GE(p.ShadowAndPost.ShadowDistanceScale, prev.ShadowAndPost.ShadowDistanceScale);
        EXPECT_GE(static_cast<uint32>(p.ShadowAndPost.AmbientOcclusionQuality),
                  static_cast<uint32>(prev.ShadowAndPost.AmbientOcclusionQuality));
        EXPECT_GE(static_cast<uint32>(p.ShadowAndPost.SurfaceBlendQuality),
                  static_cast<uint32>(prev.ShadowAndPost.SurfaceBlendQuality));

        EXPECT_GE(static_cast<uint8>(p.AssetQuality.ShaderTier),
                  static_cast<uint8>(prev.AssetQuality.ShaderTier));
        EXPECT_LE(p.AssetQuality.MeshLodBias, prev.AssetQuality.MeshLodBias);
        EXPECT_GE(p.AssetQuality.MaxTextureSize, prev.AssetQuality.MaxTextureSize);
    }

    EXPECT_FALSE(defaults.Tiers[0].RayTracing.Enabled);
    EXPECT_FALSE(defaults.Tiers[1].RayTracing.Enabled);
    EXPECT_FALSE(defaults.Tiers[2].RayTracing.Enabled);
    EXPECT_TRUE(defaults.Tiers[3].RayTracing.Enabled);
    EXPECT_TRUE(defaults.Tiers[4].RayTracing.Enabled);
    EXPECT_EQ(defaults.Tiers[0].AssetQuality.CompressionFamily, TextureCompressionFamily::ASTC);
    EXPECT_EQ(defaults.Tiers[1].AssetQuality.CompressionFamily, TextureCompressionFamily::ASTC);
    EXPECT_EQ(defaults.Tiers[2].AssetQuality.CompressionFamily, TextureCompressionFamily::BCn);
}

TEST(DeviceTierProfileDefaults, PerformancePreferenceAndBudgetHelpersClampCorrectly)
{
    const DeviceTierProfileSet defaults = DeviceTierProfileSet::Defaults();
    const DeviceTierProfile& desktop = defaults.Tiers[static_cast<std::size_t>(DeviceTier::Desktop)];

    const DeviceTierProfile autoProf =
        DeviceTierProfileSet::ApplyPerformancePreference(desktop, PerformancePreference::Auto);
    EXPECT_EQ(autoProf.RayTracing, desktop.RayTracing);
    EXPECT_EQ(autoProf.VolumetricFog, desktop.VolumetricFog);
    EXPECT_EQ(autoProf.Ocean, desktop.Ocean);
    EXPECT_EQ(autoProf.Grass, desktop.Grass);
    EXPECT_EQ(autoProf.AssetQuality, desktop.AssetQuality);

    const DeviceTierProfile perf =
        DeviceTierProfileSet::ApplyPerformancePreference(desktop, PerformancePreference::Performance);
    const DeviceTierProfile balanced =
        DeviceTierProfileSet::ApplyPerformancePreference(desktop, PerformancePreference::Balanced);
    const DeviceTierProfile quality =
        DeviceTierProfileSet::ApplyPerformancePreference(desktop, PerformancePreference::Quality);

    EXPECT_GE(perf.TargetFps, 60.0f);
    EXPECT_GE(balanced.TargetFps, 60.0f);
    EXPECT_GE(quality.TargetFps, 60.0f);
    EXPECT_EQ(perf.Quality.RenderScaleMode, Engine::Renderer::DynamicResolutionMode::Dynamic);
    EXPECT_GE(perf.Quality.DynamicResolutionTargetFps, 60.0f);
    EXPECT_EQ(balanced.Quality.RenderScaleMode, Engine::Renderer::DynamicResolutionMode::Dynamic);
    EXPECT_GE(balanced.Quality.DynamicResolutionTargetFps, 60.0f);

    EXPECT_FALSE(perf.RayTracing.Enabled);
    EXPECT_TRUE(balanced.RayTracing.Enabled);
    EXPECT_FALSE(balanced.RayTracing.ReflectionsAllowed);
    EXPECT_FALSE(balanced.RayTracing.PathTracingAllowed);
    EXPECT_TRUE(quality.RayTracing.Enabled);
    EXPECT_TRUE(quality.RayTracing.PathTracingAllowed);
    EXPECT_LE(perf.RayTracing.GiRaysPerProbe, balanced.RayTracing.GiRaysPerProbe);
    EXPECT_LE(balanced.RayTracing.GiRaysPerProbe, quality.RayTracing.GiRaysPerProbe);

    EXPECT_GE(perf.VolumetricFog.XyCellSizePixels, balanced.VolumetricFog.XyCellSizePixels);
    EXPECT_GE(balanced.VolumetricFog.XyCellSizePixels, quality.VolumetricFog.XyCellSizePixels);
    EXPECT_LE(perf.VolumetricFog.ZSliceCount, balanced.VolumetricFog.ZSliceCount);
    EXPECT_LE(balanced.VolumetricFog.ZSliceCount, quality.VolumetricFog.ZSliceCount);

    EXPECT_LE(static_cast<uint32>(perf.Ocean.Quality), static_cast<uint32>(balanced.Ocean.Quality));
    EXPECT_LE(static_cast<uint32>(balanced.Ocean.Quality), static_cast<uint32>(quality.Ocean.Quality));

    EXPECT_LE(perf.Grass.DensityScale, balanced.Grass.DensityScale);
    EXPECT_LE(balanced.Grass.DensityScale, quality.Grass.DensityScale);

    EXPECT_LE(perf.UpdateBudget.Groups[0].MaxFull, balanced.UpdateBudget.Groups[0].MaxFull);
    EXPECT_LE(balanced.UpdateBudget.Groups[0].MaxFull, quality.UpdateBudget.Groups[0].MaxFull);

    // Performance bias never enables ray tracing on a non-RT tier.
    const DeviceTierProfile& handheld = defaults.Tiers[static_cast<std::size_t>(DeviceTier::Handheld)];
    const DeviceTierProfile handheldQuality =
        DeviceTierProfileSet::ApplyPerformancePreference(handheld, PerformancePreference::Quality);
    EXPECT_FALSE(handheldQuality.RayTracing.Enabled);

    // RayTracingBudgetProfile clamp helpers.
    Engine::Renderer::ResolvedPathTracingSettings pt{};
    pt.Enabled = true;
    pt.MaxBounces = 12;
    pt.SamplesPerPixel = 16;
    pt.DenoiseIterations = 10;
    perf.RayTracing.ClampPathTracingSettings(pt);
    EXPECT_FALSE(pt.Enabled);

    pt.Enabled = true;
    desktop.RayTracing.ClampPathTracingSettings(pt);
    EXPECT_TRUE(pt.Enabled);
    EXPECT_EQ(pt.MaxBounces, static_cast<int32>(desktop.RayTracing.PathTracingMaxBounces));
    EXPECT_EQ(pt.SamplesPerPixel, static_cast<int32>(desktop.RayTracing.PathTracingSamplesPerPixel));
    EXPECT_EQ(pt.DenoiseIterations, static_cast<int32>(desktop.RayTracing.PathTracingMaxDenoisePasses));

    EXPECT_EQ(perf.RayTracing.ResolveShadowMode(Components::DirectionalShadowMode::RayTraced, true),
              Components::DirectionalShadowMode::Cascades);
    EXPECT_EQ(desktop.RayTracing.ResolveShadowMode(Components::DirectionalShadowMode::RayTraced, false),
              Components::DirectionalShadowMode::Cascades);
    EXPECT_EQ(desktop.RayTracing.ResolveShadowMode(Components::DirectionalShadowMode::RayTraced, true),
              Components::DirectionalShadowMode::RayTraced);
    EXPECT_EQ(balanced.RayTracing.ResolveShadowQuality(Components::RayTracedShadowQuality::Quality),
              Components::RayTracedShadowQuality::Performance);
    EXPECT_EQ(desktop.RayTracing.ResolveShadowQuality(Components::RayTracedShadowQuality::Quality),
              Components::RayTracedShadowQuality::Quality);
    EXPECT_EQ(perf.RayTracing.ResolveAoSamplesPerPixel(4u), 0u);
    EXPECT_EQ(desktop.RayTracing.ResolveAoSamplesPerPixel(8u), desktop.RayTracing.AoSamplesPerPixel);
    EXPECT_EQ(balanced.RayTracing.ResolveReflectionSamplesPerPixel(4u), 0u);
    EXPECT_EQ(desktop.RayTracing.ResolveReflectionSamplesPerPixel(8u),
              desktop.RayTracing.ReflectionSamplesPerPixel);

    // VolumetricFogProfile::ApplyTo
    Engine::Renderer::VolumetricFogSettings fogSettings{};
    fogSettings.enabled = true;
    fogSettings.maxDistance = 200.0f;
    fogSettings.temporalEnabled = true;
    fogSettings.filterEnabled = true;
    perf.VolumetricFog.ApplyTo(fogSettings);
    EXPECT_TRUE(fogSettings.enabled);
    EXPECT_EQ(fogSettings.xyCellSizePixels, perf.VolumetricFog.XyCellSizePixels);
    EXPECT_EQ(fogSettings.zSliceCount, perf.VolumetricFog.ZSliceCount);
    EXPECT_NEAR(fogSettings.maxDistance, 200.0f * perf.VolumetricFog.MaxDistanceScale, 1e-3f);
    EXPECT_FALSE(fogSettings.temporalEnabled);
    EXPECT_FALSE(fogSettings.filterEnabled);

    DeviceTierProfile::VolumetricFogProfile disabledFog{};
    disabledFog.Enabled = false;
    disabledFog.ApplyTo(fogSettings);
    EXPECT_FALSE(fogSettings.enabled);
}

TEST(DeviceTierProfileDefaults, AssetTierOverrideTableExactFallbackAndClear)
{
    const GUID base = GUID::Generate();
    const GUID mobileRepl = GUID::Generate();
    const GUID handheldRepl = GUID::Generate();
    const GUID replacement2 = GUID::Generate();

    AssetTierOverrideTable table;
    EXPECT_EQ(table.Resolve(base, DeviceTier::Desktop), base);

    table.SetOverride(base, DeviceTier::Mobile, mobileRepl);
    table.SetOverride(base, DeviceTier::Handheld, handheldRepl);
    EXPECT_EQ(table.Entries().size(), 2u);

    EXPECT_EQ(table.Resolve(base, DeviceTier::Mobile), mobileRepl);
    EXPECT_EQ(table.Resolve(base, DeviceTier::HandheldLow, true), mobileRepl);
    EXPECT_EQ(table.Resolve(base, DeviceTier::HandheldLow, false), base);
    EXPECT_EQ(table.Resolve(base, DeviceTier::Handheld), handheldRepl);
    EXPECT_EQ(table.Resolve(base, DeviceTier::Desktop, true), handheldRepl);
    EXPECT_EQ(table.Resolve(base, DeviceTier::Desktop, false), base);

    table.SetOverride(base, DeviceTier::Handheld, replacement2);
    EXPECT_EQ(table.Entries().size(), 2u);
    EXPECT_EQ(table.Resolve(base, DeviceTier::Handheld), replacement2);

    table.ClearOverride(base, DeviceTier::Handheld);
    EXPECT_EQ(table.Entries().size(), 1u);
    EXPECT_EQ(table.Resolve(base, DeviceTier::Handheld, true), mobileRepl);

    table.SetOverride(base, DeviceTier::Mobile, GUID::Null());
    EXPECT_TRUE(table.Entries().empty());
}

TEST(DeviceTierProfileDefaults, ResolveTextureCookOutputForFamilyHandlesAllFamilies)
{
    TextureCookSettings color{};
    color.Compression = TextureCookCompression::Auto;
    color.Usage = TextureCookUsage::Color;

    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::BCn, true, true),
              TextureCookOutput::BC7);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::Auto, true, true),
              TextureCookOutput::BC7);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::BCn, false, true),
              TextureCookOutput::Uncompressed);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::ASTC, false, true),
              TextureCookOutput::UASTC);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, true, TextureCompressionFamily::ASTC, false, true),
              TextureCookOutput::Uncompressed);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::ASTC, false, false),
              TextureCookOutput::Uncompressed);
    EXPECT_EQ(ResolveTextureCookOutputForFamily(color, false, TextureCompressionFamily::Uncompressed, true, true),
              TextureCookOutput::Uncompressed);
}

TEST_F(DeviceTierProfileTest, UpdateBudgetForCurrentDeviceFollowsCustomResolverEnvAndManualOverride)
{
    {
        ScopedEnvVar clearEnv("GE_DEVICE_TIER", nullptr);
        ScopedDeviceTierResolver resolver(&ResolveHandheldLow);
        EXPECT_EQ(ResolveDetectedDeviceTier(), DeviceTier::HandheldLow);
        const Components::UpdateBudget budget = Components::UpdateBudget::ForCurrentDevice();
        EXPECT_EQ(budget.Groups[0].MaxFull, Components::UpdateBudget::HandheldLow().Groups[0].MaxFull);
    }

    {
        ScopedEnvVar clearEnv("GE_DEVICE_TIER", nullptr);
        ScopedDeviceTierResolver resolver(&ResolveEmpty);
        EXPECT_EQ(ResolveDetectedDeviceTier(), DeviceTier::Desktop);
    }

    {
        ScopedDeviceTierResolver resolver(&ResolveCompactDesktop);
        ScopedEnvVar forceEnv("GE_DEVICE_TIER", "mobile");
        EXPECT_EQ(ResolveDetectedDeviceTier(), DeviceTier::Mobile);
        const Components::UpdateBudget budget = Components::UpdateBudget::ForCurrentDevice();
        EXPECT_EQ(budget.Groups[0].MaxFull, Components::UpdateBudget::Mobile().Groups[0].MaxFull);
    }

    {
        ScopedEnvVar clearEnv("GE_DEVICE_TIER", nullptr);
        ScopedDeviceTierResolver resolver(&ResolveCompactDesktop);
        DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
        manager.SetManualTierOverride(DeviceTier::Mobile);
        const Components::UpdateBudget budget = Components::UpdateBudget::ForCurrentDevice();
        EXPECT_EQ(budget.Groups[0].MaxFull, Components::UpdateBudget::Mobile().Groups[0].MaxFull);
        manager.SetManualTierOverride(std::nullopt);
    }
}

TEST_F(DeviceTierProfileTest, ApplyActiveProfileUpdatesPlayerSettingsWorldAndRenderServices)
{
    ScopedNextGenRenderOptions restoreOptions;
    ScopedEnvVar clearDenoiser("GE_DENOISER_MODE", nullptr);
    ScopedEnvVar clearUpscale("GE_DENOISED_UPSCALE_MODE", nullptr);
    ScopedEnvVar clearFroxel("GE_VOLUMETRIC_FROXEL_MODE", nullptr);

    DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
    manager.SetManualTierOverride(DeviceTier::Handheld);
    manager.SetPerformancePreference(PerformancePreference::Performance);

    Engine::Renderer::RenderServices renderer;
    auto& surfaceBlend = renderer.EnsureFeature<Engine::Renderer::SurfaceBlendFeature>();
    ECS::World world;
    Components::UpdateBudget seeded{};
    seeded.FrameCounter = 42u;
    world.SetSingleton(seeded);

    PlayerSettings& playerSettings = EngineCore::GetInstance().GetPlayerSettings();
    Settings::PlayerSettingsHost::SetTargets(playerSettings, [&renderer] {
        Settings::PlayerSettingsTargets targets;
        targets.Renderers.push_back(&renderer);
        return targets;
    });

    const DeviceTierProfile expected = manager.GetActiveProfile();
    manager.ApplyActiveProfile(&playerSettings, &world, &renderer);

    EXPECT_EQ(playerSettings.GetQuality().RenderScaleMode, expected.Quality.RenderScaleMode);
    EXPECT_FLOAT_EQ(playerSettings.GetQuality().LodErrorBudgetPx, expected.Quality.LodErrorBudgetPx);
    EXPECT_EQ(playerSettings.GetQuality().VirtualMaterialPoolBudgetMB, expected.Quality.VirtualMaterialPoolBudgetMB);

    const Components::UpdateBudget* worldBudget = world.GetSingleton<Components::UpdateBudget>();
    ASSERT_NE(worldBudget, nullptr);
    EXPECT_EQ(worldBudget->FrameCounter, 42u);
    EXPECT_EQ(worldBudget->Groups[0].MaxFull, expected.UpdateBudget.Groups[0].MaxFull);

    EXPECT_EQ(renderer.GetDynamicResolutionMode(), expected.Quality.RenderScaleMode);
    EXPECT_FLOAT_EQ(renderer.GetLODErrorBudgetPx(), expected.Quality.LodErrorBudgetPx);
    EXPECT_EQ(Rendering::Passes::GetDenoiserMode(), expected.Denoiser.Mode);
    EXPECT_EQ(Rendering::Passes::GetDenoisedUpscaleMode(), expected.Denoiser.UpscaleMode);
    EXPECT_EQ(Rendering::Passes::GetVolumetricFroxelLightingMode(), expected.VolumetricFog.FroxelLighting);
    EXPECT_EQ(surfaceBlend.GetProjectSettings().Quality, expected.ShadowAndPost.SurfaceBlendQuality);
}

TEST_F(DeviceTierProfileTest, GameConfigRoundTripsAndPreservesDefaultsWhenKeysAreMissing)
{
    TestUtils::ScopedTempDir temp(TestUtils::MakeUniqueTempDirectory("lucia-device-profiles-config-"));
    const std::filesystem::path configPath = temp.Path() / "game.config";

    GameConfig saved;
    saved.defaultPerformancePreference = PerformancePreference::Balanced;
    saved.deviceProfiles = DeviceTierProfileSet::Defaults();
    auto& mobile = saved.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Mobile)];
    mobile.TargetFps = 90.0f;
    mobile.Ocean.Quality = Ocean::OceanQuality::Medium;
    mobile.VolumetricFog.ZSliceCount = 72u;
    mobile.AssetQuality.MaxTextureSize = 512u;
    const GUID baseAsset = GUID::Generate();
    const GUID replacementAsset = GUID::Generate();
    saved.deviceProfiles.AssetOverrides.SetOverride(baseAsset, DeviceTier::Mobile, replacementAsset);

    ASSERT_TRUE(SaveGameConfig(configPath, saved));
    const GameConfig loaded = LoadGameConfig(configPath);
    EXPECT_EQ(loaded.defaultPerformancePreference, PerformancePreference::Balanced);
    const auto& loadedMobile = loaded.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Mobile)];
    EXPECT_FLOAT_EQ(loadedMobile.TargetFps, 90.0f);
    EXPECT_EQ(loadedMobile.Ocean.Quality, Ocean::OceanQuality::Medium);
    EXPECT_EQ(loadedMobile.VolumetricFog.ZSliceCount, 72u);
    EXPECT_EQ(loadedMobile.AssetQuality.MaxTextureSize, 512u);
    EXPECT_EQ(loaded.deviceProfiles.AssetOverrides.Resolve(baseAsset, DeviceTier::Mobile, false), replacementAsset);

    // Rain, PostProcess, and shadow extras round-trip.
    {
        GameConfig richSaved;
        richSaved.deviceProfiles = DeviceTierProfileSet::Defaults();
        auto& handheld = richSaved.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Handheld)];
        handheld.Rain.Enabled = false;
        handheld.Rain.IntensityScale = 0.25f;
        handheld.Rain.LensRainAllowed = false;
        handheld.PostProcess.VolumetricCloudsMaxQuality = 0;
        handheld.PostProcess.SsrMaxSteps = 12;
        handheld.PostProcess.BloomMaxOctaves = 2;
        handheld.PostProcess.DofAllowed = false;
        handheld.PostProcess.MotionBlurMaxSamples = 4;
        handheld.PostProcess.SubsurfaceMaxHalfKernelTaps = 3;
        handheld.ShadowAndPost.ScreenSpaceShadowsAllowed = false;
        handheld.ShadowAndPost.DistanceFieldShadowsAllowed = false;
        handheld.ShadowAndPost.DistanceFieldAoAllowed = false;
        const std::filesystem::path richPath = temp.Path() / "rich.config";
        ASSERT_TRUE(SaveGameConfig(richPath, richSaved));
        const GameConfig richLoaded = LoadGameConfig(richPath);
        const auto& lh = richLoaded.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Handheld)];
        EXPECT_FALSE(lh.Rain.Enabled);
        EXPECT_FLOAT_EQ(lh.Rain.IntensityScale, 0.25f);
        EXPECT_FALSE(lh.Rain.LensRainAllowed);
        EXPECT_EQ(lh.PostProcess.VolumetricCloudsMaxQuality, 0);
        EXPECT_EQ(lh.PostProcess.SsrMaxSteps, 12);
        EXPECT_EQ(lh.PostProcess.BloomMaxOctaves, 2);
        EXPECT_FALSE(lh.PostProcess.DofAllowed);
        EXPECT_EQ(lh.PostProcess.MotionBlurMaxSamples, 4);
        EXPECT_EQ(lh.PostProcess.SubsurfaceMaxHalfKernelTaps, 3);
        EXPECT_FALSE(lh.ShadowAndPost.ScreenSpaceShadowsAllowed);
        EXPECT_FALSE(lh.ShadowAndPost.DistanceFieldShadowsAllowed);
        EXPECT_FALSE(lh.ShadowAndPost.DistanceFieldAoAllowed);
    }

    // Backwards compatibility: missing keys keep defaults.
    const std::filesystem::path legacyPath = temp.Path() / "legacy.config";
    {
        std::ofstream out(legacyPath);
        out << R"({"gameName":"Legacy"})";
    }
    const GameConfig legacy = LoadGameConfig(legacyPath);
    EXPECT_EQ(legacy.defaultPerformancePreference, PerformancePreference::Auto);
    EXPECT_FLOAT_EQ(legacy.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Desktop)].TargetFps, 60.0f);
    EXPECT_TRUE(legacy.deviceProfiles.AssetOverrides.Entries().empty());

    // LoadProjectGameConfig reads deviceProfiles and defaultPerformancePreference.
    const std::filesystem::path projectSettingsPath = ProjectSettingsFilePath(temp.Path());
    std::filesystem::create_directories(projectSettingsPath.parent_path());
    {
        nlohmann::json projectDoc = nlohmann::json::object();
        nlohmann::json dp = nlohmann::json::object();
        saved.deviceProfiles.WriteTo(dp);
        projectDoc["deviceProfiles"] = std::move(dp);
        projectDoc["defaultPerformancePreference"] = "performance";
        std::ofstream out(projectSettingsPath);
        out << projectDoc.dump(2);
    }
    const GameConfig projectCfg = LoadProjectGameConfig(temp.Path());
    EXPECT_EQ(projectCfg.defaultPerformancePreference, PerformancePreference::Performance);
    EXPECT_FLOAT_EQ(projectCfg.deviceProfiles.Tiers[static_cast<std::size_t>(DeviceTier::Mobile)].TargetFps, 90.0f);
    EXPECT_EQ(projectCfg.deviceProfiles.AssetOverrides.Resolve(baseAsset, DeviceTier::Mobile, false), replacementAsset);
}

TEST_F(DeviceTierProfileTest, ScriptApiRoundTripsThroughGeneratedTable)
{
    ScopedEnvVar clearEnv("GE_DEVICE_TIER", nullptr);
    ScopedDeviceTierResolver resolver(&ResolveCompactDesktop);
    const GE_DeviceProfile_Table_v1& table = DeviceProfileTable();

    ScriptApi::DeviceTier detected = ScriptApi::DeviceTier::Desktop;
    ASSERT_EQ(table.GetDetectedTier(&detected), GE_Result_Ok);
    EXPECT_EQ(detected, ScriptApi::DeviceTier::CompactDesktop);

    std::uint8_t hasOverride = 1u;
    ASSERT_EQ(table.HasManualTierOverride(&hasOverride), GE_Result_Ok);
    EXPECT_EQ(hasOverride, 0u);

    ASSERT_EQ(table.SetManualTierOverride(ScriptApi::DeviceTier::Mobile), GE_Result_Ok);
    ASSERT_EQ(table.HasManualTierOverride(&hasOverride), GE_Result_Ok);
    EXPECT_EQ(hasOverride, 1u);

    ScriptApi::DeviceTier active = ScriptApi::DeviceTier::Desktop;
    ASSERT_EQ(table.GetActiveTier(&active), GE_Result_Ok);
    EXPECT_EQ(active, ScriptApi::DeviceTier::Mobile);

    ASSERT_EQ(table.SetPerformancePreference(ScriptApi::PerformancePreference::Quality), GE_Result_Ok);
    ScriptApi::PerformancePreference pref = ScriptApi::PerformancePreference::Auto;
    ASSERT_EQ(table.GetPerformancePreference(&pref), GE_Result_Ok);
    EXPECT_EQ(pref, ScriptApi::PerformancePreference::Quality);

    float targetFps = 0.0f;
    ASSERT_EQ(table.GetActiveTargetFps(&targetFps), GE_Result_Ok);
    EXPECT_GE(targetFps, 60.0f);

    ScriptApi::RayTracingBudgetSettings rt{};
    ASSERT_EQ(table.GetActiveRayTracingBudget(&rt), GE_Result_Ok);
    EXPECT_FALSE(rt.Enabled);

    ScriptApi::VolumetricFogQualitySettings fog{};
    ASSERT_EQ(table.GetActiveVolumetricFogSettings(&fog), GE_Result_Ok);
    EXPECT_TRUE(fog.Enabled);

    ScriptApi::OceanQualitySettings ocean{};
    ASSERT_EQ(table.GetActiveOceanSettings(&ocean), GE_Result_Ok);
    EXPECT_EQ(ocean.Quality, static_cast<std::uint32_t>(Ocean::OceanQuality::Medium));

    ScriptApi::GrassQualitySettings grass{};
    ASSERT_EQ(table.GetActiveGrassSettings(&grass), GE_Result_Ok);
    EXPECT_GT(grass.DensityScale, 0.0f);

    ScriptApi::AssetQualitySettings asset{};
    ASSERT_EQ(table.GetActiveAssetQuality(&asset), GE_Result_Ok);
    EXPECT_EQ(asset.CompressionFamily, ScriptApi::TextureCompressionFamily::ASTC);

    ASSERT_EQ(table.ApplyActiveProfile(), GE_Result_Ok);
    ASSERT_EQ(table.ClearManualTierOverride(), GE_Result_Ok);
    ASSERT_EQ(table.GetActiveTier(&active), GE_Result_Ok);
    EXPECT_EQ(active, ScriptApi::DeviceTier::CompactDesktop);
}

TEST_F(DeviceTierProfileTest, DefaultsKeepExperimentalNextGenOffAndApplyNeverEnablesThem)
{
    ScopedNextGenRenderOptions restoreOptions;
    ScopedEnvVar clearDenoiser("GE_DENOISER_MODE", nullptr);
    ScopedEnvVar clearUpscale("GE_DENOISED_UPSCALE_MODE", nullptr);
    ScopedEnvVar clearFroxel("GE_VOLUMETRIC_FROXEL_MODE", nullptr);

    const DeviceTierProfileSet defaults = DeviceTierProfileSet::Defaults();
    for (std::size_t i = 0; i < kDeviceTierCount; ++i)
    {
        const DeviceTierProfile& p = defaults.Tiers[i];
        EXPECT_EQ(p.Denoiser.Mode, Rendering::Passes::DenoiserMode::Off) << "tier=" << i;
        EXPECT_EQ(p.Denoiser.UpscaleMode, Rendering::Passes::DenoisedUpscaleMode::Off) << "tier=" << i;
        EXPECT_EQ(p.VolumetricFog.FroxelLighting, Rendering::Passes::VolumetricFroxelLightingMode::Off)
            << "tier=" << i;

        const DeviceTierProfile q =
            DeviceTierProfileSet::ApplyPerformancePreference(p, PerformancePreference::Quality);
        EXPECT_EQ(q.Denoiser.Mode, Rendering::Passes::DenoiserMode::Off) << "quality tier=" << i;
        EXPECT_EQ(q.Denoiser.UpscaleMode, Rendering::Passes::DenoisedUpscaleMode::Off) << "quality tier=" << i;
        EXPECT_EQ(q.VolumetricFog.FroxelLighting, Rendering::Passes::VolumetricFroxelLightingMode::Off)
            << "quality tier=" << i;
    }

    // Even a custom profile requesting experimental next-gen passes must never flip Off -> On.
    Rendering::Passes::SetDenoiserMode(Rendering::Passes::DenoiserMode::Off);
    Rendering::Passes::SetDenoisedUpscaleMode(Rendering::Passes::DenoisedUpscaleMode::Off);
    Rendering::Passes::SetVolumetricFroxelLightingMode(Rendering::Passes::VolumetricFroxelLightingMode::Off);

    DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
    DeviceTierProfile custom = defaults.Tiers[static_cast<std::size_t>(DeviceTier::Desktop)];
    custom.Denoiser.Mode = Rendering::Passes::DenoiserMode::SpatiotemporalSVGF;
    custom.Denoiser.UpscaleMode = Rendering::Passes::DenoisedUpscaleMode::Auto;
    custom.VolumetricFog.FroxelLighting = Rendering::Passes::VolumetricFroxelLightingMode::Unified;
    manager.SetProfile(DeviceTier::Desktop, custom);
    manager.SetManualTierOverride(DeviceTier::Desktop);

    Engine::Renderer::RenderServices renderer;
    manager.ApplyActiveProfile(nullptr, nullptr, &renderer);
    EXPECT_EQ(Rendering::Passes::GetDenoiserMode(), Rendering::Passes::DenoiserMode::Off);
    EXPECT_EQ(Rendering::Passes::GetDenoisedUpscaleMode(), Rendering::Passes::DenoisedUpscaleMode::Off);
    EXPECT_EQ(Rendering::Passes::GetVolumetricFroxelLightingMode(),
              Rendering::Passes::VolumetricFroxelLightingMode::Off);

    // When a pass IS already enabled, a tier that sets Off must cap it down to Off.
    Rendering::Passes::SetDenoiserMode(Rendering::Passes::DenoiserMode::SpatiotemporalSVGF);
    Rendering::Passes::SetDenoisedUpscaleMode(Rendering::Passes::DenoisedUpscaleMode::Auto);
    Rendering::Passes::SetVolumetricFroxelLightingMode(Rendering::Passes::VolumetricFroxelLightingMode::Unified);
    manager.SetManualTierOverride(DeviceTier::Mobile);
    manager.ApplyActiveProfile(nullptr, nullptr, &renderer);
    EXPECT_EQ(Rendering::Passes::GetDenoiserMode(), Rendering::Passes::DenoiserMode::Off);
    EXPECT_EQ(Rendering::Passes::GetDenoisedUpscaleMode(), Rendering::Passes::DenoisedUpscaleMode::Off);
    EXPECT_EQ(Rendering::Passes::GetVolumetricFroxelLightingMode(),
              Rendering::Passes::VolumetricFroxelLightingMode::Off);
}

TEST_F(DeviceTierProfileTest, ApplyActiveProfilePublishesRenderBudgetAndClampsAllSubsystems)
{
    DeviceProfileManager& manager = EngineCore::GetInstance().GetDeviceProfileManager();
    manager.SetManualTierOverride(DeviceTier::Mobile);
    manager.SetPerformancePreference(PerformancePreference::Auto);

    Engine::Renderer::RenderServices renderer;
    manager.ApplyActiveProfile(nullptr, nullptr, &renderer);
    const Engine::Renderer::DeviceRenderBudget* budget = renderer.GetDeviceRenderBudget();
    ASSERT_NE(budget, nullptr);
    EXPECT_FALSE(budget->RayTracingEnabled);
    EXPECT_FALSE(budget->VolumetricCloudsAllowed);
    EXPECT_FALSE(budget->SsrAllowed);
    EXPECT_FALSE(budget->AoAllowed);
    EXPECT_FALSE(budget->DofAllowed);
    EXPECT_FALSE(budget->MotionBlurAllowed);
    EXPECT_FALSE(budget->SubsurfaceAllowed);
    EXPECT_FALSE(budget->LensRainAllowed);
    EXPECT_FALSE(budget->OceanPlanarReflectionsAllowed);
    EXPECT_FALSE(budget->OceanRefractionAllowed);
    EXPECT_FALSE(budget->OceanUnderwaterCausticsAllowed);
    EXPECT_FLOAT_EQ(budget->GrassDensityScale, 0.35f);
    EXPECT_FLOAT_EQ(budget->GrassDistanceScale, 0.40f);

    Engine::Renderer::PostProcessSettings pp{};
    pp.VolumetricFogIntensity = 1.0f;
    pp.VolumetricFogXYCellSizePixels = 8;
    pp.VolumetricFogZSliceCount = 128;
    pp.VolumetricFogMaxDistance = 200.0f;
    pp.VolumetricFogTemporalEnabled = 1;
    pp.FogGlowEnabled = 1;
    pp.FogGlowIntensity = 0.5f;
    pp.CloudsDensityMultiplier = 1.0f;
    pp.CloudsQuality = 3;
    pp.RainSettingsActive = 1;
    pp.RainIntensity = 1.0f;
    pp.LensRainIntensity = 0.8f;
    pp.SSSRIntensity = 1.0f;
    pp.ReflectionMode = 2;
    pp.AOIntensity = 1.0f;
    pp.AOMode = 1;
    pp.BloomOctaves = 6;
    pp.BloomDepthVeilEnabled = 1;
    pp.DofIntensity = 1.0f;
    pp.MotionBlurIntensity = 1.0f;
    pp.SubsurfaceScatterScale = 1.0f;
    pp.SurfaceBlendQuality = static_cast<int32>(Components::SurfaceBlendQuality::Ultra);
    renderer.SetWorldPostProcessSettings(1u, pp);

    const auto& clampedPp = renderer.GetWorldPostProcessSettings(1u);
    EXPECT_GE(clampedPp.VolumetricFogXYCellSizePixels, 16);
    EXPECT_LE(clampedPp.VolumetricFogZSliceCount, 48);
    EXPECT_LT(clampedPp.VolumetricFogMaxDistance, 200.0f);
    EXPECT_EQ(clampedPp.VolumetricFogTemporalEnabled, 0);
    EXPECT_EQ(clampedPp.FogGlowEnabled, 0);
    EXPECT_FLOAT_EQ(clampedPp.CloudsDensityMultiplier, 0.0f);
    EXPECT_FLOAT_EQ(clampedPp.RainIntensity, 0.45f);
    EXPECT_FLOAT_EQ(clampedPp.LensRainIntensity, 0.0f);
    EXPECT_FLOAT_EQ(clampedPp.SSSRIntensity, 0.0f);
    EXPECT_EQ(clampedPp.ReflectionMode, 0);
    EXPECT_FLOAT_EQ(clampedPp.AOIntensity, 0.0f);
    EXPECT_LE(clampedPp.BloomOctaves, 3);
    EXPECT_EQ(clampedPp.BloomDepthVeilEnabled, 0);
    EXPECT_FLOAT_EQ(clampedPp.DofIntensity, 0.0f);
    EXPECT_FLOAT_EQ(clampedPp.MotionBlurIntensity, 0.0f);
    EXPECT_FLOAT_EQ(clampedPp.SubsurfaceScatterScale, 0.0f);
    EXPECT_EQ(clampedPp.SurfaceBlendQuality, static_cast<int32>(Components::SurfaceBlendQuality::Low));

    // ShadowSettings: Grid5x5 (enum 0) costs MORE than Grid3x3 (enum 1) and must still be clamped to Grid3x3.
    Engine::Renderer::ResolvedShadowSettings shadows{};
    shadows.HasOverride = true;
    shadows.Mode = Components::DirectionalShadowMode::RayTraced;
    shadows.Filter = Components::DirectionalShadowFilter::Grid5x5;
    shadows.MaxShadowDistance = 200.0f;
    shadows.ScreenSpaceShadows = true;
    shadows.DistanceFieldShadows = true;
    shadows.DistanceFieldAO = true;
    renderer.SetWorldShadowSettings(1u, shadows);
    const auto& clampedShadows = renderer.GetWorldShadowSettings(1u);
    EXPECT_EQ(clampedShadows.Mode, Components::DirectionalShadowMode::Cascades);
    EXPECT_EQ(clampedShadows.Filter, Components::DirectionalShadowFilter::Grid3x3);
    EXPECT_NEAR(clampedShadows.MaxShadowDistance, 90.0f, 1e-3f);
    EXPECT_FALSE(clampedShadows.ScreenSpaceShadows);
    EXPECT_FALSE(clampedShadows.DistanceFieldShadows);
    EXPECT_FALSE(clampedShadows.DistanceFieldAO);

    // Path tracing disabled on Mobile.
    Engine::Renderer::ResolvedPathTracingSettings pt{};
    pt.Enabled = true;
    renderer.SetWorldPathTracingSettings(1u, pt);
    EXPECT_FALSE(renderer.GetWorldPathTracingSettings(1u).Enabled);

    renderer.ClearDeviceRenderBudget();
    EXPECT_EQ(renderer.GetDeviceRenderBudget(), nullptr);
}

} // namespace
