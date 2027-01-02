#pragma once

#include "Audio/AudioHandles.h"
#include "GlowingPlanktonSim.h"

#include "ECS/Systems.h"
#include "ECS/SystemScheduling.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::GlowingPlankton
{

class GlowingPlanktonSystem : public ECS::ISystem
{
public:
    static constexpr auto Cadence = ECS::SystemCadence::Frame;
    static constexpr auto Time = ECS::SystemTime::Gameplay;
    static constexpr auto RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit GlowingPlanktonSystem(Engine::Renderer::RenderServices* services);
    ~GlowingPlanktonSystem() override;

    bool RequiresExclusiveUpdate() const override { return true; }
    const char* GetName() const override { return "GlowingPlankton"; }
    void Update(ECS::World& world, float32 dt) override;

private:
    struct EntityRuntime
    {
        GlowingPlanktonSim Sim;
        PlanktonStepOutput LastOutput{};
        bool Initialized = false;
        std::uint32_t LastStepNonce = 0u;
        std::uint32_t LastRestartNonce = 0u;
        std::uint32_t LastSplashNonce = 0u;
        std::uint32_t LastSwirlNonce = 0u;
        std::uint64_t ResetEpoch = 0u;
        Audio::AudioClipHandle AmbienceClip{};
        Audio::AudioClipHandle StirClip{};
        Audio::AudioClipHandle PlopClip{};
        Audio::AudioEmitterHandle AmbienceEmitter{};
        Audio::AudioEmitterHandle StirEmitter{};
        bool AudioActive = false;
    };

    Engine::Renderer::RenderServices* m_Services = nullptr;
    std::uint64_t m_WorldId = 0u;
    std::unordered_map<std::uint64_t, EntityRuntime> m_Entities;
};

// Internal hub used by GlowingPlanktonModuleInit (Runtime plugin only).
void RuntimeSetPointer(std::uint64_t worldId, std::uint64_t entityKey, std::uint64_t pointerId,
                       float x, float z, float camDist, bool down);
void RuntimeReleasePointer(std::uint64_t worldId, std::uint64_t entityKey, std::uint64_t pointerId);
void RuntimeTriggerSplash(std::uint64_t worldId, std::uint64_t entityKey, float x, float z, float strength);
void RuntimeTriggerRandomSplash(std::uint64_t worldId, std::uint64_t entityKey);
void RuntimeTriggerDemoSwirl(std::uint64_t worldId, std::uint64_t entityKey);
bool RuntimeGetTelemetry(std::uint64_t worldId, std::uint64_t entityKey, PlanktonTelemetry& outTelemetry);

} // namespace GameEngine::GlowingPlankton
