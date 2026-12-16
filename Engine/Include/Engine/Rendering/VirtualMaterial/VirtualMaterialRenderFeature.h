#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialGpuPool.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialViewInputs.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "Rendering/Core/Device.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Callback returning the 3-plane payload for `key` matching `VirtualMaterialPagePayloadBytes`.
using VirtualMaterialPayloadProviderFn = std::function<bool(
    const PageStreaming::VirtualMaterialPageKey& key, std::vector<uint8_t>& outPayload)>;

/// Registration payload and streaming policy for one bundle admitted to a view.
struct VirtualMaterialBundleRegistration
{
    PageStreaming::VirtualMaterialBundleHeader Header{};
    uint64_t ConventionalDuplicateBytes = 0;
    /// Optional contiguous cooked payload bytes when all bundle pages reside in memory.
    std::vector<uint8_t> PayloadBytes{};
    /// Optional callback for streaming or procedural page payload lookup when `PayloadBytes` is empty.
    VirtualMaterialPayloadProviderFn PayloadProvider{};
};

/// Owns per-view virtual material physical pools, residency managers, staging upload passes,
/// and GPU sync-token retirement integrated with `RenderServices` and `FrameOrchestrator`.
class VirtualMaterialRenderFeature final : public IRenderFeature
{
  public:
    VirtualMaterialRenderFeature();
    ~VirtualMaterialRenderFeature() override;

    VirtualMaterialRenderFeature(const VirtualMaterialRenderFeature&) = delete;
    VirtualMaterialRenderFeature& operator=(const VirtualMaterialRenderFeature&) = delete;

    void Initialize(Rendering::IDevice* device);
    void OnViewReleased(Rendering::ViewId viewId) override;
    void DeclareFrameStage(Rendering::RenderGraph::RGFrame& frame, RenderServices& services) override;
    void OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame,
                            const Rendering::IDevice::GpuSyncToken& token) override;
    void OnFrameAbortedRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

    /// Sets the pool budget and reserved tail-layer capacity for `viewId`.
    bool ConfigureView(Rendering::ViewId viewId, const PageStreaming::VirtualMaterialPoolBudget& budget,
                       uint32_t reservedTailLayers = 8u);

    /// Admits or reloads a cooked bundle on `viewId`.
    bool AdmitBundle(Rendering::ViewId viewId, const VirtualMaterialBundleRegistration& bundle);

    /// Removes `bundleId` from `viewId` and drops its page-table entries on the next sync.
    bool RemoveBundle(Rendering::ViewId viewId, uint32_t bundleId);

    /// Submits normalized UV streaming demand for `bundleId` on `viewId`.
    void SubmitUvDemand(Rendering::ViewId viewId, uint32_t bundleId, float uMin, float vMin,
                        float uMax, float vMax, uint8_t desiredMip, float projectedCoverage = 1.0f,
                        float distanceSq = 0.0f);

    /// Submits page-level residency feedback requests for `viewId`.
    void SubmitFeedbackRequests(Rendering::ViewId viewId,
                                std::span<const PageStreaming::VirtualMaterialPageKey> feedback,
                                float baseDistanceSq = 1.0f);

    /// Reclaims any completed GPU staging/table/pool retirements across active and retired views.
    void CollectRetiredResources();

    /// Idempotent per `(frame, viewId)` declaration: provisions pools/tables, schedules queued
    /// page/tail copies into the frame graph, and publishes `VirtualMaterialViewInputs`.
    VirtualMaterialViewInputs DeclareForView(Rendering::RenderGraph::RGFrame& frame,
                                             Rendering::ViewId viewId, RenderServices& services);

    /// Returns the most recently packed `baseWord` offset for `bundleId` in `viewId`'s table slice.
    std::optional<uint32_t> FindBundleBaseWord(Rendering::ViewId viewId, uint32_t bundleId) const;

    const PageStreaming::VirtualMaterialResidencyManager* ViewResidency(Rendering::ViewId viewId) const;
    const VirtualMaterialGpuPool* ViewPool(Rendering::ViewId viewId) const;

    bool HasView(Rendering::ViewId viewId) const;
    size_t ActiveViewCount() const;
    size_t RetiredViewCount() const;
    size_t PendingUploadBatchCount(Rendering::ViewId viewId) const;
    size_t PendingStagingBufferCount(Rendering::ViewId viewId) const;
    size_t PendingRetiredTableBufferCount(Rendering::ViewId viewId) const;
    uint64_t DestroyedBufferCount() const;

  private:
    struct RetiredPoolHandles
    {
        Rendering::TextureViewHandle ColorView{};
        Rendering::TextureViewHandle NormalView{};
        Rendering::TextureViewHandle OrmView{};
        Rendering::TextureHandle ColorTexture{};
        Rendering::TextureHandle NormalTexture{};
        Rendering::TextureHandle OrmTexture{};
        Rendering::SamplerHandle Sampler{};
        Rendering::BufferHandle TableBuffer{};
    };

    struct BundleRecord
    {
        VirtualMaterialBundleRegistration Registration{};
        uint32_t TailSlot = 0;
        uint32_t TailLayer = PageStreaming::kNoPage;
        bool TailUploaded = false;
    };

    struct StagedTailUpload
    {
        uint32_t BundleId = 0;
        uint32_t PhysicalLayer = PageStreaming::kNoPage;
        Rendering::BufferHandle StagingBuffer{};
    };

    struct StagedFineUpload
    {
        PageStreaming::VirtualMaterialPageKey Key{};
        uint32_t SlotGeneration = 0;
        uint32_t PhysicalLayer = PageStreaming::kNoPage;
        Rendering::BufferHandle StagingBuffer{};
    };

    struct PendingFrameBatch
    {
        uint64_t BatchId = 0;
        Rendering::RenderGraph::RGFrame* Frame = nullptr;
        uint64_t FrameIndex = 0;
        bool Submitted = false;
        bool Committed = false;
        bool NoGpuWorkSubmitted = false;
        bool WaitPreviousGraphicsFallback = false;
        bool FallbackArmed = false;
        Rendering::IDevice::GpuSyncToken CompletionToken{};
        std::vector<StagedTailUpload> TailUploads{};
        std::vector<StagedFineUpload> FineUploads{};
        std::vector<Rendering::BufferHandle> StagingBuffers{};
        std::vector<Rendering::BufferHandle> RetiredTableBuffers{};
        std::vector<RetiredPoolHandles> RetiredPools{};
    };

    struct ViewState;

    ViewState* EnsureViewLocked(Rendering::ViewId viewId);
    ViewState* FindViewByGenerationLocked(Rendering::ViewId viewId, uint64_t generation);
    void RetireCompletedInViewLocked(ViewState& state, Rendering::IDevice* device,
                                     std::vector<Rendering::BufferHandle>& buffersToDestroy,
                                     std::vector<RetiredPoolHandles>& poolsToDestroy);
    void CollectRetiredViewsLocked(std::vector<Rendering::BufferHandle>& buffersToDestroy,
                                   std::vector<RetiredPoolHandles>& poolsToDestroy);
    void CancelUnsubmittedForFrameLocked(ViewState& state, const Rendering::RenderGraph::RGFrame& frame,
                                         std::vector<Rendering::BufferHandle>& buffersToDestroy);
    void ExecuteUploadBatch(Rendering::ViewId viewId, uint64_t viewGeneration, uint64_t batchId,
                            uint64_t frameIndex, const VirtualMaterialViewInputs& published,
                            const Rendering::RenderGraph::RGUploadRing::Alloc& tableUpload,
                            Rendering::RenderGraph::RGContext& context);
    void FlushRetiredResources(Rendering::IDevice* device,
                               std::vector<Rendering::BufferHandle>& buffersToDestroy,
                               std::vector<RetiredPoolHandles>& poolsToDestroy);

    mutable std::mutex m_Mutex;
    Rendering::IDevice* m_Device = nullptr;
    uint64_t m_NextViewGeneration = 1;
    uint64_t m_NextBatchId = 1;
    uint64_t m_DestroyedBufferCount = 0;
    FlatMap<Rendering::ViewId, std::unique_ptr<ViewState>> m_Views;
    std::vector<std::unique_ptr<ViewState>> m_RetiredViews;
};

} // namespace GameEngine::Engine::Renderer
