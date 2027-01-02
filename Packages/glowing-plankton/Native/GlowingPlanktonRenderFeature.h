#pragma once

#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonRenderer.h"
#include "GlowingPlanktonSim.h"

#include "Engine/Rendering/DrawBindings.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Core/Pipeline/PipelineIdentifiers.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/ScopedSubscription.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
struct ForwardEmitContext;
}

namespace GameEngine::GlowingPlankton
{

struct PlanktonSceneEntity
{
    std::uint64_t EntityKey = 0u;
    std::uint64_t WorldId = 0u;
    Mathematics::Vector3 Position{};
    Mathematics::Quaternion Rotation{};
    float UniformScale = 1.0f;
    std::uint64_t ResetEpoch = 0u;
    Components::GlowingPlankton Settings{};
    PlanktonStepOutput Step{};
};

class GlowingPlanktonRenderFeature final : public Engine::Renderer::IRenderFeature
{
public:
    explicit GlowingPlanktonRenderFeature(Engine::Renderer::RenderServices& services);
    ~GlowingPlanktonRenderFeature() override;

    bool WritesDynamicDepth() const override { return m_HasActiveEntities.load(std::memory_order_relaxed); }
    void OnViewReleased(Rendering::ViewId viewId) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void SetActiveEntities(std::uint64_t worldId, std::vector<PlanktonSceneEntity> entities);
    void ClearEntities(std::uint64_t worldId);
    void ClearAllEntities();

private:
    struct CompositeCache
    {
        std::array<Engine::Renderer::DrawBindings::BufferEntry, 1> Buffers{};
        std::array<Engine::Renderer::DrawBindings::TextureEntry, 3> Textures{};
    };

    struct ViewState
    {
        std::uint64_t EntityKey = 0u;
        std::uint64_t WorldId = 0u;
        std::uint64_t LastResetEpoch = 0u;
        std::unique_ptr<GlowingPlanktonRenderer> Renderer;
        PlanktonFrameOutput Output{};
        CompositeCache Cache{};
    };

    bool InitializeComposite(Rendering::IDevice* device);
    void ReleaseAll();
    void EmitDraws(Engine::Renderer::ForwardEmitContext& context);

    ScopedSubscription m_ForwardSubscription;
    Rendering::IDevice* m_Device = nullptr;
    Rendering::GraphicsPipelineId m_CompositePipeline{};
    Rendering::ShaderMeta m_CompositeMeta{};
    Rendering::BufferHandle m_TriIB{};
    Rendering::SamplerHandle m_LinearClamp{};
    Rendering::SamplerHandle m_PointClamp{};
    bool m_InitFailed = false;

    std::mutex m_Mutex;
    std::unordered_map<std::uint64_t, std::vector<PlanktonSceneEntity>> m_EntitiesByWorld;
    std::unordered_map<Rendering::ViewId, ViewState> m_Views;
    std::atomic<bool> m_HasActiveEntities{false};
};

} // namespace GameEngine::GlowingPlankton
