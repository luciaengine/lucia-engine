#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/Types.h"

#include <memory>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Engine::Renderer
{

class RenderServices;
class TextureService;

// Published per-view runtime virtual texture resources. CacheTexture and PageTable are external
// RG imports owned by the feature; CacheHandle is a GENERAL-resident RGBA8 texture array, and the
// page table slice is a subrange of TableBuffer.
struct RuntimeVirtualTextureViewBinding
{
    Rendering::RenderGraph::RGTexture CacheTexture{};
    Rendering::RenderGraph::RGBuffer PageTable{};
    Rendering::TextureHandle CacheHandle{};
    Rendering::TextureViewHandle CacheArrayView{};
    Rendering::SamplerHandle Sampler{};
    Rendering::BufferHandle TableBuffer{};
    uint64_t TableByteOffset = 0u;
    uint64_t TableByteSize = 0u;
    uint32_t PhysicalLayers = 0u;
    uint64_t WorldId = 0u;
    uint64_t VolumeEntityKey = 0u;
    RuntimeVirtualTextureProjection Projection = RuntimeVirtualTextureProjection::XZ;

    bool IsValid() const
    {
        return CacheTexture.IsValid() && PageTable.IsValid() && CacheHandle.IsValid() &&
               TableBuffer.IsValid() && TableByteSize != 0u && PhysicalLayers != 0u;
    }
};

// Owns authored runtime virtual texture volumes, their CPU/GPU page caches and bounded projection
// passes. One active volume per view is selected by proximity; pages become sampleable only after
// their projection submission retires.
class RuntimeVirtualTextureFeature final : public IRenderFeature
{
  public:
    RuntimeVirtualTextureFeature();
    ~RuntimeVirtualTextureFeature() override;

    RuntimeVirtualTextureFeature(const RuntimeVirtualTextureFeature&) = delete;
    RuntimeVirtualTextureFeature& operator=(const RuntimeVirtualTextureFeature&) = delete;

    // Stores the device that owns projection pipelines and persistent page caches. Idempotent for
    // the same device; resources are created lazily when a valid authored volume is declared.
    void Initialize(Rendering::IDevice* device);

    // Copies enabled volumes of one world into the authored snapshot with real TextureService
    // handles. Call from world extraction before frame declaration. Safe across extraction workers.
    void ExtractVolumes(ECS::World& world, TextureService& textures, uint64_t worldId);

    // Selects the active valid volume for `viewId`, uploads this frame's page-table slice and
    // imports the cache texture and table buffer into `frame`. Returns false when no volume is
    // active or its sources or GPU resources are not ready. Call before declaring world reads.
    bool AcquireViewResources(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId,
                              RenderServices& services, RuntimeVirtualTextureViewBinding& out);

    // Schedule asynchronous page requests from single-sample world depth.
    void RecordDepthFeedback(Rendering::RenderGraph::RGFrame&, Rendering::ViewId, RenderServices&,
                             Rendering::RenderGraph::RGTexture);

    void DeclareFrameStage(Rendering::RenderGraph::RGFrame& frame, RenderServices& services) override;
    void OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame,
                            const Rendering::IDevice::GpuSyncToken& token) override;
    void OnFrameAbortedRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};

} // namespace GameEngine::Engine::Renderer
