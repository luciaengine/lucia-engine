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
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"

#include <algorithm>
#include <cstdint>
#include <format>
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

PerformanceBudgetSample PerformanceBudgetSampler::CaptureLiveSample()
{
    PerformanceBudgetSample sample;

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

    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
        return sample;

    ECS::World* world = engine.GetPrimaryWorld();
    if (!world)
        return sample;

    sample.EntityCount = static_cast<std::uint32_t>(world->GetEntityCount());

    const auto* renderServices = engine.GetRenderServices();
    const Rendering::MeshGPURegistry* meshRegistry =
        renderServices ? &renderServices->GetMeshGPURegistry() : nullptr;

    std::vector<HeavyMeshEntry> meshEntries;

    world->Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&sample, &meshEntries, meshRegistry, world](ECS::EntityHandle entity,
                                                     const Components::MeshRenderer& meshRenderer) {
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
                meshEntries.push_back({ResolveEntityDisplayName(*world, entity), triangles, hasLod});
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
        [&sample](ECS::EntityHandle, const Components::SkinnedMeshRenderer& skinnedMesh) {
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
        [&sample](ECS::EntityHandle, const Components::DDGIVolume&) { ++sample.DdgiVolumeCount; });

    world->Query<ECS::Read<Components::PostProcessVolume>>().Each(
        [&sample](ECS::EntityHandle, const Components::PostProcessVolume&) { ++sample.PostProcessVolumeCount; });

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
        [&sample](ECS::EntityHandle, const Components::PathTracingEffect& pathTracing) {
            if (pathTracing.Enabled)
                sample.UsesPathTracing = true;
        });

    world->Query<ECS::Read<Components::ShadowSettingsEffect>>().Each(
        [&sample](ECS::EntityHandle, const Components::ShadowSettingsEffect& shadows) {
            if (shadows.Enabled && shadows.Mode == Components::DirectionalShadowMode::RayTraced)
                sample.UsesRayTracedShadows = true;
        });

    world->Query<ECS::Read<Components::ScreenSpaceReflectionsEffect>>().Each(
        [&sample](ECS::EntityHandle, const Components::ScreenSpaceReflectionsEffect& ssr) {
            if (ssr.Enabled && ssr.ReflectionMode != 0u)
                sample.UsesRayTracedReflections = true;
        });

    world->Query<ECS::Read<Components::AmbientOcclusionEffect>>().Each(
        [&sample](ECS::EntityHandle, const Components::AmbientOcclusionEffect& ambientOcclusion) {
            if (ambientOcclusion.Enabled && ambientOcclusion.Mode == Components::AOMode::RayTraced)
                sample.UsesRayTracedAO = true;
        });

    if (!engine.GetWorkspaceRoot().empty())
    {
        const Rendering::AntiAliasingProjectSettings aa =
            Rendering::AntiAliasingProjectSettings::Load(engine.GetWorkspaceRoot());
        if (aa.ModeChosen && aa.AAMode == Engine::Renderer::AntiAliasingMode::MSAA)
            sample.ProjectMsaaSamples = static_cast<int>(aa.MsaaSamples);
    }

    return sample;
}

} // namespace GameEngine::Editor
