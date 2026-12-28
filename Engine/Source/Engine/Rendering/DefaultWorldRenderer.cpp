#include "Engine/Rendering/DefaultWorldRenderer.h"

#include "ECS/Entity.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "ECSModules/Rendering/Systems/RegisterRenderingSystems.h"
#include "Engine/Rendering/DeviceLostEcsRecovery.h"
#include "Engine/Rendering/MeshReloadBoundsRefresh.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderWorldHooks.h"
#include "Engine/Rendering/RetargetRenderFeature.h"
#include "Engine/Rendering/SceneResolveService.h"
#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"

namespace GameEngine::Engine::Renderer
{

DefaultWorldRenderer::DefaultWorldRenderer() = default;

DefaultWorldRenderer::DefaultWorldRenderer(RenderServices* borrowedServices)
    : m_Services(borrowedServices)
{
    if (m_Services)
        m_DefaultExtension.emplace(DefaultRendererExtension{*m_Services});
}

DefaultWorldRenderer::~DefaultWorldRenderer()
{
    Shutdown();
}

bool DefaultWorldRenderer::Initialize(const RendererInitContext& context)
{
    if (m_Services)
        return true;
    if (!context.Device)
    {
        Logger::Log::Error("DefaultWorldRenderer::Initialize: device is null");
        return false;
    }
    m_OwnedServices = std::make_unique<RenderServices>();
    if (!m_OwnedServices)
    {
        Logger::Log::Error("DefaultWorldRenderer::Initialize: failed to allocate RenderServices");
        return false;
    }
    if (!m_OwnedServices->Initialize(context.Device))
    {
        Logger::Log::Error("DefaultWorldRenderer::Initialize: RenderServices::Initialize failed");
        m_OwnedServices.reset();
        return false;
    }
    m_Services = m_OwnedServices.get();
    m_DefaultExtension.emplace(DefaultRendererExtension{*m_Services});
    return true;
}

void DefaultWorldRenderer::Shutdown()
{
    m_DefaultExtension.reset();
    if (m_OwnedServices)
    {
        m_OwnedServices->Shutdown();
        m_OwnedServices.reset();
    }
    m_Services = nullptr;
}

Rendering::IDevice* DefaultWorldRenderer::GetDevice() const
{
    return m_Services ? m_Services->GetDevice() : nullptr;
}

void DefaultWorldRenderer::RegisterWorldHooks(ECS::World& world)
{
    RegisterRenderWorldHooks(world);
}

void DefaultWorldRenderer::AddExtractionSystems(ECS::SystemScheduleBuilder& schedule)
{
    AddRenderingSystemsToSchedule(schedule, m_Services);
}

bool DefaultWorldRenderer::BeginWorldUpdate(ECS::World& world, float32 /*deltaTime*/,
                                            WorldUpdateContext& context)
{
    Rendering::IDevice* const device = m_Services ? m_Services->GetDevice() : nullptr;
    if (!device)
        return true;

    const uint64 rebuildGeneration = device->GetDeviceRebuildGeneration();
    if (rebuildGeneration != m_LastDeviceRebuildGeneration)
    {
        m_LastDeviceRebuildGeneration = rebuildGeneration;
        if (rebuildGeneration != 0)
            RecoverEcsComponentHandlesAfterDeviceRebuild(world, *m_Services);
    }

    const Rendering::DeviceHealth health = device->GetDeviceHealth();
    if (health != Rendering::DeviceHealth::Healthy && health != Rendering::DeviceHealth::Hung)
    {
        if (!m_RenderSuppressed)
        {
            m_RenderSuppressed = true;
            m_SuppressionStart = std::chrono::steady_clock::now();
        }
        return false;
    }
    if (m_RenderSuppressed)
    {
        const double resumeMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - m_SuppressionStart).count();
        Logger::Log::Warning(
            "Q6 slice 4: render-services frame RESUMED after {:.1f}ms suppressed (device recovery); "
            "first full-lane extraction rebuilds all records this tick.",
            resumeMs);
        m_RenderSuppressed = false;
    }

    m_Services->Textures().ObserveCpuTextureWorld(
        {world.GetWorldId(), world.GetLifecycleResetGeneration()});
    m_Services->BeginWorldDrawFrame();

    const uint32_t frameToken = device->GetFrameAdvanceToken();
    m_Services->GetPerFrameWritePool().BeginFrame(frameToken);
    m_Services->GetSkinPaletteAtlas().BeginFrame(
        m_Services->GetPerFrameWritePool(), SkeletonStore::Instance().GetLivePaletteBoneCount());
    SkeletonStore::Instance().RollPaletteOffsets();
    m_Services->GetGPUAnimationDataStore().BeginFrame(frameToken);
    if (auto* retargetFeature = m_Services->GetFeature<RetargetRenderFeature>())
    {
        if (retargetFeature->IsInitialized())
            retargetFeature->BeginFrame(device->GetFrameIndex());
    }

    const std::vector<GUID> reloadedModels = m_Services->TakeModelsReloadedInPlace();
    if (!reloadedModels.empty())
    {
        m_SkeletonResolveState = {};
        const MeshReloadBoundsRefreshReport boundsReport =
            RefreshLocalBoundsAfterMeshReload(world, *m_Services, reloadedModels);
        if (boundsReport.ChangedAnything())
        {
            Logger::Log::Info(
                "[AssetReload] LocalBounds re-derived after in-place mesh reload: "
                "{} of {} renderable(s) updated ({} unresolved handle(s))",
                boundsReport.BoundsRefreshed, boundsReport.EntitiesVisited,
                boundsReport.HandlesUnresolved);
        }
    }

    if (context.SceneResolves)
    {
        context.SceneResolves->EvictModels(*m_Services, m_Services->TakeModelsInvalidated());
        BindChangedMeshRenderers(world, *m_Services, m_MeshBindGate, *context.SceneResolves);
        const auto resolveStart = std::chrono::steady_clock::now();
        context.SceneResolves->Step(world, *m_Services, context.ResolveSlice);
        if (context.LastResolveStepTime)
        {
            *context.LastResolveStepTime =
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - resolveStart);
        }
        BindChangedSkinnedMeshAnimation(world, m_SkeletonResolveState, *context.SceneResolves);
    }

    return true;
}

void DefaultWorldRenderer::EndWorldUpdate(ECS::World& /*world*/)
{
    if (m_Services && m_Services->GetDevice())
        m_Services->GetSkinPaletteAtlas().EndFrame();
}

void* DefaultWorldRenderer::QueryExtension(WorldRendererExtensionId id)
{
    if (id == DefaultRendererExtension::kExtensionId)
        return m_DefaultExtension.has_value() ? &(*m_DefaultExtension) : nullptr;
    if (id == IRenderPipelineHostExtension::kExtensionId)
        return m_Services ? static_cast<IRenderPipelineHostExtension*>(this) : nullptr;
    return nullptr;
}

std::unique_ptr<RenderServices> DefaultWorldRenderer::ReleaseRenderServices()
{
    m_DefaultExtension.reset();
    m_Services = nullptr;
    return std::move(m_OwnedServices);
}

Pipeline::RenderPipelineNodeRegistry* DefaultWorldRenderer::GetPipelineNodeRegistry()
{
    return m_Services ? m_Services->Spine().GetPipelineNodeRegistry() : nullptr;
}

} // namespace GameEngine::Engine::Renderer
