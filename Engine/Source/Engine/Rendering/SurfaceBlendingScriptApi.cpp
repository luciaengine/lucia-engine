#include "Rendering/SurfaceBlendingScriptApi.h"

#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/SurfaceBlendBridgeSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <filesystem>

namespace GameEngine::Rendering::Script
{

namespace
{

Engine::Renderer::SurfaceBlendFeature* FindFeature()
{
    auto* services = EngineCore::GetInstance().GetRenderServices();
    if (!services)
        return nullptr;
    return &services->EnsureFeature<Engine::Renderer::SurfaceBlendFeature>();
}

Components::SurfaceBlendPreset ClampPreset(int32_t value)
{
    return static_cast<Components::SurfaceBlendPreset>(std::clamp(value, 0, 4));
}

} // namespace

void SetSurfaceBlendEnabled(bool enabled)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.Enabled = enabled;
        feature->SetProjectSettings(settings);
    }
}

bool IsSurfaceBlendEnabled()
{
    if (const auto* feature = FindFeature())
        return feature->GetProjectSettings().Enabled;
    return false;
}

void SetAutoBlendPlacedAssetsOnTerrain(bool enabled)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.AutoBlendPlacedAssetsOnTerrain = enabled;
        feature->SetProjectSettings(settings);
    }
}

bool IsAutoBlendPlacedAssetsOnTerrainEnabled()
{
    if (const auto* feature = FindFeature())
        return feature->GetProjectSettings().AutoBlendPlacedAssetsOnTerrain;
    return false;
}

void SetBlendAllMeshesByDefault(bool enabled)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.BlendAllMeshesByDefault = enabled;
        feature->SetProjectSettings(settings);
    }
}

void SetSurfaceBlendQuality(int32_t quality)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.Quality = static_cast<Components::SurfaceBlendQuality>(std::clamp(quality, 0, 3));
        feature->SetProjectSettings(settings);
    }
}

int32_t GetSurfaceBlendQuality()
{
    if (const auto* feature = FindFeature())
        return static_cast<int32_t>(feature->GetProjectSettings().Quality);
    return 1;
}

void SetSurfaceBlendDebugMode(int32_t debugMode)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.DebugMode = static_cast<Components::SurfaceBlendDebugMode>(std::clamp(debugMode, 0, 3));
        feature->SetProjectSettings(settings);
    }
}

void SetSurfaceBlendSplitPosition(float splitPosition)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.SplitPosition = Math::Clamp01(splitPosition);
        feature->SetProjectSettings(settings);
    }
}

void SetSurfaceBlendPresetParams(int32_t preset, float radiusMeters, float softness)
{
    const int32_t idx = std::clamp(preset, 1, 4);
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.PresetRadiusMeters[static_cast<size_t>(idx)] = std::clamp(radiusMeters, 0.01f, 4.0f);
        settings.PresetSoftness[static_cast<size_t>(idx)] = Math::Clamp01(softness);
        feature->SetProjectSettings(settings);
    }
}

void SetSurfaceBlendNoiseParams(float amplitude, float scale, bool worldSpace, bool dithered)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.NoiseAmplitude = Math::Clamp01(amplitude);
        settings.NoiseScale = std::clamp(scale, 0.1f, 50.0f);
        settings.UseWorldSpaceNoise = worldSpace;
        settings.DitheredBlend = dithered;
        feature->SetProjectSettings(settings);
    }
}

void SetAutoBlendTerrainPresets(int32_t terrainPreset, int32_t largeAssetPreset, int32_t smallPropPreset,
                                float largeAssetThresholdMeters)
{
    if (auto* feature = FindFeature())
    {
        auto settings = feature->GetProjectSettings();
        settings.AutoTerrainPreset = ClampPreset(terrainPreset);
        settings.AutoLargeAssetPreset = ClampPreset(largeAssetPreset);
        settings.AutoSmallPropPreset = ClampPreset(smallPropPreset);
        settings.AutoLargeAssetThresholdMeters = std::clamp(largeAssetThresholdMeters, 0.05f, 10.0f);
        feature->SetProjectSettings(settings);
    }
}

void AssignEntitySurfaceBlend(ECS::World& world, ECS::EntityHandle entity, int32_t preset, float customRadiusMeters,
                              uint32_t groupMask, uint32_t excludeMask)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;
    Components::SurfaceBlend component{};
    if (const auto* existing = world.GetComponent<Components::SurfaceBlend>(entity))
        component = *existing;
    component.Preset = ClampPreset(preset);
    component.CustomRadius = std::clamp(customRadiusMeters, 0.0f, Components::SurfaceBlend::kMaxCustomRadiusMeters);
    component.BlendGroupMask = static_cast<uint8_t>(groupMask & 0xFFu);
    component.ExcludeGroupMask = static_cast<uint8_t>(excludeMask & 0xFFu);
    component.Enabled = component.Preset != Components::SurfaceBlendPreset::None;
    if (world.HasComponent<Components::SurfaceBlend>(entity))
        *world.GetComponentForWrite<Components::SurfaceBlend>(entity) = component;
    else
        world.AddComponentImmediate(entity, component);
}

void EnableEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity, int32_t profile, float widthMeters,
                             float riseMeters, float filletCurve)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;
    using B = Components::SurfaceBlendBridge;
    B comp{};
    if (const auto* existing = world.GetComponent<B>(entity))
        comp = *existing;
    comp.Enabled = true;
    comp.Profile = static_cast<Components::SurfaceBlendBridgeProfile>(std::clamp(profile, 0, 3));
    comp.Width = std::clamp(widthMeters, B::kMinWidthMeters, B::kMaxWidthMeters);
    comp.RiseHeight = std::clamp(riseMeters, B::kMinRiseMeters, B::kMaxRiseMeters);
    comp.FilletCurve = std::clamp(filletCurve, B::kMinFilletCurve, B::kMaxFilletCurve);
    if (world.HasComponent<B>(entity))
        *world.GetComponentForWrite<B>(entity) = comp;
    else
        world.AddComponentImmediate(entity, comp);
}

void DisableEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;
    if (auto* existing = world.GetComponentForWrite<Components::SurfaceBlendBridge>(entity))
        existing->Enabled = false;
}

bool HasEntityBlendBridge(ECS::World& world, ECS::EntityHandle entity)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return false;
    const auto* existing = world.GetComponent<Components::SurfaceBlendBridge>(entity);
    return existing && existing->Enabled;
}

void SetEntityBlendBridgeSubdivision(ECS::World& world, ECS::EntityHandle entity, int32_t radialSegments,
                                     int32_t profileRings)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;
    using B = Components::SurfaceBlendBridge;
    B comp{};
    if (const auto* existing = world.GetComponent<B>(entity))
        comp = *existing;
    comp.RadialSegments = std::clamp(radialSegments, B::kMinRadialSegments, B::kMaxRadialSegments);
    comp.ProfileRings = std::clamp(profileRings, B::kMinProfileRings, B::kMaxProfileRings);
    if (world.HasComponent<B>(entity))
        *world.GetComponentForWrite<B>(entity) = comp;
    else
        world.AddComponentImmediate(entity, comp);
}

void SetEntityBlendBridgeNoise(ECS::World& world, ECS::EntityHandle entity, float noiseAmplitude, float noiseScale,
                               int32_t clumpLobes)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return;
    using B = Components::SurfaceBlendBridge;
    B comp{};
    if (const auto* existing = world.GetComponent<B>(entity))
        comp = *existing;
    comp.NoiseAmplitude = std::clamp(noiseAmplitude, B::kMinNoiseAmplitude, B::kMaxNoiseAmplitude);
    comp.NoiseScale = std::clamp(noiseScale, B::kMinNoiseScale, B::kMaxNoiseScale);
    comp.ClumpLobes = std::clamp(clumpLobes, B::kMinClumpLobes, B::kMaxClumpLobes);
    if (world.HasComponent<B>(entity))
        *world.GetComponentForWrite<B>(entity) = comp;
    else
        world.AddComponentImmediate(entity, comp);
}

void RebuildBlendBridges()
{
    Engine::Renderer::SurfaceBlendBridgeSystem::RequestRebuild();
}

bool BakeEntityBlendBridgeToGlb(ECS::World& world, ECS::EntityHandle entity, std::string_view outputPath)
{
    if (!entity.IsValid() || !world.IsValid(entity) || outputPath.empty())
        return false;
    return Engine::Renderer::SurfaceBlendBridgeSystem::BakeBridgeForEntityToGlb(
        world, entity, std::filesystem::path(outputPath));
}

} // namespace GameEngine::Rendering::Script
