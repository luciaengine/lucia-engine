#pragma once

#include "ECS/Systems.h"
#include "Core/Engine.h"
#include "ECS/SystemScheduling.h"
#include "Engine/Rendering/SceneResolveService.h"

#include <chrono>
#include <memory>

namespace GameEngine {
struct SceneLoaderTestAccess;

namespace Engine::Renderer {

class IWorldRenderer;
class RenderServices;
struct RenderExtractionStats;

class RenderingLoop {
public:
    // The main-thread time the engine's resolve service may spend each frame
    // binding models and materials that have landed (SceneResolveService::Step).
    static constexpr std::chrono::microseconds kResolveFrameSlice{2000};

    RenderingLoop();
    ~RenderingLoop();

    // Initialize the shared schedule and bind the active world renderer.
    bool Initialize(IWorldRenderer* worldRenderer);
    bool Initialize(RenderServices* renderServices);

    // Modules add systems to the shared schedule before building it.
    // The schedule is built lazily on the first Update() if not built explicitly.
    // The builder outlives the build (it is the persistent schedule model), so
    // late registrants — package DLLs loaded at project open / player init —
    // add their systems here too, then call IntegrateLateSystems().
    ECS::SystemScheduleBuilder& GetScheduleBuilder() { return *m_Schedule; }
    void BuildSchedule();

    // Re-solve the wave plan after systems were added to the schedule builder
    // post-build. Late systems land in exactly the wave a from-scratch build
    // would give them (declared phase/order/dependencies honored).
    // Main thread, between Update ticks.
    void IntegrateLateSystems();

    // Step all registered systems for the given world
    void Update(ECS::World& world, float32 deltaTime);

    // Access to underlying SystemManager for advanced customization
    ECS::SystemManager* GetSystemManager() { return m_Systems.get(); }

    /// The statistics of this loop's RenderExtractionSystem: they describe the world this loop
    /// updates. Null until the schedule is built. The pointer is valid while this loop lives;
    /// read it on the thread that calls Update, outside Update.
    const RenderExtractionStats* GetExtractionStats() const;

    // The engine's resolve service for the session: every unresolved
    // MeshRenderer of the world this loop updates goes through it. A host
    // hands it a freshly loaded scene (EnqueueWorld) and reads its batch.
    SceneResolveService& GetSceneResolveService() { return m_SceneResolves; }
    /// The resolve service's main-thread slice per frame: kResolveFrameSlice, or what the
    /// SceneLoader sets from its frame budget while a load runs.
    void SetResolveSlice(std::chrono::microseconds slice) { m_ResolveSlice = slice; }
    /// The main-thread time the resolve service took in the last Update.
    std::chrono::microseconds LastResolveStepTime() const { return m_LastResolveStepTime; }

    // Convenience: configure frequency by system name (Every N frames)
    bool SetEveryNFramesByName(const std::string& systemName, uint32 n);

private:
    // The SceneLoader tests read m_ResolveSlice through SceneLoaderTestAccess.
    friend struct ::GameEngine::SceneLoaderTestAccess;

    std::unique_ptr<ECS::SystemManager> m_Systems;
    std::unique_ptr<ECS::SystemScheduleBuilder> m_Schedule;
    std::unique_ptr<IWorldRenderer> m_OwnedAdapter;
    IWorldRenderer* m_WorldRenderer = nullptr;
    bool m_Initialized = false;
    bool m_ScheduleBuilt = false;
    SceneResolveService m_SceneResolves;
    std::chrono::microseconds m_ResolveSlice = kResolveFrameSlice;
    std::chrono::microseconds m_LastResolveStepTime{0};
};

} } // namespace GameEngine::Engine::Renderer
