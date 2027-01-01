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
#include "Components/Rendering/SkyEnvironment.h"
#include "Core/DebugMetrics.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/AntiAliasingProjectSettings.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "GaussianSplatting/SplatCloud.h"
#include "Types/StringUtils.h"
#include "Types/Types.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <fstream>
#include <iterator>
#elif defined(_WIN32)
#include <intrin.h>
#endif

namespace GameEngine::Editor
{
namespace
{

constexpr std::uint64_t kHighPolyThresholdTriangles = 5000;
constexpr std::size_t kMaxTopHeavyMeshes = 3;
constexpr std::uint64_t kSkinnedBonePaletteMinBytes = 16384ull;

const std::string& ReadHostCpuBrand()
{
    static const std::string cached = []() -> std::string {
#if defined(__APPLE__)
        std::size_t size = 0;
        if (sysctlbyname("machdep.cpu.brand_string", nullptr, &size, nullptr, 0) == 0 && size > 0)
        {
            std::string value(size, '\0');
            if (sysctlbyname("machdep.cpu.brand_string", value.data(), &size, nullptr, 0) == 0)
            {
                while (!value.empty() && value.back() == '\0')
                    value.pop_back();
                return value;
            }
        }
#elif defined(__linux__)
        std::ifstream cpuinfo("/proc/cpuinfo");
        if (cpuinfo)
        {
            const std::string content((std::istreambuf_iterator<char>(cpuinfo)),
                                      std::istreambuf_iterator<char>());
            for (const std::string_view line : Split(content, '\n'))
            {
                if (line.starts_with("model name"))
                {
                    const std::size_t colon = line.find(':');
                    if (colon != std::string_view::npos)
                    {
                        const std::string_view value = TrimWhitespaceView(line.substr(colon + 1));
                        if (!value.empty())
                            return std::string(value);
                    }
                }
            }
        }
#elif defined(_WIN32)
        int info[4] = {};
        __cpuid(info, static_cast<int>(0x80000000u));
        if (static_cast<unsigned int>(info[0]) >= 0x80000004u)
        {
            char brand[49]{};
            __cpuid(info, static_cast<int>(0x80000002u));
            std::memcpy(brand + 0, info, sizeof(info));
            __cpuid(info, static_cast<int>(0x80000003u));
            std::memcpy(brand + 16, info, sizeof(info));
            __cpuid(info, static_cast<int>(0x80000004u));
            std::memcpy(brand + 32, info, sizeof(info));
            return std::string(brand);
        }
#endif
        return {};
    }();
    return cached;
}

std::uint32_t ReadMetricUInt32(const Debug::DebugMetrics& metrics, std::string_view name)
{
    float value = 0.0f;
    if (!metrics.GetLatest(name, value) || value <= 0.0f)
        return 0;
    return static_cast<std::uint32_t>(value);
}

float ReadMetricFloat(const Debug::DebugMetrics& metrics, std::string_view name)
{
    float value = 0.0f;
    if (!metrics.GetLatest(name, value) || value < 0.0f)
        return 0.0f;
    return value;
}

std::uint64_t SumMeshGpuEntryBytes(const Rendering::MeshGPUEntry& entry)
{
    std::uint64_t total =
        entry.coreSubAlloc.Size +
        entry.tangentSubAlloc.Size +
        entry.colorSubAlloc.Size +
        entry.uv1SubAlloc.Size +
        entry.jointsSubAlloc.Size +
        entry.weightsSubAlloc.Size +
        entry.joints1SubAlloc.Size +
        entry.weights1SubAlloc.Size +
        entry.indexSubAlloc.Size;
    for (const auto& alloc : entry.extraUvSubAlloc)
        total += alloc.Size;
    return total;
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
    // Whole-Editor VRAM, Render/Passes, Render/Barriers, multi-view Render/DrawCalls,
    // and raw Time/GpuMs include Editor UI, gizmos, previews, and duplicate viewports;
    // compute scene-scoped values below and read filtered graph stats from host services.
    sample.PhysicsBodyCount = ReadMetricUInt32(metrics, "Physics/Bodies");
    sample.HostFrameMs = ReadMetricFloat(metrics, "Time/FrameMs");
    sample.HostRenderCpuMs = ReadMetricFloat(metrics, "Time/Render");
    sample.HostPhysicsMs = ReadMetricFloat(metrics, "Time/Physics");
    sample.HostRelativeCpuThroughput = EstimateHostRelativeCpuThroughput(ReadHostCpuBrand());

    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        sample.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(sample);
        return sample;
    }

    ECS::World* world = engine.GetPrimaryWorld();
    if (!world)
    {
        sample.VramTotalBytes = EstimatePlayerRenderTargetVramBytes(sample);
        return sample;
    }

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

    std::uint64_t sceneMeshBufferBytes = 0;
    std::uint64_t sceneTextureBytes = 0;
    FastHashSet<std::uint64_t> countedMeshHandles;
    std::vector<HeavyMeshEntry> meshEntries;

    world->Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&sample, &meshEntries, &sceneMeshBufferBytes, &countedMeshHandles, meshRegistry, world, filterCamera, worldPaused, visibleLayers](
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

            if (countedMeshHandles.insert(meshRenderer.meshGpuHandleId).second)
                sceneMeshBufferBytes += SumMeshGpuEntryBytes(*gpuEntry);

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
        [&sample, &sceneMeshBufferBytes, &countedMeshHandles, meshRegistry, world, worldPaused](
            ECS::EntityHandle entity, const Components::SkinnedMeshRenderer& skinnedMesh) {
            if (worldPaused)
                return;
            ++sample.SkinnedMeshCount;
            if (skinnedMesh.castShadows)
                ++sample.ShadowCastingMeshCount;

            const auto* meshRenderer = world->GetComponent<Components::MeshRenderer>(entity);
            const std::uint64_t meshHandleId =
                (meshRenderer && meshRenderer->meshGpuHandleId != 0)
                    ? meshRenderer->meshGpuHandleId
                    : static_cast<std::uint64_t>(skinnedMesh.meshId);
            if (meshRegistry && meshHandleId != 0)
            {
                if (const Rendering::MeshGPUEntry* gpuEntry =
                        meshRegistry->Find(Rendering::MeshGPUHandle(meshHandleId)))
                {
                    if (countedMeshHandles.insert(meshHandleId).second)
                        sceneMeshBufferBytes += SumMeshGpuEntryBytes(*gpuEntry);
                    sceneMeshBufferBytes +=
                        gpuEntry->coreSubAlloc.Size +
                        gpuEntry->tangentSubAlloc.Size +
                        kSkinnedBonePaletteMinBytes;
                    if (!meshRenderer)
                    {
                        const std::uint32_t indexCount =
                            gpuEntry->lodIndexCount[0] > 0 ? gpuEntry->lodIndexCount[0] : gpuEntry->indexCount;
                        sample.EstimatedSceneTriangles += static_cast<std::uint64_t>(indexCount / 3u);
                    }
                    return;
                }
            }
            sceneMeshBufferBytes += kSkinnedBonePaletteMinBytes;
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

    if (renderServices)
    {
        Rendering::ViewId chosenViewId{0};
        for (const Rendering::ViewDesc& view : renderServices->Views().GetViews())
        {
            if (!view.Participates())
                continue;
            if (scope == BudgetScope::GameView)
            {
                if (view.purpose == Rendering::ViewPurpose::Game)
                {
                    chosenViewId = view.id;
                    break;
                }
            }
            else
            {
                if (view.purpose == Rendering::ViewPurpose::Game)
                {
                    chosenViewId = view.id;
                    break;
                }
                if (chosenViewId == 0 && view.purpose == Rendering::ViewPurpose::EditorScene)
                    chosenViewId = view.id;
            }
        }
        if (chosenViewId != 0)
            sample.DrawCalls = static_cast<std::uint32_t>(renderServices->GetEntityBatchKeys(chosenViewId).size());

        bool hasSkyEnvironment = false;
        world->Query<ECS::Read<Components::SkyEnvironment>>().Each(
            [&hasSkyEnvironment](ECS::EntityHandle, const Components::SkyEnvironment&) {
                hasSkyEnvironment = true;
            });
        // Skip global TextureService cache enumeration when the scene has no visual or sky texture consumers.
        const bool hasTextureConsumers =
            sample.MeshRendererCount > 0 || sample.SkinnedMeshCount > 0 || sample.DecalCount > 0 ||
            sample.ForestStandCount > 0 || sample.GaussianSplatCount > 0 || sample.ReflectionProbeCount > 0 ||
            sample.PlanarReflectionCount > 0 || hasSkyEnvironment;
        if (hasTextureConsumers)
        {
            renderServices->Textures().DebugEnumerateResidentTextures(
                [&sceneTextureBytes](const Engine::Renderer::ResidentTextureInfo& info) {
                    sceneTextureBytes += info.Texture.Bytes + info.Companion.Bytes;
                });
        }

        const auto splatSubs = renderServices->GetWorldGaussianSplats(world->GetWorldId());
        for (const auto& sub : splatSubs)
        {
            if (sub.Cloud && !sub.Cloud->Empty())
            {
                const std::uint32_t effectiveSh = std::min(sub.MaxShDegree, sub.Cloud->ShDegree);
                sceneMeshBufferBytes += EstimateGaussianSplatGpuBufferBytes(sub.Cloud->Size(), effectiveSh);
            }
        }
    }

    sample.VramTextureBytes = sceneTextureBytes;
    sample.VramBufferBytes = sceneMeshBufferBytes;
    sample.VramTotalBytes = sceneTextureBytes + sceneMeshBufferBytes + EstimatePlayerRenderTargetVramBytes(sample);

    return sample;
}

} // namespace GameEngine::Editor
