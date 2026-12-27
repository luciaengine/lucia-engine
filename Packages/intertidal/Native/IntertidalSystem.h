#pragma once

#include "IntertidalSession.h"

#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace GameEngine::Intertidal
{

// Schedules an RG copy pass uploading tightly packed RGBA8 pixels into dstTexture.
// Used by the dockable Intertidal Studio editor panel viewport.
bool UploadRgba8ToRGTexture(Rendering::RenderGraph::RGFrame& frame,
                            const char* passName,
                            Rendering::RenderGraph::RGTexture dstTexture,
                            const std::uint8_t* pixels,
                            std::uint32_t width,
                            std::uint32_t height);

// Steps Components::IntertidalWater simulations once per entity per frame and publishes
// them to IntertidalRenderFeature for 3D scene rendering inside WorldRenderNode.
class IntertidalSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Real;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::EditAndPlay;

    explicit IntertidalSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~IntertidalSystem() override;

    bool RequiresExclusiveUpdate() const override { return true; }
    const char* GetName() const override { return "IntertidalWater"; }

    void Update(ECS::World& world, float32 deltaTime) override;
    void ClearAll();

private:
    struct EntityRuntime
    {
        std::shared_ptr<IntertidalSession> Session;
        std::shared_ptr<std::mutex> SessionMutex;
        bool InitFailed = false;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::unordered_map<std::uint64_t, EntityRuntime> m_Entities;
};

} // namespace GameEngine::Intertidal
