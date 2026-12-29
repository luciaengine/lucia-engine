#pragma once

#include "Core/ThreeJsInputForwarder.h"
#include "Core/ThreeJsSession.h"
#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/RenderServices.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace GameEngine::ThreeJsRuntime
{

/// Drives enabled Components::ThreeJsScene entities inside standalone Player / Engine runtime
/// builds when the Editor is not managing playback, and presents rendered WebGL/WebGPU output
/// through RenderServices' external runtime present hook.
class ThreeJsRuntimeSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Real;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit ThreeJsRuntimeSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~ThreeJsRuntimeSystem() override;

    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    const char* GetName() const override { return "ThreeJsRuntime"; }

    void Update(ECS::World& world, float32 deltaTime) override;
    void StopSession();

    ThreeJsSession* ActiveSession() const { return m_Session.get(); }

private:
    Engine::Renderer::RenderServices* ResolveRenderServices() const;
    Engine::Renderer::RenderServices::ExternalRuntimePresentResult
    HandleExternalPresent(Rendering::RenderGraph::RGFrame& frame, uint32_t width, uint32_t height);

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    Engine::Renderer::RenderServices* m_RegisteredRenderServices = nullptr;
    std::unique_ptr<ThreeJsSession> m_Session;
    ThreeJsInputForwarder m_InputForwarder;
    ECS::EntityHandle m_CurrentEntity{};
    std::string m_CurrentEntryKey;
    std::string m_FailedKey;
    float m_ResolutionScale = 1.0f;
    uint32_t m_LastTargetW = 1280;
    uint32_t m_LastTargetH = 720;
};

} // namespace GameEngine::ThreeJsRuntime
