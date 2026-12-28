#include "ECSModules/Rendering/RenderingLoop.h"

#include "ECSModules/Rendering/SkeletonStore.h"
#include "ECSModules/Rendering/Systems/RegisterRenderingSystems.h"
#include "ECSModules/Rendering/Systems/RenderExtractionSystem.h"
#include "Engine/Rendering/DefaultWorldRenderer.h"
#include "Engine/Rendering/IWorldRenderer.h"
#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"

namespace GameEngine { namespace Engine::Renderer {

RenderingLoop::RenderingLoop() = default;
RenderingLoop::~RenderingLoop() = default;

bool RenderingLoop::Initialize(RenderServices* renderServices)
{
    if (m_Initialized)
        return true;
    m_OwnedAdapter.reset();
    if (renderServices != nullptr)
        m_OwnedAdapter = std::make_unique<DefaultWorldRenderer>(renderServices);
    return Initialize(m_OwnedAdapter.get());
}

bool RenderingLoop::Initialize(IWorldRenderer* worldRenderer)
{
    if (m_Initialized)
        return true;
    auto& js = EngineCore::GetInstance().GetJobSystem();
    m_Systems = std::make_unique<ECS::SystemManager>(&js);

    // Rendering systems can make GPU objects in their update: a feature that initializes on first use, a pipeline
    // compiled on demand. On a device that keeps GPU objects on the thread that made them, such a call from a worker
    // crashes, so the waves run on the update thread. Only this function has both the schedule and the device.
    if (worldRenderer != nullptr)
    {
        const Rendering::IDevice* device = worldRenderer->GetDevice();
        if (device != nullptr && !device->GetCapabilities().supportsMultithreadedResourceCreation)
        {
            m_Systems->SetParallelWavesEnabled(false);
            Logger::Log::Info("RenderingLoop: ECS waves pinned to the update thread — this "
                              "device confines GPU objects to their creating thread");
        }
    }

    m_Schedule = std::make_unique<ECS::SystemScheduleBuilder>();
    if (worldRenderer != nullptr && worldRenderer->GetExtension<DefaultRendererExtension>() != nullptr)
    {
        worldRenderer->AddExtractionSystems(*m_Schedule);
    }
    else
    {
        AddRenderingSystemsToSchedule(*m_Schedule, nullptr);
        if (worldRenderer != nullptr)
            worldRenderer->AddExtractionSystems(*m_Schedule);
    }
    m_ScheduleBuilt = false;

    m_WorldRenderer = worldRenderer;
    m_Initialized = true;
    return true;
}

void RenderingLoop::BuildSchedule()
{
    if (m_ScheduleBuilt)
        return;
    if (!m_Systems)
        return;

    if (m_Schedule)
    {
        m_Schedule->BuildAndRegisterWithWaves(*m_Systems);
        // The builder stays alive as the schedule model: package DLLs loaded
        // at project open / player init contribute systems after this point,
        // and IntegrateLateSystems() re-solves the plan with them included.
    }
    m_ScheduleBuilt = true;
}

void RenderingLoop::IntegrateLateSystems()
{
    if (!m_Schedule || !m_Systems || !m_ScheduleBuilt)
        return;
    m_Schedule->BuildAndRegisterWithWaves(*m_Systems);
}

void RenderingLoop::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Initialized || !m_Systems)
        return;
    // Reclaim slots retired between frames before binders allocate new ones.
    SkeletonStore::Instance().ReclaimRetiredRuntimes();
    if (!m_ScheduleBuilt)
        BuildSchedule();

    if (m_WorldRenderer)
    {
        WorldUpdateContext updateContext{};
        updateContext.SceneResolves = &m_SceneResolves;
        updateContext.ResolveSlice = m_ResolveSlice;
        updateContext.LastResolveStepTime = &m_LastResolveStepTime;
        if (!m_WorldRenderer->BeginWorldUpdate(world, deltaTime, updateContext))
            return;
    }

    m_Systems->Update(world, deltaTime);
    if (m_WorldRenderer)
        m_WorldRenderer->EndWorldUpdate(world);
    // All system waves have joined, so no lock-free reader holds a retired slot.
    SkeletonStore::Instance().ReclaimRetiredRuntimes();
}

const RenderExtractionStats* RenderingLoop::GetExtractionStats() const
{
    // A walk over the loop's systems on each call; the system keeps its address while the loop lives.
    const auto* extraction = m_Systems ? m_Systems->GetSystem<RenderExtractionSystem>() : nullptr;
    return extraction ? &extraction->GetStats() : nullptr;
}

bool RenderingLoop::SetEveryNFramesByName(const std::string& systemName, uint32 n)
{
    if (!m_Systems)
        return false;
    return m_Systems->SetSystemEveryNFramesByName(systemName, n);
}

} } // namespace GameEngine::Engine::Renderer
