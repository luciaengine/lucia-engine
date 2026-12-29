#pragma once

#include "RavineSession.h"

#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/RenderServices.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace GameEngine::Ravine
{

class RavineSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Real;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit RavineSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~RavineSystem() override;

    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    const char* GetName() const override { return "RavineGorge"; }

    void Update(ECS::World& world, float32 deltaTime) override;
    void ClearAll();

private:
    struct EntityRuntime
    {
        std::shared_ptr<RavineSession> Session;
        std::uint32_t SeenResetNonce = 0u;
        float StatusRefreshAccum = 0.0f;
        std::uint8_t LastState = 0xFFu;
        std::uint8_t LastProgress = 0xFFu;
        std::uint8_t LastZeroCopy = 0xFFu;
        std::uint32_t LastWidth = 0u;
        std::uint32_t LastHeight = 0u;
        std::string LastStage;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::uint64_t m_WorldId = 0u;
    std::unordered_map<std::uint64_t, EntityRuntime> m_Entities;
};

} // namespace GameEngine::Ravine
