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
#include <vector>

namespace GameEngine::Intertidal
{

// Schedules an RG copy pass uploading tightly packed RGBA8 pixels into dstTexture.
bool UploadRgba8ToRGTexture(Rendering::RenderGraph::RGFrame& frame,
                            const char* passName,
                            Rendering::RenderGraph::RGTexture dstTexture,
                            const std::uint8_t* pixels,
                            std::uint32_t width,
                            std::uint32_t height);

// Renders enabled Components::IntertidalWater entities as live world-space quads
// through RenderServices::SetWorldSpaceUIQuads with zero dependency on Lucia's
// built-in water modules or render graph.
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
        std::unique_ptr<IntertidalSession> Session;
        std::mutex PixelMutex;
        std::vector<std::uint8_t> Pixels;
        std::uint32_t PixelWidth = 0u;
        std::uint32_t PixelHeight = 0u;
        std::uint64_t UploadedRevision = 0u;
        std::uint64_t LatestRevision = 0u;
        bool InitFailed = false;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::unordered_map<std::uint64_t, std::shared_ptr<EntityRuntime>> m_Entities;
};

} // namespace GameEngine::Intertidal
