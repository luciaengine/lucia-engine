#pragma once

#include "Components/Transform.h"
#include "Engine/Rendering/CameraSurfaceFeature.h"
#include "Engine/Rendering/DrawBindings.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Island.h"
#include "IslandRenderer.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/FlatMap.h"

#include <mutex>

namespace GameEngine::Engine::Renderer
{
struct ForwardEmitContext;
}

namespace GameEngine::Shadeland
{
class IslandFeature final : public Engine::Renderer::IRenderFeature
{
  public:
    explicit IslandFeature(Engine::Renderer::RenderServices& services);
    ~IslandFeature() override;
    bool WritesDynamicDepth() const override;
    void OnViewReleased(Rendering::ViewId view) override;
    void OnDeviceRebuilt(Rendering::IDevice*) override;
    void Extract(ECS::World& world, float dt);
    void Clear(uint64_t world);
    uint64_t Paint(uint64_t world, ECS::EntityHandle entity, uint32_t view, uint64_t revision,
                   const Brush& brush, const char* phase, float x, float y, bool shift);

  private:
    struct Visibility
    {
        bool Enabled = false;
        bool Hidden = false;
        bool Visible(bool editing) const { return Enabled && !(editing && Hidden); }
    };

    struct Instance
    {
        ECS::EntityHandle Entity;
        Components::ShadelandIsland Settings;
        Components::WorldTransform Pose;
        bool Hidden = false;
        double Time = 0, Beat = 0, DriftX = 0, DriftZ = 0;
        Mathematics::Vector3 Wind{};
        float Hour = 12, Rain = 0, Mist = 0;
        Visibility Ocean{}, Sky{};
    };

    struct View
    {
        uint64_t World = 0;
        ECS::EntityHandle Entity;
        uint32_t Seed = 1;
        bool Alpine = false;
        float BaseBearing = 0, BaseTide = 0;
        uint64_t Revision = 0;
        bool Failed = false;
        IslandOutput Output;
        Engine::Renderer::DrawBindings::BufferEntry DepthBuffer{};
        Engine::Renderer::DrawBindings::TextureEntry DepthTexture{};
        std::array<Engine::Renderer::DrawBindings::BufferEntry, 2> Buffers{};
        std::array<Engine::Renderer::DrawBindings::TextureEntry, 3> Textures{};
        std::unique_ptr<IslandRenderer> Native;
    };

    const Instance* VisibleIsland(Engine::Renderer::RenderServices& services, Rendering::ViewId view);
    void Release(View& view);
    void ReleaseAll();
    bool Initialize(Rendering::IDevice& device);
    bool Render(Engine::Renderer::ForwardEmitContext& context, const Rendering::CameraData& camera,
                const Instance& instance, View& view, bool editing, float exposure, Rendering::RenderGraph::RGTexture earlyDepth, Rendering::MaterialKeyword keywords);
    void Emit(Engine::Renderer::ForwardEmitContext& context, Rendering::RenderGraph::RGTexture earlyDepth, Rendering::MaterialKeyword keywords);
    mutable std::mutex m_Mutex;
    FlatMap<uint64_t, std::vector<Instance>> m_Worlds;
    FlatMap<Rendering::ViewId, std::unique_ptr<View>> m_Views;
    Rendering::IDevice* m_Device = nullptr;
    std::array<Rendering::GraphicsPipelineId, 9> m_Pipeline{};
    std::array<Rendering::ShaderMeta, 9> m_Meta;
    Rendering::SamplerHandle m_Linear, m_Point;
    Rendering::BufferHandle m_Indices;
    std::shared_ptr<Engine::Renderer::CameraSurfaceFeature::Callback> m_Subscription;
};
} // namespace GameEngine::Shadeland
