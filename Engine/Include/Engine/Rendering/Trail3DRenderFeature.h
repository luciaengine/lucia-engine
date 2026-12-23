#pragma once

#include "AssetCore/GUID.h"
#include "Components/Rendering/Trail3D.h"
#include "Engine/Rendering/DrawBindings.h"
#include "Engine/Rendering/DrawCommandProducer.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/RenderSortKey.h"
#include "Engine/Rendering/Trail3DRibbon.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Types/ScopedSubscription.h"

#include <array>
#include <unordered_map>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// View-independent snapshot of one active Trail3D entity extracted each frame.
struct Trail3DDraw
{
    ECS::EntityHandle Entity{};
    Components::Trail3D Config{};
    uint32 RenderLayers = 0xFFFFFFFFu;
    double NowSeconds = 0.0;
    Trail3DHistory History;
};

/// Push-constant block matching `Trail3DPush` in `Shaders/trail3d.vert`.
struct Trail3DPushConstants
{
    float32 Exposure[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    uint32 Batch[4] = {};
};

static_assert(sizeof(Trail3DPushConstants) == 32, "Trail3DPushConstants must match trail3d.vert");

/// Render feature drawing standalone Trail3D ribbons through the sorted transparent forward pass.
class Trail3DRenderFeature final : public IRenderFeature
{
  public:
    explicit Trail3DRenderFeature(RenderServices& services);
    ~Trail3DRenderFeature() override;

    const char* GetName() const { return "Trail3DRenderFeature"; }
    bool Initialize(Rendering::IDevice* device);
    bool IsInitialized() const { return m_Initialized; }
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    void SetTrailDraws(uint64 worldId, std::vector<Trail3DDraw>& draws);
    bool HasTrailDraws() const { return !m_Draws.empty(); }
    bool HasTrailDraws(uint64 worldId) const { return !m_Draws.empty() && m_WorldId == worldId; }

  private:
    struct TrailBatch
    {
        ECS::EntityHandle Entity{};
        RenderSortKey Sort{};
        Rendering::TextureHandle Texture{};
        Rendering::BufferHandle Segments{};
        bool Additive = false;
        uint32 FirstSegment = 0u;
        uint32 SegmentCount = 0u;
    };

    struct ViewRing
    {
        std::vector<Rendering::BufferHandle> Buffers;
        std::vector<uint32> Capacity;
    };

    struct ViewCommands
    {
        std::vector<TrailBatch> Batches;
        std::vector<Trail3DPushConstants> Pushes;
        std::vector<std::array<DrawBindings::BufferEntry, 1>> Buffers;
        std::vector<std::array<DrawBindings::TextureEntry, 1>> Textures;
    };

    void EmitDraws(ForwardEmitContext& context);
    bool EnsureQuadIndices();
    void ReleaseGpuState();
    Rendering::BufferHandle AcquireSegmentBuffer(uint32 viewId, uint32 segmentCount);

    Rendering::IDevice* m_Device = nullptr;
    bool m_Initialized = false;
    uint32 m_FramesInFlight = 1u;

    Rendering::DescriptorSetLayoutDesc m_Layout{};
    Rendering::GraphicsPipelineId m_AlphaPipelineId{};
    Rendering::GraphicsPipelineId m_AdditivePipelineId{};
    Rendering::ShaderMeta m_ShaderMeta{};
    Rendering::SamplerHandle m_Sampler{};
    Rendering::BufferHandle m_QuadIndices{};

    uint64 m_WorldId = 0u;
    std::vector<Trail3DDraw> m_Draws;
    std::vector<Trail3DSegmentGpu> m_SegmentScratch;
    std::unordered_map<uint32, ViewRing> m_ViewRings;
    std::unordered_map<uint32, ViewCommands> m_ViewCommands;
    ScopedSubscription m_ForwardSubscription;
};

} // namespace GameEngine::Engine::Renderer
