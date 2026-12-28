#pragma once

#include "ECS/ChangeFilter.h"
#include "Engine/Rendering/IWorldRenderer.h"
#include "Engine/Rendering/SkeletonResolveState.h"

#include <chrono>
#include <memory>
#include <optional>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Default IWorldRenderer implementation backed by RenderServices and .rendergraph pipelines.
/// Supports both owning creation (via Initialize) and a non-owning adapter over a borrowed RenderServices.
class DefaultWorldRenderer final : public IWorldRenderer, private IRenderPipelineHostExtension
{
  public:
    DefaultWorldRenderer();
    explicit DefaultWorldRenderer(RenderServices* borrowedServices);
    ~DefaultWorldRenderer() override;

    DefaultWorldRenderer(const DefaultWorldRenderer&) = delete;
    DefaultWorldRenderer& operator=(const DefaultWorldRenderer&) = delete;

    bool Initialize(const RendererInitContext& context) override;
    void Shutdown() override;
    Rendering::IDevice* GetDevice() const override;

    void RegisterWorldHooks(ECS::World& world) override;
    void AddExtractionSystems(ECS::SystemScheduleBuilder& schedule) override;
    bool BeginWorldUpdate(ECS::World& world, float32 deltaTime, WorldUpdateContext& context) override;
    void EndWorldUpdate(ECS::World& world) override;

    void* QueryExtension(WorldRendererExtensionId id) override;

    std::unique_ptr<RenderServices> ReleaseRenderServices();

  private:
    Pipeline::RenderPipelineNodeRegistry* GetPipelineNodeRegistry() override;

    std::unique_ptr<RenderServices> m_OwnedServices;
    RenderServices* m_Services = nullptr;
    std::optional<DefaultRendererExtension> m_DefaultExtension;

    uint64 m_LastDeviceRebuildGeneration = 0;
    bool m_RenderSuppressed = false;
    std::chrono::steady_clock::time_point m_SuppressionStart{};
    ECS::ChangeGate m_MeshBindGate{};
    SkeletonResolveState m_SkeletonResolveState{};
};

} // namespace GameEngine::Engine::Renderer
