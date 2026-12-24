#include "Engine/Settings/DeviceTierProfile.h"

#include "Assets/TextureCook.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/DeviceRenderBudget.h"
#include "Engine/Rendering/DynamicResolutionController.h"
#include "Engine/Rendering/LodProjectSettings.h"
#include "Engine/Rendering/NextGenRenderProjectSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ResolvedPathTracingSettings.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialProjectSettings.h"
#include "Engine/Rendering/VolumetricFogSettings.h"
#include "Engine/Settings/PlayerSettings.h"
#include "Mathematics/Interpolation.h"
#include "Platform/DeviceScriptApi.h"
#include "Platform/Display.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include <nlohmann/json.hpp>

namespace GameEngine::Settings
{
namespace
{

std::atomic<DeviceTierResolverFn> g_DeviceTierResolver{nullptr};

std::size_t TierIndex(DeviceTier tier)
{
    const std::size_t idx = static_cast<std::size_t>(tier);
    return idx < kDeviceTierCount ? idx : static_cast<std::size_t>(DeviceTier::Desktop);
}

DeviceTier SanitizeTier(DeviceTier tier)
{
    return static_cast<std::size_t>(tier) < kDeviceTierCount ? tier : DeviceTier::Desktop;
}

PerformancePreference SanitizePreference(PerformancePreference preference)
{
    switch (preference)
    {
    case PerformancePreference::Auto:
    case PerformancePreference::Performance:
    case PerformancePreference::Balanced:
    case PerformancePreference::Quality:
        return preference;
    }
    return PerformancePreference::Auto;
}

std::string NormalizeToken(std::string_view token)
{
    std::string out;
    out.reserve(token.size());
    for (char ch : token)
    {
        if (ch == '-' || ch == '_' || ch == ' ')
            continue;
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool HasEnvOverride(const char* name)
{
    const char* raw = std::getenv(name);
    return raw != nullptr && raw[0] != '\0';
}

template <typename T>
T StepUpEnum(T value, T maxValue)
{
    const auto raw = static_cast<uint32>(value);
    const auto maxRaw = static_cast<uint32>(maxValue);
    return static_cast<T>(std::min(raw + 1u, maxRaw));
}

template <typename T>
T StepDownEnum(T value)
{
    const auto raw = static_cast<uint32>(value);
    return static_cast<T>(raw > 0u ? raw - 1u : 0u);
}

uint32 ScaleBudgetDown(uint32 value)
{
    return std::max(1u, (value * 3u) / 4u);
}

uint32 ScaleBudgetUp(uint32 value)
{
    return std::max(1u, (value * 5u + 3u) / 4u);
}

uint32 ClampPoolBudgetStep(uint32 mb)
{
    const uint32 clamped = std::clamp(mb,
                                      Rendering::VirtualMaterialProjectSettings::kMinPoolBudgetMB,
                                      Rendering::VirtualMaterialProjectSettings::kMaxPoolBudgetMB);
    return std::max(Rendering::VirtualMaterialProjectSettings::kMinPoolBudgetMB, (clamped / 8u) * 8u);
}

float SnapToStep(float value, float step)
{
    return std::round(value / step) * step;
}

void ReadBool(const nlohmann::json& obj, const char* key, bool& out)
{
    if (const auto it = obj.find(key); it != obj.end() && it->is_boolean())
        out = it->get<bool>();
}

void ReadFloat(const nlohmann::json& obj, const char* key, float& out)
{
    if (const auto it = obj.find(key); it != obj.end() && it->is_number())
    {
        const float value = it->get<float>();
        if (std::isfinite(value))
            out = value;
    }
}

void ReadU32(const nlohmann::json& obj, const char* key, uint32& out)
{
    if (const auto it = obj.find(key);
        it != obj.end() && (it->is_number_integer() || it->is_number_unsigned()))
    {
        const int64_t raw = it->get<int64_t>();
        if (raw >= 0)
            out = static_cast<uint32>(std::min<uint64_t>(static_cast<uint64_t>(raw), 0xFFFFFFFFull));
    }
}

void ReadU8(const nlohmann::json& obj, const char* key, uint8& out)
{
    if (const auto it = obj.find(key);
        it != obj.end() && (it->is_number_integer() || it->is_number_unsigned()))
    {
        const int64_t raw = it->get<int64_t>();
        if (raw >= 0)
            out = static_cast<uint8>(std::min<int64_t>(raw, 255));
    }
}

void ReadI32(const nlohmann::json& obj, const char* key, int32& out)
{
    if (const auto it = obj.find(key);
        it != obj.end() && (it->is_number_integer() || it->is_number_unsigned()))
    {
        const int64_t raw = it->get<int64_t>();
        out = static_cast<int32>(std::clamp<int64_t>(raw, -2147483647LL, 2147483647LL));
    }
}

const char* OceanQualityToToken(Ocean::OceanQuality quality)
{
    switch (quality)
    {
    case Ocean::OceanQuality::Low:
        return "low";
    case Ocean::OceanQuality::Medium:
        return "medium";
    case Ocean::OceanQuality::High:
        return "high";
    }
    return "high";
}

bool TryParseOceanQuality(std::string_view token, Ocean::OceanQuality& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "low")
    {
        out = Ocean::OceanQuality::Low;
        return true;
    }
    if (normalized == "medium")
    {
        out = Ocean::OceanQuality::Medium;
        return true;
    }
    if (normalized == "high")
    {
        out = Ocean::OceanQuality::High;
        return true;
    }
    return false;
}

const char* GtaoQualityToToken(Engine::Renderer::GtaoQuality quality)
{
    switch (quality)
    {
    case Engine::Renderer::GtaoQuality::Medium:
        return "medium";
    case Engine::Renderer::GtaoQuality::High:
        return "high";
    case Engine::Renderer::GtaoQuality::Ultra:
        return "ultra";
    }
    return "medium";
}

const char* SurfaceBlendQualityToToken(Components::SurfaceBlendQuality quality)
{
    switch (quality)
    {
    case Components::SurfaceBlendQuality::Low:
        return "low";
    case Components::SurfaceBlendQuality::Medium:
        return "medium";
    case Components::SurfaceBlendQuality::High:
        return "high";
    case Components::SurfaceBlendQuality::Ultra:
        return "ultra";
    }
    return "medium";
}

bool TryParseSurfaceBlendQuality(std::string_view token, Components::SurfaceBlendQuality& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "low")
    {
        out = Components::SurfaceBlendQuality::Low;
        return true;
    }
    if (normalized == "medium")
    {
        out = Components::SurfaceBlendQuality::Medium;
        return true;
    }
    if (normalized == "high")
    {
        out = Components::SurfaceBlendQuality::High;
        return true;
    }
    if (normalized == "ultra")
    {
        out = Components::SurfaceBlendQuality::Ultra;
        return true;
    }
    return false;
}

const char* ShadowFilterToToken(Components::DirectionalShadowFilter filter)
{
    switch (filter)
    {
    case Components::DirectionalShadowFilter::Grid5x5:
        return "grid5x5";
    case Components::DirectionalShadowFilter::Grid3x3:
        return "grid3x3";
    case Components::DirectionalShadowFilter::PoissonPCF:
        return "poissonpcf";
    case Components::DirectionalShadowFilter::PCSS:
        return "pcss";
    case Components::DirectionalShadowFilter::MSM4:
        return "msm4";
    case Components::DirectionalShadowFilter::DilatedPCF:
        return "dilatedpcf";
    }
    return "pcss";
}

bool TryParseShadowFilter(std::string_view token, Components::DirectionalShadowFilter& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "grid5x5")
    {
        out = Components::DirectionalShadowFilter::Grid5x5;
        return true;
    }
    if (normalized == "grid3x3")
    {
        out = Components::DirectionalShadowFilter::Grid3x3;
        return true;
    }
    if (normalized == "poissonpcf")
    {
        out = Components::DirectionalShadowFilter::PoissonPCF;
        return true;
    }
    if (normalized == "pcss")
    {
        out = Components::DirectionalShadowFilter::PCSS;
        return true;
    }
    if (normalized == "msm4")
    {
        out = Components::DirectionalShadowFilter::MSM4;
        return true;
    }
    if (normalized == "dilatedpcf")
    {
        out = Components::DirectionalShadowFilter::DilatedPCF;
        return true;
    }
    return false;
}

const char* RayTracedShadowQualityToToken(Components::RayTracedShadowQuality quality)
{
    switch (quality)
    {
    case Components::RayTracedShadowQuality::Performance:
        return "performance";
    case Components::RayTracedShadowQuality::Quality:
        return "quality";
    }
    return "performance";
}

bool TryParseRayTracedShadowQuality(std::string_view token, Components::RayTracedShadowQuality& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "performance")
    {
        out = Components::RayTracedShadowQuality::Performance;
        return true;
    }
    if (normalized == "quality")
    {
        out = Components::RayTracedShadowQuality::Quality;
        return true;
    }
    return false;
}

bool TryParseDynamicResolutionMode(std::string_view token, Engine::Renderer::DynamicResolutionMode& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "off" || normalized == "native")
    {
        out = Engine::Renderer::DynamicResolutionMode::Off;
        return true;
    }
    if (normalized == "fixed")
    {
        out = Engine::Renderer::DynamicResolutionMode::Fixed;
        return true;
    }
    if (normalized == "dynamic")
    {
        out = Engine::Renderer::DynamicResolutionMode::Dynamic;
        return true;
    }
    return false;
}

const char* FxaaQualityToToken(Engine::Renderer::FxaaQuality quality)
{
    return quality == Engine::Renderer::FxaaQuality::Fast ? "fast" : "quality";
}

bool TryParseFxaaQuality(std::string_view token, Engine::Renderer::FxaaQuality& out)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "fast")
    {
        out = Engine::Renderer::FxaaQuality::Fast;
        return true;
    }
    if (normalized == "quality")
    {
        out = Engine::Renderer::FxaaQuality::Quality;
        return true;
    }
    return false;
}

nlohmann::json WriteProfileJson(const DeviceTierProfile& profile)
{
    using json = nlohmann::json;
    json out = json::object();
    out["targetFps"] = profile.TargetFps;

    json quality = json::object();
    quality["antiAliasing"] = Rendering::ToAAModeToken(profile.Quality.AntiAliasing);
    quality["msaaSamples"] = profile.Quality.MsaaSamples;
    quality["fxaaQuality"] = FxaaQualityToToken(profile.Quality.FxaaQuality);
    quality["renderScaleMode"] = Engine::Renderer::ToString(profile.Quality.RenderScaleMode);
    quality["renderScale"] = profile.Quality.RenderScale;
    quality["dynamicResolutionTargetFps"] = profile.Quality.DynamicResolutionTargetFps;
    quality["drawWorldAtFullDensity"] = profile.Quality.DrawWorldAtFullDensity;
    quality["lodErrorBudgetPx"] = profile.Quality.LodErrorBudgetPx;
    quality["virtualMaterialPoolBudgetMB"] = profile.Quality.VirtualMaterialPoolBudgetMB;
    quality["virtualMaterialMipBias"] = profile.Quality.VirtualMaterialMipBias;
    out["quality"] = std::move(quality);

    json updateBudget = json::array();
    for (std::size_t i = 0; i < Components::UpdateBudget::kGroupCount; ++i)
    {
        const auto& g = profile.UpdateBudget.Groups[i];
        json entry = json::object();
        entry["maxFull"] = g.MaxFull;
        entry["maxReduced"] = g.MaxReduced;
        entry["maxMinimal"] = g.MaxMinimal;
        entry["reducedTickDivider"] = g.ReducedTickDivider;
        entry["minimalTickDivider"] = g.MinimalTickDivider;
        entry["reducedScoreThreshold"] = g.ReducedScoreThreshold;
        entry["minimalScoreThreshold"] = g.MinimalScoreThreshold;
        entry["dormantScoreThreshold"] = g.DormantScoreThreshold;
        updateBudget.push_back(std::move(entry));
    }
    out["updateBudget"] = std::move(updateBudget);

    json denoiser = json::object();
    denoiser["mode"] = Rendering::NextGenDenoiserModeToToken(profile.Denoiser.Mode);
    denoiser["upscaleMode"] = Rendering::NextGenDenoisedUpscaleModeToToken(profile.Denoiser.UpscaleMode);
    denoiser["spatialPasses"] = profile.Denoiser.SpatialPasses;
    denoiser["temporalAccumulation"] = profile.Denoiser.TemporalAccumulation;
    out["denoiser"] = std::move(denoiser);

    json rt = json::object();
    rt["enabled"] = profile.RayTracing.Enabled;
    rt["shadowsAllowed"] = profile.RayTracing.ShadowsAllowed;
    rt["shadowQuality"] = RayTracedShadowQualityToToken(profile.RayTracing.ShadowQuality);
    rt["ambientOcclusionAllowed"] = profile.RayTracing.AmbientOcclusionAllowed;
    rt["aoSamplesPerPixel"] = profile.RayTracing.AoSamplesPerPixel;
    rt["reflectionsAllowed"] = profile.RayTracing.ReflectionsAllowed;
    rt["reflectionMode"] = profile.RayTracing.ReflectionMode;
    rt["reflectionSamplesPerPixel"] = profile.RayTracing.ReflectionSamplesPerPixel;
    rt["pathTracingAllowed"] = profile.RayTracing.PathTracingAllowed;
    rt["pathTracingMaxBounces"] = profile.RayTracing.PathTracingMaxBounces;
    rt["pathTracingSamplesPerPixel"] = profile.RayTracing.PathTracingSamplesPerPixel;
    rt["pathTracingMaxDenoisePasses"] = profile.RayTracing.PathTracingMaxDenoisePasses;
    rt["giRaysPerProbe"] = profile.RayTracing.GiRaysPerProbe;
    rt["giProbesUpdatedPerFrame"] = profile.RayTracing.GiProbesUpdatedPerFrame;
    rt["maxTraceDistanceMeters"] = profile.RayTracing.MaxTraceDistanceMeters;
    rt["maxBlasUpdatesPerFrame"] = profile.RayTracing.MaxBlasUpdatesPerFrame;
    out["rayTracing"] = std::move(rt);

    json fog = json::object();
    fog["enabled"] = profile.VolumetricFog.Enabled;
    fog["xyCellSizePixels"] = profile.VolumetricFog.XyCellSizePixels;
    fog["zSliceCount"] = profile.VolumetricFog.ZSliceCount;
    fog["maxDistanceScale"] = profile.VolumetricFog.MaxDistanceScale;
    fog["temporalEnabled"] = profile.VolumetricFog.TemporalEnabled;
    fog["filterEnabled"] = profile.VolumetricFog.FilterEnabled;
    fog["froxelLighting"] = Rendering::NextGenVolumetricFroxelModeToToken(profile.VolumetricFog.FroxelLighting);
    out["volumetricFog"] = std::move(fog);

    json ocean = json::object();
    ocean["quality"] = OceanQualityToToken(profile.Ocean.Quality);
    ocean["geometryDownSampleFactor"] = profile.Ocean.GeometryDownSampleFactor;
    ocean["planarReflectionsAllowed"] = profile.Ocean.PlanarReflectionsAllowed;
    ocean["refractionAllowed"] = profile.Ocean.RefractionAllowed;
    ocean["underwaterCausticsAllowed"] = profile.Ocean.UnderwaterCausticsAllowed;
    out["ocean"] = std::move(ocean);

    json grass = json::object();
    grass["densityScale"] = profile.Grass.DensityScale;
    grass["distanceScale"] = profile.Grass.DistanceScale;
    grass["castShadows"] = profile.Grass.CastShadows;
    grass["swayDistanceScale"] = profile.Grass.SwayDistanceScale;
    out["grass"] = std::move(grass);

    json rain = json::object();
    rain["enabled"] = profile.Rain.Enabled;
    rain["intensityScale"] = profile.Rain.IntensityScale;
    rain["lensRainAllowed"] = profile.Rain.LensRainAllowed;
    out["rain"] = std::move(rain);

    json postProcess = json::object();
    postProcess["volumetricCloudsAllowed"] = profile.PostProcess.VolumetricCloudsAllowed;
    postProcess["volumetricCloudsMaxQuality"] = profile.PostProcess.VolumetricCloudsMaxQuality;
    postProcess["ssrAllowed"] = profile.PostProcess.SsrAllowed;
    postProcess["ssrMaxSteps"] = profile.PostProcess.SsrMaxSteps;
    postProcess["ssrMaxSampleQuality"] = profile.PostProcess.SsrMaxSampleQuality;
    postProcess["ssrMultiBounceAllowed"] = profile.PostProcess.SsrMultiBounceAllowed;
    postProcess["aoAllowed"] = profile.PostProcess.AoAllowed;
    postProcess["bloomMaxOctaves"] = profile.PostProcess.BloomMaxOctaves;
    postProcess["bloomDepthVeilAllowed"] = profile.PostProcess.BloomDepthVeilAllowed;
    postProcess["fogGlowAllowed"] = profile.PostProcess.FogGlowAllowed;
    postProcess["fogGlowMaxQuality"] = profile.PostProcess.FogGlowMaxQuality;
    postProcess["fogGlowMaxOctaves"] = profile.PostProcess.FogGlowMaxOctaves;
    postProcess["dofAllowed"] = profile.PostProcess.DofAllowed;
    postProcess["dofMaxSamplingQuality"] = profile.PostProcess.DofMaxSamplingQuality;
    postProcess["motionBlurAllowed"] = profile.PostProcess.MotionBlurAllowed;
    postProcess["motionBlurMaxSamples"] = profile.PostProcess.MotionBlurMaxSamples;
    postProcess["subsurfaceAllowed"] = profile.PostProcess.SubsurfaceAllowed;
    postProcess["subsurfaceMaxHalfKernelTaps"] = profile.PostProcess.SubsurfaceMaxHalfKernelTaps;
    out["postProcess"] = std::move(postProcess);

    json shadowPost = json::object();
    shadowPost["shadowFilter"] = ShadowFilterToToken(profile.ShadowAndPost.ShadowFilter);
    shadowPost["shadowDistanceScale"] = profile.ShadowAndPost.ShadowDistanceScale;
    shadowPost["screenSpaceShadowsAllowed"] = profile.ShadowAndPost.ScreenSpaceShadowsAllowed;
    shadowPost["distanceFieldShadowsAllowed"] = profile.ShadowAndPost.DistanceFieldShadowsAllowed;
    shadowPost["distanceFieldAoAllowed"] = profile.ShadowAndPost.DistanceFieldAoAllowed;
    shadowPost["ambientOcclusionQuality"] = GtaoQualityToToken(profile.ShadowAndPost.AmbientOcclusionQuality);
    shadowPost["surfaceBlendQuality"] = SurfaceBlendQualityToToken(profile.ShadowAndPost.SurfaceBlendQuality);
    out["shadowAndPost"] = std::move(shadowPost);

    json asset = json::object();
    asset["shaderTier"] = ShaderQualityTierToToken(profile.AssetQuality.ShaderTier);
    asset["meshLodBias"] = profile.AssetQuality.MeshLodBias;
    asset["maxTextureSize"] = profile.AssetQuality.MaxTextureSize;
    asset["compressionFamily"] = TextureCompressionFamilyToToken(profile.AssetQuality.CompressionFamily);
    out["assetQuality"] = std::move(asset);

    return out;
}

void ReadProfileJson(const nlohmann::json& src, DeviceTierProfile& profile)
{
    if (!src.is_object())
        return;

    ReadFloat(src, "targetFps", profile.TargetFps);

    if (const auto it = src.find("quality"); it != src.end() && it->is_object())
    {
        const auto& q = *it;
        if (const auto aa = q.find("antiAliasing"); aa != q.end() && aa->is_string())
            profile.Quality.AntiAliasing = Rendering::ParseAAModeToken(aa->get_ref<const std::string&>());
        ReadU32(q, "msaaSamples", profile.Quality.MsaaSamples);
        if (const auto fxaa = q.find("fxaaQuality"); fxaa != q.end() && fxaa->is_string())
            TryParseFxaaQuality(fxaa->get_ref<const std::string&>(), profile.Quality.FxaaQuality);
        if (const auto mode = q.find("renderScaleMode"); mode != q.end() && mode->is_string())
            TryParseDynamicResolutionMode(mode->get_ref<const std::string&>(), profile.Quality.RenderScaleMode);
        ReadFloat(q, "renderScale", profile.Quality.RenderScale);
        ReadFloat(q, "dynamicResolutionTargetFps", profile.Quality.DynamicResolutionTargetFps);
        ReadBool(q, "drawWorldAtFullDensity", profile.Quality.DrawWorldAtFullDensity);
        ReadFloat(q, "lodErrorBudgetPx", profile.Quality.LodErrorBudgetPx);
        ReadU32(q, "virtualMaterialPoolBudgetMB", profile.Quality.VirtualMaterialPoolBudgetMB);
        ReadFloat(q, "virtualMaterialMipBias", profile.Quality.VirtualMaterialMipBias);
    }

    if (const auto it = src.find("updateBudget"); it != src.end() && it->is_array())
    {
        const std::size_t count = std::min(it->size(), Components::UpdateBudget::kGroupCount);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& entry = (*it)[i];
            if (!entry.is_object())
                continue;
            auto& g = profile.UpdateBudget.Groups[i];
            ReadU32(entry, "maxFull", g.MaxFull);
            ReadU32(entry, "maxReduced", g.MaxReduced);
            ReadU32(entry, "maxMinimal", g.MaxMinimal);
            ReadU8(entry, "reducedTickDivider", g.ReducedTickDivider);
            ReadU8(entry, "minimalTickDivider", g.MinimalTickDivider);
            ReadFloat(entry, "reducedScoreThreshold", g.ReducedScoreThreshold);
            ReadFloat(entry, "minimalScoreThreshold", g.MinimalScoreThreshold);
            ReadFloat(entry, "dormantScoreThreshold", g.DormantScoreThreshold);
        }
    }

    if (const auto it = src.find("denoiser"); it != src.end() && it->is_object())
    {
        const auto& d = *it;
        if (const auto mode = d.find("mode"); mode != d.end() && mode->is_string())
            Rendering::TryParseNextGenDenoiserMode(mode->get_ref<const std::string&>(), profile.Denoiser.Mode);
        if (const auto up = d.find("upscaleMode"); up != d.end() && up->is_string())
            Rendering::TryParseNextGenDenoisedUpscaleMode(up->get_ref<const std::string&>(),
                                                           profile.Denoiser.UpscaleMode);
        ReadU32(d, "spatialPasses", profile.Denoiser.SpatialPasses);
        ReadBool(d, "temporalAccumulation", profile.Denoiser.TemporalAccumulation);
    }

    if (const auto it = src.find("rayTracing"); it != src.end() && it->is_object())
    {
        const auto& rt = *it;
        ReadBool(rt, "enabled", profile.RayTracing.Enabled);
        ReadBool(rt, "shadowsAllowed", profile.RayTracing.ShadowsAllowed);
        if (const auto sq = rt.find("shadowQuality"); sq != rt.end() && sq->is_string())
            TryParseRayTracedShadowQuality(sq->get_ref<const std::string&>(), profile.RayTracing.ShadowQuality);
        ReadBool(rt, "ambientOcclusionAllowed", profile.RayTracing.AmbientOcclusionAllowed);
        ReadU32(rt, "aoSamplesPerPixel", profile.RayTracing.AoSamplesPerPixel);
        ReadBool(rt, "reflectionsAllowed", profile.RayTracing.ReflectionsAllowed);
        ReadU8(rt, "reflectionMode", profile.RayTracing.ReflectionMode);
        profile.RayTracing.ReflectionMode = std::min<uint8>(profile.RayTracing.ReflectionMode, 2u);
        ReadU32(rt, "reflectionSamplesPerPixel", profile.RayTracing.ReflectionSamplesPerPixel);
        ReadBool(rt, "pathTracingAllowed", profile.RayTracing.PathTracingAllowed);
        ReadU32(rt, "pathTracingMaxBounces", profile.RayTracing.PathTracingMaxBounces);
        ReadU32(rt, "pathTracingSamplesPerPixel", profile.RayTracing.PathTracingSamplesPerPixel);
        ReadU32(rt, "pathTracingMaxDenoisePasses", profile.RayTracing.PathTracingMaxDenoisePasses);
        ReadU32(rt, "giRaysPerProbe", profile.RayTracing.GiRaysPerProbe);
        ReadU32(rt, "giProbesUpdatedPerFrame", profile.RayTracing.GiProbesUpdatedPerFrame);
        ReadFloat(rt, "maxTraceDistanceMeters", profile.RayTracing.MaxTraceDistanceMeters);
        ReadU32(rt, "maxBlasUpdatesPerFrame", profile.RayTracing.MaxBlasUpdatesPerFrame);
    }

    if (const auto it = src.find("volumetricFog"); it != src.end() && it->is_object())
    {
        const auto& fog = *it;
        ReadBool(fog, "enabled", profile.VolumetricFog.Enabled);
        ReadU32(fog, "xyCellSizePixels", profile.VolumetricFog.XyCellSizePixels);
        ReadU32(fog, "zSliceCount", profile.VolumetricFog.ZSliceCount);
        ReadFloat(fog, "maxDistanceScale", profile.VolumetricFog.MaxDistanceScale);
        ReadBool(fog, "temporalEnabled", profile.VolumetricFog.TemporalEnabled);
        ReadBool(fog, "filterEnabled", profile.VolumetricFog.FilterEnabled);
        if (const auto f = fog.find("froxelLighting"); f != fog.end() && f->is_string())
            Rendering::TryParseNextGenVolumetricFroxelMode(f->get_ref<const std::string&>(),
                                                           profile.VolumetricFog.FroxelLighting);
    }

    if (const auto it = src.find("ocean"); it != src.end() && it->is_object())
    {
        const auto& ocean = *it;
        if (const auto q = ocean.find("quality"); q != ocean.end() && q->is_string())
            TryParseOceanQuality(q->get_ref<const std::string&>(), profile.Ocean.Quality);
        ReadU32(ocean, "geometryDownSampleFactor", profile.Ocean.GeometryDownSampleFactor);
        ReadBool(ocean, "planarReflectionsAllowed", profile.Ocean.PlanarReflectionsAllowed);
        ReadBool(ocean, "refractionAllowed", profile.Ocean.RefractionAllowed);
        ReadBool(ocean, "underwaterCausticsAllowed", profile.Ocean.UnderwaterCausticsAllowed);
    }

    if (const auto it = src.find("grass"); it != src.end() && it->is_object())
    {
        const auto& grass = *it;
        ReadFloat(grass, "densityScale", profile.Grass.DensityScale);
        ReadFloat(grass, "distanceScale", profile.Grass.DistanceScale);
        ReadBool(grass, "castShadows", profile.Grass.CastShadows);
        ReadFloat(grass, "swayDistanceScale", profile.Grass.SwayDistanceScale);
    }

    if (const auto it = src.find("rain"); it != src.end() && it->is_object())
    {
        const auto& rain = *it;
        ReadBool(rain, "enabled", profile.Rain.Enabled);
        ReadFloat(rain, "intensityScale", profile.Rain.IntensityScale);
        ReadBool(rain, "lensRainAllowed", profile.Rain.LensRainAllowed);
    }

    if (const auto it = src.find("postProcess"); it != src.end() && it->is_object())
    {
        const auto& pp = *it;
        ReadBool(pp, "volumetricCloudsAllowed", profile.PostProcess.VolumetricCloudsAllowed);
        ReadI32(pp, "volumetricCloudsMaxQuality", profile.PostProcess.VolumetricCloudsMaxQuality);
        profile.PostProcess.VolumetricCloudsMaxQuality =
            std::clamp(profile.PostProcess.VolumetricCloudsMaxQuality, 0, 3);
        ReadBool(pp, "ssrAllowed", profile.PostProcess.SsrAllowed);
        ReadI32(pp, "ssrMaxSteps", profile.PostProcess.SsrMaxSteps);
        profile.PostProcess.SsrMaxSteps = std::max(0, profile.PostProcess.SsrMaxSteps);
        ReadI32(pp, "ssrMaxSampleQuality", profile.PostProcess.SsrMaxSampleQuality);
        profile.PostProcess.SsrMaxSampleQuality = std::clamp(profile.PostProcess.SsrMaxSampleQuality, 0, 2);
        ReadBool(pp, "ssrMultiBounceAllowed", profile.PostProcess.SsrMultiBounceAllowed);
        ReadBool(pp, "aoAllowed", profile.PostProcess.AoAllowed);
        ReadI32(pp, "bloomMaxOctaves", profile.PostProcess.BloomMaxOctaves);
        profile.PostProcess.BloomMaxOctaves = std::clamp(profile.PostProcess.BloomMaxOctaves, 1, 8);
        ReadBool(pp, "bloomDepthVeilAllowed", profile.PostProcess.BloomDepthVeilAllowed);
        ReadBool(pp, "fogGlowAllowed", profile.PostProcess.FogGlowAllowed);
        ReadI32(pp, "fogGlowMaxQuality", profile.PostProcess.FogGlowMaxQuality);
        profile.PostProcess.FogGlowMaxQuality = std::clamp(profile.PostProcess.FogGlowMaxQuality, 0, 2);
        ReadI32(pp, "fogGlowMaxOctaves", profile.PostProcess.FogGlowMaxOctaves);
        profile.PostProcess.FogGlowMaxOctaves = std::clamp(profile.PostProcess.FogGlowMaxOctaves, 1, 6);
        ReadBool(pp, "dofAllowed", profile.PostProcess.DofAllowed);
        ReadI32(pp, "dofMaxSamplingQuality", profile.PostProcess.DofMaxSamplingQuality);
        profile.PostProcess.DofMaxSamplingQuality = std::clamp(profile.PostProcess.DofMaxSamplingQuality, 0, 2);
        ReadBool(pp, "motionBlurAllowed", profile.PostProcess.MotionBlurAllowed);
        ReadI32(pp, "motionBlurMaxSamples", profile.PostProcess.MotionBlurMaxSamples);
        profile.PostProcess.MotionBlurMaxSamples = std::max(1, profile.PostProcess.MotionBlurMaxSamples);
        ReadBool(pp, "subsurfaceAllowed", profile.PostProcess.SubsurfaceAllowed);
        ReadI32(pp, "subsurfaceMaxHalfKernelTaps", profile.PostProcess.SubsurfaceMaxHalfKernelTaps);
        profile.PostProcess.SubsurfaceMaxHalfKernelTaps = std::max(1, profile.PostProcess.SubsurfaceMaxHalfKernelTaps);
    }

    if (const auto it = src.find("shadowAndPost"); it != src.end() && it->is_object())
    {
        const auto& sp = *it;
        if (const auto f = sp.find("shadowFilter"); f != sp.end() && f->is_string())
            TryParseShadowFilter(f->get_ref<const std::string&>(), profile.ShadowAndPost.ShadowFilter);
        ReadFloat(sp, "shadowDistanceScale", profile.ShadowAndPost.ShadowDistanceScale);
        ReadBool(sp, "screenSpaceShadowsAllowed", profile.ShadowAndPost.ScreenSpaceShadowsAllowed);
        ReadBool(sp, "distanceFieldShadowsAllowed", profile.ShadowAndPost.DistanceFieldShadowsAllowed);
        ReadBool(sp, "distanceFieldAoAllowed", profile.ShadowAndPost.DistanceFieldAoAllowed);
        if (const auto ao = sp.find("ambientOcclusionQuality"); ao != sp.end() && ao->is_string())
        {
            const std::string lower = NormalizeToken(ao->get_ref<const std::string&>());
            Engine::Renderer::ParseGtaoQuality(lower, profile.ShadowAndPost.AmbientOcclusionQuality);
        }
        if (const auto sb = sp.find("surfaceBlendQuality"); sb != sp.end() && sb->is_string())
            TryParseSurfaceBlendQuality(sb->get_ref<const std::string&>(),
                                        profile.ShadowAndPost.SurfaceBlendQuality);
    }

    if (const auto it = src.find("assetQuality"); it != src.end() && it->is_object())
    {
        const auto& asset = *it;
        if (const auto s = asset.find("shaderTier"); s != asset.end() && s->is_string())
            TryParseShaderQualityTier(s->get_ref<const std::string&>(), profile.AssetQuality.ShaderTier);
        ReadFloat(asset, "meshLodBias", profile.AssetQuality.MeshLodBias);
        ReadU32(asset, "maxTextureSize", profile.AssetQuality.MaxTextureSize);
        if (const auto c = asset.find("compressionFamily"); c != asset.end() && c->is_string())
            TryParseTextureCompressionFamily(c->get_ref<const std::string&>(),
                                             profile.AssetQuality.CompressionFamily);
    }
}

} // namespace

const char* DeviceTierToToken(DeviceTier tier)
{
    switch (tier)
    {
    case DeviceTier::Mobile:
        return "mobile";
    case DeviceTier::HandheldLow:
        return "handheldLow";
    case DeviceTier::Handheld:
        return "handheld";
    case DeviceTier::CompactDesktop:
        return "compactDesktop";
    case DeviceTier::Desktop:
        return "desktop";
    }
    return "desktop";
}

bool TryParseDeviceTier(std::string_view token, DeviceTier& outTier)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "mobile")
    {
        outTier = DeviceTier::Mobile;
        return true;
    }
    if (normalized == "handheldlow")
    {
        outTier = DeviceTier::HandheldLow;
        return true;
    }
    if (normalized == "handheld")
    {
        outTier = DeviceTier::Handheld;
        return true;
    }
    if (normalized == "compactdesktop")
    {
        outTier = DeviceTier::CompactDesktop;
        return true;
    }
    if (normalized == "desktop")
    {
        outTier = DeviceTier::Desktop;
        return true;
    }
    return false;
}

const char* PerformancePreferenceToToken(PerformancePreference preference)
{
    switch (preference)
    {
    case PerformancePreference::Auto:
        return "auto";
    case PerformancePreference::Performance:
        return "performance";
    case PerformancePreference::Balanced:
        return "balanced";
    case PerformancePreference::Quality:
        return "quality";
    }
    return "auto";
}

bool TryParsePerformancePreference(std::string_view token, PerformancePreference& outPreference)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "auto")
    {
        outPreference = PerformancePreference::Auto;
        return true;
    }
    if (normalized == "performance")
    {
        outPreference = PerformancePreference::Performance;
        return true;
    }
    if (normalized == "balanced")
    {
        outPreference = PerformancePreference::Balanced;
        return true;
    }
    if (normalized == "quality")
    {
        outPreference = PerformancePreference::Quality;
        return true;
    }
    return false;
}

const char* ShaderQualityTierToToken(ShaderQualityTier tier)
{
    switch (tier)
    {
    case ShaderQualityTier::Low:
        return "low";
    case ShaderQualityTier::Medium:
        return "medium";
    case ShaderQualityTier::High:
        return "high";
    case ShaderQualityTier::Ultra:
        return "ultra";
    }
    return "high";
}

bool TryParseShaderQualityTier(std::string_view token, ShaderQualityTier& outTier)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "low")
    {
        outTier = ShaderQualityTier::Low;
        return true;
    }
    if (normalized == "medium")
    {
        outTier = ShaderQualityTier::Medium;
        return true;
    }
    if (normalized == "high")
    {
        outTier = ShaderQualityTier::High;
        return true;
    }
    if (normalized == "ultra")
    {
        outTier = ShaderQualityTier::Ultra;
        return true;
    }
    return false;
}

const char* TextureCompressionFamilyToToken(TextureCompressionFamily family)
{
    switch (family)
    {
    case TextureCompressionFamily::Auto:
        return "auto";
    case TextureCompressionFamily::BCn:
        return "bcn";
    case TextureCompressionFamily::ASTC:
        return "astc";
    case TextureCompressionFamily::Uncompressed:
        return "uncompressed";
    }
    return "auto";
}

bool TryParseTextureCompressionFamily(std::string_view token, TextureCompressionFamily& outFamily)
{
    const std::string normalized = NormalizeToken(token);
    if (normalized == "auto")
    {
        outFamily = TextureCompressionFamily::Auto;
        return true;
    }
    if (normalized == "bcn" || normalized == "bc")
    {
        outFamily = TextureCompressionFamily::BCn;
        return true;
    }
    if (normalized == "astc")
    {
        outFamily = TextureCompressionFamily::ASTC;
        return true;
    }
    if (normalized == "uncompressed" || normalized == "none")
    {
        outFamily = TextureCompressionFamily::Uncompressed;
        return true;
    }
    return false;
}

void SetDeviceTierResolver(DeviceTierResolverFn resolver)
{
    g_DeviceTierResolver.store(resolver, std::memory_order_release);
}

void ClearDeviceTierResolver()
{
    g_DeviceTierResolver.store(nullptr, std::memory_order_release);
}

DeviceTier ResolveDetectedDeviceTier()
{
    if (const char* envTier = std::getenv("GE_DEVICE_TIER"); envTier != nullptr && envTier[0] != '\0')
    {
        DeviceTier parsed = DeviceTier::Desktop;
        if (TryParseDeviceTier(envTier, parsed))
            return parsed;
    }

    if (const DeviceTierResolverFn resolver = g_DeviceTierResolver.load(std::memory_order_acquire))
    {
        if (const std::optional<DeviceTier> resolved = resolver())
            return SanitizeTier(*resolved);
    }

#if defined(GE_PLATFORM_MOBILE)
    return DeviceTier::Mobile;
#elif defined(PLATFORM_STEAMDECK)
    return DeviceTier::Handheld;
#else
    const Platform::DeviceModel model = Platform::Script::GetModel();
    if (model == Platform::DeviceModel::SteamDeck || Platform::IsSteamDeckSession())
        return DeviceTier::Handheld;
    if (model == Platform::DeviceModel::SteamMachine)
        return DeviceTier::CompactDesktop;
    return DeviceTier::Desktop;
#endif
}

TextureCookOutput ResolveTextureCookOutputForFamily(const TextureCookSettings& settings,
                                                    bool sourceIsHDR,
                                                    TextureCompressionFamily family,
                                                    bool deviceSupportsBC,
                                                    bool encoderAvailable)
{
    switch (family)
    {
    case TextureCompressionFamily::ASTC:
        if (!sourceIsHDR && encoderAvailable && settings.Compression != TextureCookCompression::None)
            return TextureCookOutput::UASTC;
        return TextureCookOutput::Uncompressed;
    case TextureCompressionFamily::Uncompressed:
        return TextureCookOutput::Uncompressed;
    case TextureCompressionFamily::BCn:
    case TextureCompressionFamily::Auto:
        return ResolveTextureCookOutput(settings, sourceIsHDR, deviceSupportsBC, encoderAvailable);
    }
    return ResolveTextureCookOutput(settings, sourceIsHDR, deviceSupportsBC, encoderAvailable);
}

void DeviceTierProfile::RayTracingBudgetProfile::ClampPathTracingSettings(
    Engine::Renderer::ResolvedPathTracingSettings& settings) const
{
    if (!Enabled || !PathTracingAllowed)
    {
        settings.Enabled = false;
        return;
    }

    settings.MaxBounces = std::clamp(settings.MaxBounces, 0, static_cast<int32>(PathTracingMaxBounces));
    settings.SamplesPerPixel =
        std::clamp(settings.SamplesPerPixel, 1, static_cast<int32>(std::max(1u, PathTracingSamplesPerPixel)));
    settings.DenoiseIterations =
        std::clamp(settings.DenoiseIterations, 0, static_cast<int32>(PathTracingMaxDenoisePasses));
}

Components::DirectionalShadowMode DeviceTierProfile::RayTracingBudgetProfile::ResolveShadowMode(
    Components::DirectionalShadowMode requested,
    bool deviceSupportsRT) const
{
    if (requested == Components::DirectionalShadowMode::RayTraced &&
        (!Enabled || !ShadowsAllowed || !deviceSupportsRT))
    {
        return Components::DirectionalShadowMode::Cascades;
    }
    return requested;
}

Components::RayTracedShadowQuality DeviceTierProfile::RayTracingBudgetProfile::ResolveShadowQuality(
    Components::RayTracedShadowQuality requested) const
{
    return static_cast<uint32>(requested) <= static_cast<uint32>(ShadowQuality) ? requested : ShadowQuality;
}

uint32 DeviceTierProfile::RayTracingBudgetProfile::ResolveAoSamplesPerPixel(uint32 requested) const
{
    if (!Enabled || !AmbientOcclusionAllowed)
        return 0u;
    return std::min(requested, AoSamplesPerPixel);
}

uint32 DeviceTierProfile::RayTracingBudgetProfile::ResolveReflectionSamplesPerPixel(uint32 requested) const
{
    if (!Enabled || !ReflectionsAllowed || ReflectionMode == 0u)
        return 0u;
    return std::min(requested, ReflectionSamplesPerPixel);
}

void DeviceTierProfile::VolumetricFogProfile::ApplyTo(Engine::Renderer::VolumetricFogSettings& settings) const
{
    if (!Enabled)
    {
        settings.enabled = false;
        return;
    }

    settings.xyCellSizePixels = std::clamp(XyCellSizePixels, 1u, 64u);
    settings.zSliceCount = std::clamp(ZSliceCount, 8u, 256u);
    settings.maxDistance = std::max(0.01f, settings.maxDistance * std::max(0.0f, MaxDistanceScale));
    settings.temporalEnabled = settings.temporalEnabled && TemporalEnabled;
    settings.filterEnabled = settings.filterEnabled && FilterEnabled;
}

void AssetTierOverrideTable::SetOverride(const GUID& baseAsset, DeviceTier tier, const GUID& replacementAsset)
{
    if (baseAsset.IsNull())
        return;

    const DeviceTier sanitized = SanitizeTier(tier);
    if (replacementAsset.IsNull())
    {
        ClearOverride(baseAsset, sanitized);
        return;
    }

    for (AssetTierOverrideEntry& entry : m_Entries)
    {
        if (entry.BaseAsset == baseAsset && entry.Tier == sanitized)
        {
            entry.ReplacementAsset = replacementAsset;
            return;
        }
    }
    m_Entries.push_back(AssetTierOverrideEntry{baseAsset, sanitized, replacementAsset});
}

void AssetTierOverrideTable::ClearOverride(const GUID& baseAsset, DeviceTier tier)
{
    const DeviceTier sanitized = SanitizeTier(tier);
    m_Entries.erase(std::remove_if(m_Entries.begin(), m_Entries.end(),
                                   [&baseAsset, sanitized](const AssetTierOverrideEntry& entry)
                                   { return entry.BaseAsset == baseAsset && entry.Tier == sanitized; }),
                    m_Entries.end());
}

GUID AssetTierOverrideTable::Resolve(const GUID& baseAsset, DeviceTier tier, bool fallbackLowerTier) const
{
    if (baseAsset.IsNull())
        return baseAsset;

    const int startTier = static_cast<int>(TierIndex(tier));
    const int minTier = fallbackLowerTier ? 0 : startTier;
    for (int candidate = startTier; candidate >= minTier; --candidate)
    {
        const DeviceTier candidateTier = static_cast<DeviceTier>(candidate);
        for (const AssetTierOverrideEntry& entry : m_Entries)
        {
            if (entry.BaseAsset == baseAsset && entry.Tier == candidateTier)
                return entry.ReplacementAsset;
        }
    }
    return baseAsset;
}

DeviceTierProfileSet DeviceTierProfileSet::Defaults()
{
    DeviceTierProfileSet set;

    // Mobile (0) — RT off, ASTC, low memory/draw footprint, dynamic resolution targeting 60 fps.
    {
        DeviceTierProfile& p = set.Tiers[TierIndex(DeviceTier::Mobile)];
        p.TargetFps = 60.0f;
        p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::FXAA;
        p.Quality.MsaaSamples = 1u;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Fast;
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Dynamic;
        p.Quality.RenderScale = 0.70f;
        p.Quality.DynamicResolutionTargetFps = 60.0f;
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.LodErrorBudgetPx = 24.0f;
        p.Quality.VirtualMaterialPoolBudgetMB = 32u;
        p.Quality.VirtualMaterialMipBias = 1.5f;
        p.UpdateBudget = Components::UpdateBudget::ForTier(ToUpdateDeviceTier(DeviceTier::Mobile));
        p.Denoiser = {Rendering::Passes::DenoiserMode::Off,
                      Rendering::Passes::DenoisedUpscaleMode::Off, 1u, false};
        p.RayTracing.Enabled = false;
        p.RayTracing.ShadowsAllowed = false;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AmbientOcclusionAllowed = false;
        p.RayTracing.AoSamplesPerPixel = 1u;
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = 1u;
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = 1u;
        p.RayTracing.GiRaysPerProbe = 16u;
        p.RayTracing.GiProbesUpdatedPerFrame = 32u;
        p.RayTracing.MaxTraceDistanceMeters = 24.0f;
        p.RayTracing.MaxBlasUpdatesPerFrame = 0u;
        p.VolumetricFog = {true, 16u, 48u, 0.50f, false, false,
                           Rendering::Passes::VolumetricFroxelLightingMode::Off};
        p.Ocean = {Ocean::OceanQuality::Low, 4u, false, false, false};
        p.Grass = {0.35f, 0.40f, false, 0.40f};
        p.Rain = {true, 0.45f, false};
        p.PostProcess = {false, 0, false, 0, 0, false, false, 3, false, false, 0, 3, false, 0, false, 4, false, 4};
        p.ShadowAndPost = {Components::DirectionalShadowFilter::Grid3x3, 0.45f, false, false, false,
                           Engine::Renderer::GtaoQuality::Medium,
                           Components::SurfaceBlendQuality::Low};
        p.AssetQuality = {ShaderQualityTier::Low, 1.5f, 1024u, TextureCompressionFamily::ASTC};
    }

    // HandheldLow (1) — RT off, ASTC, tighter budgets, dynamic resolution targeting 60 fps.
    {
        DeviceTierProfile& p = set.Tiers[TierIndex(DeviceTier::HandheldLow)];
        p.TargetFps = 60.0f;
        p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::FXAA;
        p.Quality.MsaaSamples = 2u;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Fast;
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Dynamic;
        p.Quality.RenderScale = 0.75f;
        p.Quality.DynamicResolutionTargetFps = 60.0f;
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.LodErrorBudgetPx = 18.0f;
        p.Quality.VirtualMaterialPoolBudgetMB = 48u;
        p.Quality.VirtualMaterialMipBias = 1.0f;
        p.UpdateBudget = Components::UpdateBudget::ForTier(ToUpdateDeviceTier(DeviceTier::HandheldLow));
        p.Denoiser = {Rendering::Passes::DenoiserMode::Off,
                      Rendering::Passes::DenoisedUpscaleMode::Off, 1u, false};
        p.RayTracing.Enabled = false;
        p.RayTracing.ShadowsAllowed = false;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AmbientOcclusionAllowed = false;
        p.RayTracing.AoSamplesPerPixel = 1u;
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = 1u;
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = 1u;
        p.RayTracing.GiRaysPerProbe = 24u;
        p.RayTracing.GiProbesUpdatedPerFrame = 48u;
        p.RayTracing.MaxTraceDistanceMeters = 32.0f;
        p.RayTracing.MaxBlasUpdatesPerFrame = 2u;
        p.VolumetricFog = {true, 16u, 64u, 0.65f, true, true,
                           Rendering::Passes::VolumetricFroxelLightingMode::Off};
        p.Ocean = {Ocean::OceanQuality::Low, 3u, false, true, false};
        p.Grass = {0.50f, 0.55f, false, 0.60f};
        p.Rain = {true, 0.65f, false};
        p.PostProcess = {true, 0, false, 16, 0, false, true, 4, false, true, 1, 4, true, 0, true, 6, true, 4};
        p.ShadowAndPost = {Components::DirectionalShadowFilter::PoissonPCF, 0.60f, false, false, false,
                           Engine::Renderer::GtaoQuality::Medium,
                           Components::SurfaceBlendQuality::Low};
        p.AssetQuality = {ShaderQualityTier::Low, 1.0f, 1024u, TextureCompressionFamily::ASTC};
    }

    // Handheld (2) — RT off by default for stable 60 fps, BCn, balanced medium fidelity.
    {
        DeviceTierProfile& p = set.Tiers[TierIndex(DeviceTier::Handheld)];
        p.TargetFps = 60.0f;
        p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::TAA;
        p.Quality.MsaaSamples = 2u;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Quality;
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Dynamic;
        p.Quality.RenderScale = 0.85f;
        p.Quality.DynamicResolutionTargetFps = 60.0f;
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.LodErrorBudgetPx = 14.0f;
        p.Quality.VirtualMaterialPoolBudgetMB = 64u;
        p.Quality.VirtualMaterialMipBias = 0.5f;
        p.UpdateBudget = Components::UpdateBudget::ForTier(ToUpdateDeviceTier(DeviceTier::Handheld));
        p.Denoiser = {Rendering::Passes::DenoiserMode::Off,
                      Rendering::Passes::DenoisedUpscaleMode::Off, 2u, false};
        p.RayTracing.Enabled = false;
        p.RayTracing.ShadowsAllowed = false;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AmbientOcclusionAllowed = false;
        p.RayTracing.AoSamplesPerPixel = 1u;
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = 1u;
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = 1u;
        p.RayTracing.GiRaysPerProbe = 32u;
        p.RayTracing.GiProbesUpdatedPerFrame = 64u;
        p.RayTracing.MaxTraceDistanceMeters = 48.0f;
        p.RayTracing.MaxBlasUpdatesPerFrame = 4u;
        p.VolumetricFog = {true, 12u, 80u, 0.80f, true, true,
                           Rendering::Passes::VolumetricFroxelLightingMode::Off};
        p.Ocean = {Ocean::OceanQuality::Medium, 2u, false, true, true};
        p.Grass = {0.70f, 0.75f, false, 0.80f};
        p.Rain = {true, 0.80f, true};
        p.PostProcess = {true, 1, true, 32, 1, false, true, 5, true, true, 1, 5, true, 1, true, 8, true, 6};
        p.ShadowAndPost = {Components::DirectionalShadowFilter::PoissonPCF, 0.75f, true, false, false,
                           Engine::Renderer::GtaoQuality::Medium,
                           Components::SurfaceBlendQuality::Medium};
        p.AssetQuality = {ShaderQualityTier::Medium, 0.5f, 2048u, TextureCompressionFamily::BCn};
    }

    // CompactDesktop (3) — performance-budgeted RT shadows/AO, high ocean/fog/grass, 60 fps.
    {
        DeviceTierProfile& p = set.Tiers[TierIndex(DeviceTier::CompactDesktop)];
        p.TargetFps = 60.0f;
        p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::TAA;
        p.Quality.MsaaSamples = 4u;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Quality;
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Off;
        p.Quality.RenderScale = 1.0f;
        p.Quality.DynamicResolutionTargetFps = 60.0f;
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.LodErrorBudgetPx = 10.0f;
        p.Quality.VirtualMaterialPoolBudgetMB = 128u;
        p.Quality.VirtualMaterialMipBias = 0.0f;
        p.UpdateBudget = Components::UpdateBudget::ForTier(ToUpdateDeviceTier(DeviceTier::CompactDesktop));
        p.Denoiser = {Rendering::Passes::DenoiserMode::Off,
                      Rendering::Passes::DenoisedUpscaleMode::Off, 3u, false};
        p.RayTracing.Enabled = true;
        p.RayTracing.ShadowsAllowed = true;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AmbientOcclusionAllowed = true;
        p.RayTracing.AoSamplesPerPixel = 1u;
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = 2u;
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = 2u;
        p.RayTracing.GiRaysPerProbe = 48u;
        p.RayTracing.GiProbesUpdatedPerFrame = 96u;
        p.RayTracing.MaxTraceDistanceMeters = 96.0f;
        p.RayTracing.MaxBlasUpdatesPerFrame = 8u;
        p.VolumetricFog = {true, 8u, 96u, 0.90f, true, true,
                           Rendering::Passes::VolumetricFroxelLightingMode::Off};
        p.Ocean = {Ocean::OceanQuality::High, 1u, true, true, true};
        p.Grass = {0.90f, 0.90f, true, 0.95f};
        p.Rain = {true, 1.0f, true};
        p.PostProcess = {true, 2, true, 48, 1, false, true, 6, true, true, 2, 6, true, 2, true, 12, true, 8};
        p.ShadowAndPost = {Components::DirectionalShadowFilter::PCSS, 0.90f, true, true, true,
                           Engine::Renderer::GtaoQuality::High,
                           Components::SurfaceBlendQuality::High};
        p.AssetQuality = {ShaderQualityTier::High, 0.0f, 2048u, TextureCompressionFamily::BCn};
    }

    // Desktop (4) — full RT budget, ultra shaders/AO/surface blend, 4096px textures, 60 fps.
    {
        DeviceTierProfile& p = set.Tiers[TierIndex(DeviceTier::Desktop)];
        p.TargetFps = 60.0f;
        p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::TAA;
        p.Quality.MsaaSamples = 4u;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Quality;
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Off;
        p.Quality.RenderScale = 1.0f;
        p.Quality.DynamicResolutionTargetFps = 60.0f;
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.LodErrorBudgetPx = 8.0f;
        p.Quality.VirtualMaterialPoolBudgetMB = 256u;
        p.Quality.VirtualMaterialMipBias = 0.0f;
        p.UpdateBudget = Components::UpdateBudget::ForTier(ToUpdateDeviceTier(DeviceTier::Desktop));
        p.Denoiser = {Rendering::Passes::DenoiserMode::Off,
                      Rendering::Passes::DenoisedUpscaleMode::Off, 4u, false};
        p.RayTracing.Enabled = true;
        p.RayTracing.ShadowsAllowed = true;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Quality;
        p.RayTracing.AmbientOcclusionAllowed = true;
        p.RayTracing.AoSamplesPerPixel = 2u;
        p.RayTracing.ReflectionsAllowed = true;
        p.RayTracing.ReflectionMode = 2u;
        p.RayTracing.ReflectionSamplesPerPixel = 2u;
        p.RayTracing.PathTracingAllowed = true;
        p.RayTracing.PathTracingMaxBounces = 4u;
        p.RayTracing.PathTracingSamplesPerPixel = 2u;
        p.RayTracing.PathTracingMaxDenoisePasses = 3u;
        p.RayTracing.GiRaysPerProbe = 64u;
        p.RayTracing.GiProbesUpdatedPerFrame = 128u;
        p.RayTracing.MaxTraceDistanceMeters = 160.0f;
        p.RayTracing.MaxBlasUpdatesPerFrame = 16u;
        p.VolumetricFog = {true, 8u, 128u, 1.0f, true, true,
                           Rendering::Passes::VolumetricFroxelLightingMode::Off};
        p.Ocean = {Ocean::OceanQuality::High, 1u, true, true, true};
        p.Grass = {1.0f, 1.0f, true, 1.0f};
        p.Rain = {true, 1.0f, true};
        p.PostProcess = {true, 3, true, 64, 2, true, true, 6, true, true, 2, 6, true, 2, true, 16, true, 8};
        p.ShadowAndPost = {Components::DirectionalShadowFilter::PCSS, 1.0f, true, true, true,
                           Engine::Renderer::GtaoQuality::Ultra,
                           Components::SurfaceBlendQuality::Ultra};
        p.AssetQuality = {ShaderQualityTier::Ultra, 0.0f, 4096u, TextureCompressionFamily::BCn};
    }

    return set;
}

DeviceTierProfile DeviceTierProfileSet::ApplyPerformancePreference(const DeviceTierProfile& base,
                                                                   PerformancePreference preference)
{
    DeviceTierProfile p = base;
    switch (SanitizePreference(preference))
    {
    case PerformancePreference::Auto:
        return base;

    case PerformancePreference::Performance:
        p.TargetFps = std::max(60.0f, base.TargetFps);
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Dynamic;
        p.Quality.DynamicResolutionTargetFps =
            std::max(60.0f, std::max(base.Quality.DynamicResolutionTargetFps, p.TargetFps));
        p.Quality.RenderScale = std::clamp(std::min(base.Quality.RenderScale, 0.85f),
                                           Engine::Renderer::kMinRenderScale,
                                           Engine::Renderer::kMaxRenderScale);
        p.Quality.DrawWorldAtFullDensity = false;
        p.Quality.FxaaQuality = Engine::Renderer::FxaaQuality::Fast;
        if (p.Quality.AntiAliasing == Engine::Renderer::AntiAliasingMode::MSAA && p.Quality.MsaaSamples > 1u)
            p.Quality.AntiAliasing = Engine::Renderer::AntiAliasingMode::TAA;
        p.Quality.LodErrorBudgetPx = std::clamp(SnapToStep(base.Quality.LodErrorBudgetPx * 1.4f, 0.5f),
                                                Rendering::LodProjectSettings::kMinErrorBudgetPx,
                                                Rendering::LodProjectSettings::kMaxErrorBudgetPx);
        p.Quality.VirtualMaterialPoolBudgetMB = ClampPoolBudgetStep(base.Quality.VirtualMaterialPoolBudgetMB / 2u);
        p.Quality.VirtualMaterialMipBias = std::clamp(SnapToStep(base.Quality.VirtualMaterialMipBias + 0.5f, 0.25f),
                                                      Rendering::VirtualMaterialProjectSettings::kMinMipBias,
                                                      Rendering::VirtualMaterialProjectSettings::kMaxMipBias);

        for (auto& group : p.UpdateBudget.Groups)
        {
            group.MaxFull = ScaleBudgetDown(group.MaxFull);
            group.MaxReduced = ScaleBudgetDown(group.MaxReduced);
            group.MaxMinimal = ScaleBudgetDown(group.MaxMinimal);
            group.ReducedTickDivider = std::max<uint8>(group.ReducedTickDivider, 2u);
            group.MinimalTickDivider = std::max<uint8>(group.MinimalTickDivider, 4u);
        }

        p.Denoiser.Mode = Rendering::Passes::DenoiserMode::Off;
        p.Denoiser.UpscaleMode = base.Denoiser.UpscaleMode != Rendering::Passes::DenoisedUpscaleMode::Off
                                     ? Rendering::Passes::DenoisedUpscaleMode::Auto
                                     : Rendering::Passes::DenoisedUpscaleMode::Off;
        p.Denoiser.SpatialPasses = 1u;
        p.Denoiser.TemporalAccumulation = false;

        p.RayTracing.Enabled = false;
        p.RayTracing.ShadowsAllowed = false;
        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AmbientOcclusionAllowed = false;
        p.RayTracing.AoSamplesPerPixel = 1u;
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = std::min(base.RayTracing.PathTracingMaxBounces, 1u);
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = std::min(base.RayTracing.PathTracingMaxDenoisePasses, 1u);
        p.RayTracing.GiRaysPerProbe = std::max(8u, base.RayTracing.GiRaysPerProbe / 2u);
        p.RayTracing.GiProbesUpdatedPerFrame = std::max(8u, base.RayTracing.GiProbesUpdatedPerFrame / 2u);
        p.RayTracing.MaxTraceDistanceMeters = std::max(8.0f, base.RayTracing.MaxTraceDistanceMeters * 0.5f);
        p.RayTracing.MaxBlasUpdatesPerFrame = base.RayTracing.MaxBlasUpdatesPerFrame / 2u;

        p.VolumetricFog.XyCellSizePixels =
            std::clamp(std::max(base.VolumetricFog.XyCellSizePixels * 2u, 16u), 1u, 64u);
        p.VolumetricFog.ZSliceCount = std::clamp((base.VolumetricFog.ZSliceCount * 3u) / 4u, 8u, 256u);
        p.VolumetricFog.MaxDistanceScale = Math::Clamp01(std::max(0.25f, base.VolumetricFog.MaxDistanceScale * 0.75f));
        p.VolumetricFog.TemporalEnabled = false;
        p.VolumetricFog.FilterEnabled = false;
        p.VolumetricFog.FroxelLighting = Rendering::Passes::VolumetricFroxelLightingMode::Off;

        p.Ocean.Quality = Ocean::OceanQuality::Low;
        p.Ocean.GeometryDownSampleFactor = std::min(4u, std::max(base.Ocean.GeometryDownSampleFactor + 1u, 2u));
        p.Ocean.PlanarReflectionsAllowed = false;
        p.Ocean.UnderwaterCausticsAllowed = false;

        p.Grass.DensityScale = Math::Clamp01(std::max(0.1f, base.Grass.DensityScale * 0.65f));
        p.Grass.DistanceScale = Math::Clamp01(std::max(0.1f, base.Grass.DistanceScale * 0.70f));
        p.Grass.CastShadows = false;
        p.Grass.SwayDistanceScale = Math::Clamp01(std::max(0.1f, base.Grass.SwayDistanceScale * 0.70f));

        p.Rain.IntensityScale = Math::Clamp01(base.Rain.IntensityScale * 0.75f);
        p.Rain.LensRainAllowed = false;

        p.PostProcess.VolumetricCloudsMaxQuality = std::max(0, base.PostProcess.VolumetricCloudsMaxQuality - 1);
        p.PostProcess.SsrMaxSteps = std::min(base.PostProcess.SsrMaxSteps, 24);
        p.PostProcess.SsrMaxSampleQuality = std::min(base.PostProcess.SsrMaxSampleQuality, 0);
        p.PostProcess.SsrMultiBounceAllowed = false;
        p.PostProcess.BloomMaxOctaves = std::min(base.PostProcess.BloomMaxOctaves, 4);
        p.PostProcess.BloomDepthVeilAllowed = false;
        p.PostProcess.FogGlowMaxQuality = std::min(base.PostProcess.FogGlowMaxQuality, 1);
        p.PostProcess.FogGlowMaxOctaves = std::min(base.PostProcess.FogGlowMaxOctaves, 4);
        p.PostProcess.DofMaxSamplingQuality = std::min(base.PostProcess.DofMaxSamplingQuality, 0);
        p.PostProcess.MotionBlurMaxSamples = std::min(base.PostProcess.MotionBlurMaxSamples, 6);
        p.PostProcess.SubsurfaceMaxHalfKernelTaps = std::min(base.PostProcess.SubsurfaceMaxHalfKernelTaps, 4);

        p.ShadowAndPost.ShadowFilter = Components::DirectionalShadowFilter::Grid3x3;
        p.ShadowAndPost.ShadowDistanceScale =
            Math::Clamp01(std::max(0.25f, base.ShadowAndPost.ShadowDistanceScale * 0.75f));
        p.ShadowAndPost.ScreenSpaceShadowsAllowed = false;
        p.ShadowAndPost.DistanceFieldShadowsAllowed = false;
        p.ShadowAndPost.DistanceFieldAoAllowed = false;
        p.ShadowAndPost.AmbientOcclusionQuality = Engine::Renderer::GtaoQuality::Medium;
        p.ShadowAndPost.SurfaceBlendQuality = Components::SurfaceBlendQuality::Low;

        p.AssetQuality.ShaderTier = StepDownEnum(base.AssetQuality.ShaderTier);
        p.AssetQuality.MeshLodBias = std::min(4.0f, base.AssetQuality.MeshLodBias + 0.5f);
        p.AssetQuality.MaxTextureSize = std::max(512u, base.AssetQuality.MaxTextureSize / 2u);
        break;

    case PerformancePreference::Balanced:
        p.TargetFps = std::max(60.0f, base.TargetFps);
        p.Quality.RenderScaleMode = Engine::Renderer::DynamicResolutionMode::Dynamic;
        p.Quality.DynamicResolutionTargetFps =
            std::max(60.0f, std::max(base.Quality.DynamicResolutionTargetFps, p.TargetFps));
        p.Quality.DrawWorldAtFullDensity = false;

        p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Performance;
        p.RayTracing.AoSamplesPerPixel = std::min(base.RayTracing.AoSamplesPerPixel, 1u);
        p.RayTracing.ReflectionsAllowed = false;
        p.RayTracing.ReflectionMode = 0u;
        p.RayTracing.ReflectionSamplesPerPixel = 1u;
        p.RayTracing.PathTracingAllowed = false;
        p.RayTracing.PathTracingMaxBounces = std::min(base.RayTracing.PathTracingMaxBounces, 2u);
        p.RayTracing.PathTracingSamplesPerPixel = 1u;
        p.RayTracing.PathTracingMaxDenoisePasses = std::min(base.RayTracing.PathTracingMaxDenoisePasses, 2u);
        p.RayTracing.GiRaysPerProbe = std::max(16u, (base.RayTracing.GiRaysPerProbe * 3u) / 4u);
        p.RayTracing.GiProbesUpdatedPerFrame = std::max(16u, (base.RayTracing.GiProbesUpdatedPerFrame * 3u) / 4u);
        p.RayTracing.MaxTraceDistanceMeters = std::max(16.0f, base.RayTracing.MaxTraceDistanceMeters * 0.80f);
        p.RayTracing.MaxBlasUpdatesPerFrame = (base.RayTracing.MaxBlasUpdatesPerFrame * 3u) / 4u;

        p.VolumetricFog.XyCellSizePixels =
            std::clamp(std::max(base.VolumetricFog.XyCellSizePixels, 12u), 1u, 64u);
        p.VolumetricFog.ZSliceCount = std::clamp((base.VolumetricFog.ZSliceCount * 7u) / 8u, 8u, 256u);
        p.VolumetricFog.MaxDistanceScale = Math::Clamp01(std::max(0.25f, base.VolumetricFog.MaxDistanceScale * 0.90f));

        if (base.Ocean.Quality == Ocean::OceanQuality::High)
            p.Ocean.Quality = Ocean::OceanQuality::Medium;
        p.Ocean.PlanarReflectionsAllowed = false;

        p.Grass.DensityScale = Math::Clamp01(std::max(0.1f, base.Grass.DensityScale * 0.85f));
        p.Grass.DistanceScale = Math::Clamp01(std::max(0.1f, base.Grass.DistanceScale * 0.85f));
        p.Grass.SwayDistanceScale = Math::Clamp01(std::max(0.1f, base.Grass.SwayDistanceScale * 0.85f));

        p.Rain.IntensityScale = Math::Clamp01(base.Rain.IntensityScale * 0.90f);

        p.PostProcess.VolumetricCloudsMaxQuality = std::min(base.PostProcess.VolumetricCloudsMaxQuality, 2);
        p.PostProcess.SsrMaxSteps = std::min(base.PostProcess.SsrMaxSteps, 48);
        p.PostProcess.SsrMaxSampleQuality = std::min(base.PostProcess.SsrMaxSampleQuality, 1);
        p.PostProcess.SsrMultiBounceAllowed = false;
        p.PostProcess.BloomMaxOctaves = std::min(base.PostProcess.BloomMaxOctaves, 5);
        p.PostProcess.FogGlowMaxQuality = std::min(base.PostProcess.FogGlowMaxQuality, 1);
        p.PostProcess.DofMaxSamplingQuality = std::min(base.PostProcess.DofMaxSamplingQuality, 1);
        p.PostProcess.MotionBlurMaxSamples = std::min(base.PostProcess.MotionBlurMaxSamples, 10);
        p.PostProcess.SubsurfaceMaxHalfKernelTaps = std::min(base.PostProcess.SubsurfaceMaxHalfKernelTaps, 6);

        p.ShadowAndPost.ShadowDistanceScale =
            Math::Clamp01(std::max(0.25f, base.ShadowAndPost.ShadowDistanceScale * 0.90f));
        p.ShadowAndPost.DistanceFieldShadowsAllowed = false;
        if (base.ShadowAndPost.AmbientOcclusionQuality == Engine::Renderer::GtaoQuality::Ultra)
            p.ShadowAndPost.AmbientOcclusionQuality = Engine::Renderer::GtaoQuality::High;
        if (base.ShadowAndPost.SurfaceBlendQuality == Components::SurfaceBlendQuality::Ultra)
            p.ShadowAndPost.SurfaceBlendQuality = Components::SurfaceBlendQuality::High;
        break;

    case PerformancePreference::Quality:
        p.TargetFps = std::max(60.0f, base.TargetFps);
        p.Quality.RenderScale = std::clamp(std::max(base.Quality.RenderScale, 0.90f),
                                           Engine::Renderer::kMinRenderScale, 1.0f);
        if (p.Quality.RenderScaleMode == Engine::Renderer::DynamicResolutionMode::Dynamic)
        {
            p.Quality.DynamicResolutionTargetFps =
                std::max(60.0f, base.Quality.DynamicResolutionTargetFps);
        }
        p.Quality.LodErrorBudgetPx = std::clamp(SnapToStep(base.Quality.LodErrorBudgetPx * 0.8f, 0.5f),
                                                Rendering::LodProjectSettings::kMinErrorBudgetPx,
                                                Rendering::LodProjectSettings::kMaxErrorBudgetPx);
        p.Quality.VirtualMaterialPoolBudgetMB = ClampPoolBudgetStep(base.Quality.VirtualMaterialPoolBudgetMB + 32u);
        p.Quality.VirtualMaterialMipBias = std::clamp(SnapToStep(base.Quality.VirtualMaterialMipBias - 0.25f, 0.25f),
                                                      Rendering::VirtualMaterialProjectSettings::kMinMipBias,
                                                      Rendering::VirtualMaterialProjectSettings::kMaxMipBias);

        for (auto& group : p.UpdateBudget.Groups)
        {
            group.MaxFull = ScaleBudgetUp(group.MaxFull);
            group.MaxReduced = ScaleBudgetUp(group.MaxReduced);
            group.MaxMinimal = ScaleBudgetUp(group.MaxMinimal);
        }

        // Never promote an opt-in experimental denoiser from Off to On.
        if (base.Denoiser.Mode != Rendering::Passes::DenoiserMode::Off)
        {
            p.Denoiser.SpatialPasses = std::min(8u, base.Denoiser.SpatialPasses + 1u);
            p.Denoiser.TemporalAccumulation = true;
        }
        if (base.RayTracing.Enabled)
        {
            p.RayTracing.ShadowQuality = Components::RayTracedShadowQuality::Quality;
            p.RayTracing.AoSamplesPerPixel = std::min(4u, base.RayTracing.AoSamplesPerPixel + 1u);
            if (base.RayTracing.ReflectionsAllowed)
            {
                p.RayTracing.ReflectionSamplesPerPixel =
                    std::min(4u, base.RayTracing.ReflectionSamplesPerPixel + 1u);
            }
            if (base.RayTracing.PathTracingAllowed)
            {
                p.RayTracing.PathTracingMaxBounces = std::min(8u, base.RayTracing.PathTracingMaxBounces + 2u);
                p.RayTracing.PathTracingSamplesPerPixel =
                    std::min(4u, base.RayTracing.PathTracingSamplesPerPixel + 1u);
                p.RayTracing.PathTracingMaxDenoisePasses =
                    std::min(6u, base.RayTracing.PathTracingMaxDenoisePasses + 1u);
            }
            p.RayTracing.GiRaysPerProbe = std::min(256u, base.RayTracing.GiRaysPerProbe + 16u);
            p.RayTracing.GiProbesUpdatedPerFrame = std::min(512u, base.RayTracing.GiProbesUpdatedPerFrame + 32u);
            p.RayTracing.MaxTraceDistanceMeters = std::min(512.0f, base.RayTracing.MaxTraceDistanceMeters * 1.25f);
            p.RayTracing.MaxBlasUpdatesPerFrame = std::min(64u, base.RayTracing.MaxBlasUpdatesPerFrame + 4u);
        }

        p.VolumetricFog.XyCellSizePixels = std::clamp(
            base.VolumetricFog.XyCellSizePixels > 4u ? base.VolumetricFog.XyCellSizePixels - 4u : 4u, 1u, 64u);
        p.VolumetricFog.ZSliceCount = std::clamp(base.VolumetricFog.ZSliceCount + 16u, 8u, 256u);
        p.VolumetricFog.MaxDistanceScale = Math::Clamp01(base.VolumetricFog.MaxDistanceScale * 1.15f);
        p.VolumetricFog.TemporalEnabled = true;
        p.VolumetricFog.FilterEnabled = true;

        p.Ocean.Quality = StepUpEnum(base.Ocean.Quality, Ocean::OceanQuality::High);
        p.Ocean.GeometryDownSampleFactor =
            base.Ocean.GeometryDownSampleFactor > 1u ? base.Ocean.GeometryDownSampleFactor - 1u : 1u;
        p.Ocean.RefractionAllowed = true;

        p.Grass.DensityScale = Math::Clamp01(base.Grass.DensityScale * 1.15f);
        p.Grass.DistanceScale = Math::Clamp01(base.Grass.DistanceScale * 1.15f);
        p.Grass.SwayDistanceScale = Math::Clamp01(base.Grass.SwayDistanceScale * 1.15f);

        p.PostProcess.VolumetricCloudsMaxQuality = std::min(3, base.PostProcess.VolumetricCloudsMaxQuality + 1);
        p.PostProcess.SsrMaxSteps = std::min(128, base.PostProcess.SsrMaxSteps + 16);
        p.PostProcess.SsrMaxSampleQuality = std::min(2, base.PostProcess.SsrMaxSampleQuality + 1);
        p.PostProcess.BloomMaxOctaves = std::min(8, base.PostProcess.BloomMaxOctaves + 1);
        p.PostProcess.FogGlowMaxQuality = std::min(2, base.PostProcess.FogGlowMaxQuality + 1);
        p.PostProcess.FogGlowMaxOctaves = std::min(6, base.PostProcess.FogGlowMaxOctaves + 1);
        p.PostProcess.DofMaxSamplingQuality = std::min(2, base.PostProcess.DofMaxSamplingQuality + 1);
        p.PostProcess.MotionBlurMaxSamples = std::min(32, base.PostProcess.MotionBlurMaxSamples + 4);
        p.PostProcess.SubsurfaceMaxHalfKernelTaps = std::min(16, base.PostProcess.SubsurfaceMaxHalfKernelTaps + 2);

        p.ShadowAndPost.ShadowDistanceScale = Math::Clamp01(base.ShadowAndPost.ShadowDistanceScale * 1.15f);
        if (base.ShadowAndPost.ShadowFilter == Components::DirectionalShadowFilter::Grid3x3)
            p.ShadowAndPost.ShadowFilter = Components::DirectionalShadowFilter::PoissonPCF;
        else if (base.ShadowAndPost.ShadowFilter == Components::DirectionalShadowFilter::PoissonPCF)
            p.ShadowAndPost.ShadowFilter = Components::DirectionalShadowFilter::PCSS;
        p.ShadowAndPost.AmbientOcclusionQuality =
            StepUpEnum(base.ShadowAndPost.AmbientOcclusionQuality, Engine::Renderer::GtaoQuality::Ultra);
        p.ShadowAndPost.SurfaceBlendQuality =
            StepUpEnum(base.ShadowAndPost.SurfaceBlendQuality, Components::SurfaceBlendQuality::Ultra);

        p.AssetQuality.ShaderTier = StepUpEnum(base.AssetQuality.ShaderTier, ShaderQualityTier::Ultra);
        p.AssetQuality.MeshLodBias = std::max(0.0f, base.AssetQuality.MeshLodBias - 0.5f);
        p.AssetQuality.MaxTextureSize = std::min(4096u, base.AssetQuality.MaxTextureSize * 2u);
        break;
    }

    return p;
}

DeviceTierProfileSet DeviceTierProfileSet::ReadFrom(const nlohmann::json& doc)
{
    DeviceTierProfileSet set = Defaults();
    if (!doc.is_object())
        return set;

    if (const auto tiers = doc.find("tiers"); tiers != doc.end() && tiers->is_object())
    {
        for (std::size_t i = 0; i < kDeviceTierCount; ++i)
        {
            const DeviceTier tier = static_cast<DeviceTier>(i);
            if (const auto it = tiers->find(DeviceTierToToken(tier)); it != tiers->end())
                ReadProfileJson(*it, set.Tiers[i]);
        }
    }

    if (const auto overrides = doc.find("assetOverrides"); overrides != doc.end() && overrides->is_array())
    {
        for (const auto& entry : *overrides)
        {
            if (!entry.is_object())
                continue;
            const auto baseIt = entry.find("baseAsset");
            const auto tierIt = entry.find("tier");
            const auto replIt = entry.find("replacementAsset");
            if (baseIt == entry.end() || !baseIt->is_string() ||
                tierIt == entry.end() || !tierIt->is_string() ||
                replIt == entry.end() || !replIt->is_string())
            {
                continue;
            }
            DeviceTier tier = DeviceTier::Desktop;
            if (!TryParseDeviceTier(tierIt->get_ref<const std::string&>(), tier))
                continue;
            const GUID baseGuid(baseIt->get_ref<const std::string&>());
            const GUID replGuid(replIt->get_ref<const std::string&>());
            if (!baseGuid.IsNull() && !replGuid.IsNull())
                set.AssetOverrides.SetOverride(baseGuid, tier, replGuid);
        }
    }

    return set;
}

void DeviceTierProfileSet::WriteTo(nlohmann::json& doc) const
{
    using json = nlohmann::json;
    json tiers = json::object();
    for (std::size_t i = 0; i < kDeviceTierCount; ++i)
    {
        const DeviceTier tier = static_cast<DeviceTier>(i);
        tiers[DeviceTierToToken(tier)] = WriteProfileJson(Tiers[i]);
    }
    doc["tiers"] = std::move(tiers);

    json overrides = json::array();
    for (const AssetTierOverrideEntry& entry : AssetOverrides.Entries())
    {
        json item = json::object();
        item["baseAsset"] = entry.BaseAsset.ToString();
        item["tier"] = DeviceTierToToken(entry.Tier);
        item["replacementAsset"] = entry.ReplacementAsset.ToString();
        overrides.push_back(std::move(item));
    }
    doc["assetOverrides"] = std::move(overrides);
}

Engine::Renderer::DeviceRenderBudget DeviceTierProfile::ToRenderBudget() const
{
    Engine::Renderer::DeviceRenderBudget budget;
    budget.RayTracingEnabled = RayTracing.Enabled;
    budget.RayTracingShadowsAllowed = RayTracing.ShadowsAllowed;
    budget.RayTracingShadowQuality = RayTracing.ShadowQuality;
    budget.RayTracingAoAllowed = RayTracing.AmbientOcclusionAllowed;
    budget.RayTracingAoSamplesPerPixel = RayTracing.AoSamplesPerPixel;
    budget.RayTracingReflectionsAllowed = RayTracing.ReflectionsAllowed;
    budget.RayTracingReflectionMode = RayTracing.ReflectionMode;
    budget.RayTracingReflectionSamplesPerPixel = RayTracing.ReflectionSamplesPerPixel;
    budget.RayTracingPathTracingAllowed = RayTracing.PathTracingAllowed;
    budget.RayTracingPathTracingMaxBounces = RayTracing.PathTracingMaxBounces;
    budget.RayTracingPathTracingSamplesPerPixel = RayTracing.PathTracingSamplesPerPixel;
    budget.RayTracingPathTracingMaxDenoisePasses = RayTracing.PathTracingMaxDenoisePasses;

    budget.VolumetricFogEnabled = VolumetricFog.Enabled;
    budget.VolumetricFogXyCellSizePixels = VolumetricFog.XyCellSizePixels;
    budget.VolumetricFogZSliceCount = VolumetricFog.ZSliceCount;
    budget.VolumetricFogMaxDistanceScale = VolumetricFog.MaxDistanceScale;
    budget.VolumetricFogTemporalEnabled = VolumetricFog.TemporalEnabled;
    budget.VolumetricFogFilterEnabled = VolumetricFog.FilterEnabled;
    budget.FogGlowAllowed = PostProcess.FogGlowAllowed;
    budget.FogGlowMaxQuality = PostProcess.FogGlowMaxQuality;
    budget.FogGlowMaxOctaves = PostProcess.FogGlowMaxOctaves;

    budget.VolumetricCloudsAllowed = PostProcess.VolumetricCloudsAllowed;
    budget.VolumetricCloudsMaxQuality = PostProcess.VolumetricCloudsMaxQuality;

    budget.RainEnabled = Rain.Enabled;
    budget.RainIntensityScale = Rain.IntensityScale;
    budget.LensRainAllowed = Rain.LensRainAllowed;

    budget.SsrAllowed = PostProcess.SsrAllowed;
    budget.SsrMaxSteps = PostProcess.SsrMaxSteps;
    budget.SsrMaxSampleQuality = PostProcess.SsrMaxSampleQuality;
    budget.SsrMultiBounceAllowed = PostProcess.SsrMultiBounceAllowed;
    budget.AoAllowed = PostProcess.AoAllowed;
    budget.AmbientOcclusionQuality = ShadowAndPost.AmbientOcclusionQuality;
    budget.BloomMaxOctaves = PostProcess.BloomMaxOctaves;
    budget.BloomDepthVeilAllowed = PostProcess.BloomDepthVeilAllowed;
    budget.DofAllowed = PostProcess.DofAllowed;
    budget.DofMaxSamplingQuality = PostProcess.DofMaxSamplingQuality;
    budget.MotionBlurAllowed = PostProcess.MotionBlurAllowed;
    budget.MotionBlurMaxSamples = PostProcess.MotionBlurMaxSamples;
    budget.SubsurfaceAllowed = PostProcess.SubsurfaceAllowed;
    budget.SubsurfaceMaxHalfKernelTaps = PostProcess.SubsurfaceMaxHalfKernelTaps;
    budget.SurfaceBlendQuality = ShadowAndPost.SurfaceBlendQuality;

    budget.ShadowFilter = ShadowAndPost.ShadowFilter;
    budget.ShadowDistanceScale = ShadowAndPost.ShadowDistanceScale;
    budget.ScreenSpaceShadowsAllowed = ShadowAndPost.ScreenSpaceShadowsAllowed;
    budget.DistanceFieldShadowsAllowed = ShadowAndPost.DistanceFieldShadowsAllowed;
    budget.DistanceFieldAoAllowed = ShadowAndPost.DistanceFieldAoAllowed;

    budget.OceanQuality = static_cast<uint32>(Ocean.Quality);
    budget.OceanGeometryDownSampleFactor = Ocean.GeometryDownSampleFactor;
    budget.OceanPlanarReflectionsAllowed = Ocean.PlanarReflectionsAllowed;
    budget.OceanRefractionAllowed = Ocean.RefractionAllowed;
    budget.OceanUnderwaterCausticsAllowed = Ocean.UnderwaterCausticsAllowed;

    budget.GrassDensityScale = Grass.DensityScale;
    budget.GrassDistanceScale = Grass.DistanceScale;
    budget.GrassCastShadows = Grass.CastShadows;
    budget.GrassSwayDistanceScale = Grass.SwayDistanceScale;
    return budget;
}

DeviceProfileManager::DeviceProfileManager()
    : m_Profiles(DeviceTierProfileSet::Defaults())
{
}

DeviceTier DeviceProfileManager::GetDetectedTier() const
{
    return ResolveDetectedDeviceTier();
}

DeviceTier DeviceProfileManager::GetActiveTier() const
{
    return m_ManualTierOverride ? SanitizeTier(*m_ManualTierOverride) : GetDetectedTier();
}

void DeviceProfileManager::SetManualTierOverride(std::optional<DeviceTier> tier)
{
    m_ManualTierOverride = tier ? std::optional<DeviceTier>(SanitizeTier(*tier)) : std::nullopt;
}

void DeviceProfileManager::SetPerformancePreference(PerformancePreference preference)
{
    m_PerformancePreference = SanitizePreference(preference);
}

void DeviceProfileManager::SetProfileSet(DeviceTierProfileSet profileSet)
{
    m_Profiles = std::move(profileSet);
}

const DeviceTierProfile& DeviceProfileManager::GetProfile(DeviceTier tier) const
{
    return m_Profiles.Tiers[TierIndex(tier)];
}

void DeviceProfileManager::SetProfile(DeviceTier tier, const DeviceTierProfile& profile)
{
    m_Profiles.Tiers[TierIndex(tier)] = profile;
}

DeviceTierProfile DeviceProfileManager::GetActiveProfile() const
{
    return DeviceTierProfileSet::ApplyPerformancePreference(GetProfile(GetActiveTier()), m_PerformancePreference);
}

GUID DeviceProfileManager::ResolveAssetForActiveTier(const GUID& baseAsset, bool fallbackLowerTier) const
{
    return m_Profiles.AssetOverrides.Resolve(baseAsset, GetActiveTier(), fallbackLowerTier);
}

void DeviceProfileManager::ApplyActiveProfile(PlayerSettings* playerSettings,
                                              ECS::World* world,
                                              Engine::Renderer::RenderServices* renderServices) const
{
    const DeviceTierProfile active = GetActiveProfile();

    if (playerSettings != nullptr)
    {
        playerSettings->SetQuality(active.Quality);
        playerSettings->Apply();
    }

    if (world != nullptr)
    {
        Components::UpdateBudget budget = active.UpdateBudget;
        if (const auto* existing = world->GetSingleton<Components::UpdateBudget>())
            budget.FrameCounter = existing->FrameCounter;
        world->SetSingleton(budget);
    }

    if (renderServices != nullptr)
    {
        Rendering::AntiAliasingProjectSettings renderQuality;
        renderQuality.ModeChosen = true;
        renderQuality.AAMode = active.Quality.AntiAliasing;
        renderQuality.SamplesChosen = true;
        renderQuality.MsaaSamples = active.Quality.MsaaSamples;
        renderQuality.FxaaQualityValue = active.Quality.FxaaQuality;
        renderQuality.ScaleMode = active.Quality.RenderScaleMode;
        renderQuality.RenderScale = active.Quality.RenderScale;
        renderQuality.DrsTargetFps = active.Quality.DynamicResolutionTargetFps;
        renderQuality.ApplyAntiAliasingTo(*renderServices);
        renderQuality.ApplyRenderScaleTo(*renderServices);
        renderServices->SetDrawWorldAtFullDensity(active.Quality.DrawWorldAtFullDensity);
        renderServices->SetLODErrorBudgetPx(active.Quality.LodErrorBudgetPx);
        renderServices->SetDeviceRenderBudget(active.ToRenderBudget());

        // Treat opt-in experimental next-gen passes strictly as ceilings:
        // never flip an Off pass On when applying a device profile.
        if (!HasEnvOverride("GE_DENOISER_MODE") &&
            Rendering::Passes::GetDenoiserMode() != Rendering::Passes::DenoiserMode::Off &&
            active.Denoiser.Mode == Rendering::Passes::DenoiserMode::Off)
        {
            Rendering::Passes::SetDenoiserMode(Rendering::Passes::DenoiserMode::Off);
        }
        if (!HasEnvOverride("GE_DENOISED_UPSCALE_MODE") &&
            Rendering::Passes::GetDenoisedUpscaleMode() != Rendering::Passes::DenoisedUpscaleMode::Off &&
            active.Denoiser.UpscaleMode == Rendering::Passes::DenoisedUpscaleMode::Off)
        {
            Rendering::Passes::SetDenoisedUpscaleMode(Rendering::Passes::DenoisedUpscaleMode::Off);
        }
        if (!HasEnvOverride("GE_VOLUMETRIC_FROXEL_MODE") &&
            Rendering::Passes::GetVolumetricFroxelLightingMode() !=
                Rendering::Passes::VolumetricFroxelLightingMode::Off &&
            active.VolumetricFog.FroxelLighting == Rendering::Passes::VolumetricFroxelLightingMode::Off)
        {
            Rendering::Passes::SetVolumetricFroxelLightingMode(
                Rendering::Passes::VolumetricFroxelLightingMode::Off);
        }

        if (auto* surfaceBlend = renderServices->GetFeature<Engine::Renderer::SurfaceBlendFeature>())
        {
            Engine::Renderer::SurfaceBlendSettings sbSettings = surfaceBlend->GetProjectSettings();
            sbSettings.Quality = active.ShadowAndPost.SurfaceBlendQuality;
            surfaceBlend->SetProjectSettings(sbSettings);
        }
    }
}

} // namespace GameEngine::Settings
