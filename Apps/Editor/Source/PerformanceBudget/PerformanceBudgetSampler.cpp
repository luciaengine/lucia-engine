#include "PerformanceBudget/PerformanceBudgetSampler.h"

#include "Components/Name.h"
#include "Components/Rendering/DDGIVolume.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/ForestStand.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PlanarReflection.h"
#include "Components/Rendering/PostProcessEffects/AmbientOcclusionEffect.h"
#include "Components/Rendering/PostProcessEffects/PathTracingEffect.h"
#include "Components/Rendering/PostProcessEffects/ScreenSpaceReflectionsEffect.h"
#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Rendering/ReflectionProbe.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Core/DebugMetrics.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr std::uint64_t kHighPolyThresholdTriangles = 5000;
constexpr std::size_t kMaxTopHeavyMeshes = 3;

std::uint32_t ReadMetricUInt32(const Debug::DebugMetrics& metrics, std::string_view name)
{
    float value = 0.0f;
    if (!metrics.GetLatest(name, value) || value <= 0.0f)
        return 0;
    return static_cast<std::uint32_t>(value);
}

std::uint64_t ReadMetricUInt64(const Debug::DebugMetrics& metrics, std::string_view name)
{
    float value = 0.0f;
    if (!metrics.GetLatest(name, value) || value <= 0.0f)
        return 0;
    return static_cast<std::uint64_t>(value);
}

float ReadMetricFloat(const Debug::DebugMetrics& metrics, std::string_view name)
{
    float value = 0.0f;
    if (!metrics.GetLatest(name, value) || value < 0.0f)
        return 0.0f;
    return value;
}

std::string ResolveEntityDisplayName(const ECS::World& world, ECS::EntityHandle entity)
{
    if (const auto* name = world.GetComponent<Components::Name>(entity))
    {
        if (!name->View().empty())
            return std::string(name->View());
    }
    return std::format("Entity #{}", static_cast<std::uint64_t>(entity.Index));
}

} // namespace

PerformanceBudgetSample PerformanceBudgetSampler::CaptureLiveSample(BudgetScope scope)
{
    PerformanceBudgetSample sample;
    sample.Scope = scope;

    const auto& metrics = Debug::DebugMetrics::Get();
    sample.DrawCalls = ReadMetricUInt32(metrics, "Render/DrawCalls");
    sample.RenderPasses = ReadMetricUInt32(metrics, "Render/Passes");
    sample.RenderBarriers = ReadMetricUInt32(metrics, "Render/Barriers");
    sample.VramTotalBytes = ReadMetricUInt64(metrics, "Memory/VRAM");
    sample.VramTextureBytes = ReadMetricUInt64(metrics, "Memory/VRAM/Textures");
    sample.VramBufferBytes = ReadMetricUInt64(metrics, "Memory/VRAM/Buffers");
    sample.PhysicsBodyCount = ReadMetricUInt32(metrics, "Physics/Bodies");
    sample.HostFrameMs = ReadMetricFloat(metrics, "Time/FrameMs");
    sample.HostRenderCpuMs = ReadMetricFloat(metrics, "Time/Render");
    sample.HostPhysicsMs = ReadMetricFloat(metrics, "Time/Physics");
    if (scope == BudgetScope::WholeScene)
    {
        sample.LiveGpu.TotalGpuMs = ReadMetricFloat(metrics, "Time/GpuMs");
        if (sample.LiveGpu.TotalGpuMs > 0.01f)
            sample.LiveGpu.HasValidTimings = true;
    }

    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
        return sample;

    ECS::World* world = engine.GetPrimaryWorld();
    if (!world)
        return sample;

    sample.EntityCount = static_cast<std::uint32_t>(world->GetEntityCount());

    std::optional<Engine::Renderer::Camera> activeCam;
    if (scope == BudgetScope::GameView)
    {
        activeCam = Engine::Renderer::FindActiveCamera(*world);
        if (activeCam)
        {
            sample.HasActiveGameCamera = true;
            sample.GameCameraName = ResolveEntityDisplayName(*world, activeCam->entity);
            sample.GameCameraRenderScale = activeCam->params.RenderScale;
            sample.GameCameraStereo = activeCam->params.StereoEnabled;
        }
    }

    const bool filterCamera = (scope == BudgetScope::GameView) && activeCam.has_value();
    const bool worldPaused = filterCamera && activeCam->params.WorldDrawingPaused;
    const Rendering::RenderLayerMask visibleLayers =
        filterCamera ? activeCam->params.VisibleLayers : Rendering::RenderLayerMask::All();
    const Rendering::RenderLayerMask volumeLayers =
        filterCamera ? activeCam->params.VolumeLayers : Rendering::RenderLayerMask::All();
    const auto volumeMatches = [filterCamera, volumeLayers, world](ECS::EntityHandle entity) -> bool {
        if (!filterCamera)
            return true;
        if (const auto* volume = world->GetComponent<Components::PostProcessVolume>(entity))
            return volume->VolumeLayers.Intersects(volumeLayers);
        return true;
    };

    const auto* renderServices = engine.GetRenderServices();
    const Rendering::MeshGPURegistry* meshRegistry =
        renderServices ? &renderServices->GetMeshGPURegistry() : nullptr;

    std::vector<HeavyMeshEntry> meshEntries;

    world->Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&sample, &meshEntries, meshRegistry, world, filterCamera, worldPaused, visibleLayers](
            ECS::EntityHandle entity, const Components::MeshRenderer& meshRenderer) {
            if (worldPaused)
                return;
            if (filterCamera && !meshRenderer.RenderLayers.Intersects(visibleLayers))
                return;

            ++sample.MeshRendererCount;
            if (meshRenderer.shadowCasting != Components::ShadowCasting::Off)
                ++sample.ShadowCastingMeshCount;

            if (!meshRegistry || meshRenderer.meshGpuHandleId == 0)
                return;

            const Rendering::MeshGPUEntry* gpuEntry =
                meshRegistry->Find(Rendering::MeshGPUHandle(meshRenderer.meshGpuHandleId));
            if (!gpuEntry)
                return;

            const std::uint32_t indexCount =
                gpuEntry->lodIndexCount[0] > 0 ? gpuEntry->lodIndexCount[0] : gpuEntry->indexCount;
            const std::uint64_t triangles = static_cast<std::uint64_t>(indexCount / 3u);
            sample.EstimatedSceneTriangles += triangles;

            const bool hasLod = gpuEntry->lodCount > 1;
            if (!hasLod && triangles >= kHighPolyThresholdTriangles)
                ++sample.HighPolyMeshesWithoutLodCount;

            if (triangles > 0)
                meshEntries.push_back({ResolveEntityDisplayName(*world, entity), triangles, hasLod, entity});
        });

    std::sort(meshEntries.begin(), meshEntries.end(),
              [](const HeavyMeshEntry& a, const HeavyMeshEntry& b) {
                  if (a.Triangles != b.Triangles)
                      return a.Triangles > b.Triangles;
                  return a.Name < b.Name;
              });
    if (meshEntries.size() > kMaxTopHeavyMeshes)
        meshEntries.resize(kMaxTopHeavyMeshes);
    sample.TopHeavyMeshes = std::move(meshEntries);

    world->Query<ECS::Read<Components::SkinnedMeshRenderer>>().Each(
        [&sample, worldPaused](ECS::EntityHandle, const Components::SkinnedMeshRenderer& skinnedMesh) {
            if (worldPaused)
                return;
            ++sample.SkinnedMeshCount;
            if (skinnedMesh.castShadows)
                ++sample.ShadowCastingMeshCount;
        });

    world->Query<ECS::Read<Components::Light>>().Each(
        [&sample](ECS::EntityHandle, const Components::Light& light) {
            if (!light.CastsLight)
                return;
            ++sample.ActiveLightCount;
            if (!light.CastsShadows)
                return;
            ++sample.ShadowCastingLightCount;
            if (light.Type == Components::LightType::Directional)
                sample.DirectionalShadowCascades += std::max<std::uint32_t>(1u, light.CascadeCount);
            else if (light.Type == Components::LightType::Point ||
                     light.Type == Components::LightType::Spot ||
                     light.Type == Components::LightType::Area)
                ++sample.PunctualShadowLightCount;
        });

    world->Query<ECS::Read<Components::ReflectionProbe>>().Each(
        [&sample](ECS::EntityHandle, const Components::ReflectionProbe&) { ++sample.ReflectionProbeCount; });

    world->Query<ECS::Read<Components::PlanarReflection>>().Each(
        [&sample](ECS::EntityHandle, const Components::PlanarReflection&) { ++sample.PlanarReflectionCount; });

    world->Query<ECS::Read<Components::DDGIVolume>>().Each(
        [&sample](ECS::EntityHandle entity, const Components::DDGIVolume&) {
            ++sample.DdgiVolumeCount;
            if (!sample.DdgiEntity.IsValid())
                sample.DdgiEntity = entity;
        });

    world->Query<ECS::Read<Components::PostProcessVolume>>().Each(
        [&sample, filterCamera, volumeLayers](ECS::EntityHandle, const Components::PostProcessVolume& volume) {
            if (filterCamera && !volume.VolumeLayers.Intersects(volumeLayers))
                return;
            ++sample.PostProcessVolumeCount;
        });

    world->Query<ECS::Read<Components::DecalProjector>>().Each(
        [&sample](ECS::EntityHandle, const Components::DecalProjector&) { ++sample.DecalCount; });

    world->Query<ECS::Read<Components::ForestStand>>().Each(
        [&sample](ECS::EntityHandle, const Components::ForestStand&) { ++sample.ForestStandCount; });

    world->Query<ECS::Read<Components::GaussianSplatRenderer>>().Each(
        [&sample](ECS::EntityHandle, const Components::GaussianSplatRenderer& splat) {
            if (splat.Visible)
                ++sample.GaussianSplatCount;
        });

    world->Query<ECS::Read<Components::PathTracingEffect>>().Each(
        [&sample, &volumeMatches](ECS::EntityHandle entity, const Components::PathTracingEffect& pathTracing) {
            if (pathTracing.Enabled && volumeMatches(entity))
            {
                sample.UsesPathTracing = true;
                if (!sample.PathTracingEntity.IsValid())
                    sample.PathTracingEntity = entity;
            }
        });

    world->Query<ECS::Read<Components::ShadowSettingsEffect>>().Each(
        [&sample, &volumeMatches](ECS::EntityHandle entity, const Components::ShadowSettingsEffect& shadows) {
            if (shadows.Enabled && shadows.Mode == Components::DirectionalShadowMode::RayTraced &&
                volumeMatches(entity))
            {
                sample.UsesRayTracedShadows = true;
                if (!sample.RayTracedShadowsEntity.IsValid())
                    sample.RayTracedShadowsEntity = entity;
            }
        });

    world->Query<ECS::Read<Components::ScreenSpaceReflectionsEffect>>().Each(
        [&sample, &volumeMatches](ECS::EntityHandle entity, const Components::ScreenSpaceReflectionsEffect& ssr) {
            if (ssr.Enabled && ssr.ReflectionMode != 0u && volumeMatches(entity))
            {
                sample.UsesRayTracedReflections = true;
                if (!sample.RayTracedReflectionsEntity.IsValid())
                    sample.RayTracedReflectionsEntity = entity;
            }
        });

    world->Query<ECS::Read<Components::AmbientOcclusionEffect>>().Each(
        [&sample, &volumeMatches](ECS::EntityHandle entity, const Components::AmbientOcclusionEffect& ambientOcclusion) {
            if (ambientOcclusion.Enabled && ambientOcclusion.Mode == Components::AOMode::RayTraced &&
                volumeMatches(entity))
            {
                sample.UsesRayTracedAO = true;
                if (!sample.RayTracedAoEntity.IsValid())
                    sample.RayTracedAoEntity = entity;
            }
        });

    if (!engine.GetWorkspaceRoot().empty())
    {
        const Rendering::AntiAliasingProjectSettings aa =
            Rendering::AntiAliasingProjectSettings::Load(engine.GetWorkspaceRoot());
        if (aa.ModeChosen && aa.AAMode == Engine::Renderer::AntiAliasingMode::MSAA)
            sample.ProjectMsaaSamples = static_cast<int>(aa.MsaaSamples);
    }

    if (filterCamera)
    {
        const Components::Camera& cam = activeCam->params;
        if (cam.AntiAliasing == 2u || (cam.AntiAliasing == 0u && cam.MSAASamples >= 2u))
            sample.ProjectMsaaSamples = static_cast<int>(std::max<uint32>(1u, cam.MSAASamples));
        else if (cam.AntiAliasing != 0u || cam.MSAASamples == 1u)
            sample.ProjectMsaaSamples = 1;
    }

    return sample;
}

} // namespace GameEngine::Editor
