#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialGpuPool.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialViewInputs.h"
#include "JobSystem/JobCounter.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Types/FlatMap.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <vector>

namespace JobSystem { class WorkStealingThreadPool; }

namespace GameEngine::Rendering
{
struct ShaderMeta;
}

namespace GameEngine::Engine::Renderer
{

class Material;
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
    /// Preferred zero-copy shared payload bytes when bundle pages live in memory.
    std::shared_ptr<const std::vector<uint8_t>> SharedPayloadBytes{};
    /// Optional filesystem path when backed by a `.vmat` file (used for live hot-reload).
    std::filesystem::path SourceFilePath{};
    /// Optional callback for streaming or procedural page payload lookup when payload bytes are empty.
    VirtualMaterialPayloadProviderFn PayloadProvider{};
};

/// Compute-pass target buffer for GPU virtual-material page feedback entries (`uvec4` per entry
/// after a 16-byte `{Count, Capacity, 0, 0}` header at set-0 binding 78).
struct VirtualMaterialFeedbackWriteInfo
{
    Rendering::RenderGraph::RGBuffer FeedbackBuffer{};
    uint32_t Capacity = 0;
    uint64_t ByteSize = 0;

    bool IsValid() const { return FeedbackBuffer.IsValid() && Capacity > 0u; }
};

/// Diagnostic visualization overlay written into the page-table directory header.
enum class VirtualMaterialDebugMode : uint8_t
{
    None = 0,
    MipHeatmap = 1,
    PageBorders = 2,
    FallbackTint = 3,
    PhysicalLayerHash = 4,
};

/// Live per-view diagnostic snapshot of virtual material pool, residency, and upload counters.
struct VirtualMaterialViewDiagnostics
{
    Rendering::ViewId ViewId{};
    uint64_t WorldId = 0;
    bool SharedPool = false;
    bool PoolInitialized = false;
    bool UseConventionalFallback = false;
    VirtualMaterialDebugMode DebugMode = VirtualMaterialDebugMode::None;
    float MipBias = 0.0f;
    uint32_t PhysicalLayers = 0;
    uint32_t FineLayers = 0;
    uint32_t TailLayers = 0;
    uint32_t BundleCount = 0;
    uint32_t ResidentFinePages = 0;
    uint32_t QuarantinedSlots = 0;
    size_t PendingLoadCount = 0;
    size_t PendingPageUploads = 0;
    size_t PendingStagingBuffers = 0;
    size_t PendingRetiredTableBuffers = 0;
    uint64_t TotalPagesUploaded = 0;
    uint64_t TotalFeedbackRequestsProcessed = 0;
    uint64_t SkippedUnchangedTableUploads = 0;
    uint64_t PoolMigrationCount = 0;
    size_t AsyncFetchesInFlight = 0;
    uint64_t ActiveUploadRingBytes = 0;
    uint64_t EstimatedPoolVramBytes = 0;
    std::vector<uint32_t> ResidentBundleIds{};
};

/// Aggregated virtual material diagnostics across all active views.
struct VirtualMaterialDiagnosticsReport
{
    std::vector<VirtualMaterialViewDiagnostics> Views{};
    size_t ActiveViewCount = 0;
    size_t RetiredViewCount = 0;
    uint64_t DestroyedBufferCount = 0;
    uint64_t TotalPoolVramBytes = 0;
};

/// Owns per-view or shared-world virtual material physical pools, residency managers,
/// upload-ring page transfers, compute feedback readback rings, and GPU sync retirement.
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
                       uint32_t reservedTailLayers = 64u, uint64_t worldId = 0);

    /// Configures an optional worker pool for asynchronous background page fetches.
    void SetJobSystem(JobSystem::WorkStealingThreadPool* pool);
    JobSystem::WorkStealingThreadPool* JobSystem() const;
    void SetAsyncPageFetchEnabled(bool enabled);
    bool IsAsyncPageFetchEnabled() const;
    void WaitForPendingFetches();

    /// Enables or disables sharing a single physical pool across all views attached to `worldId`.
    void SetWorldPoolSharing(uint64_t worldId, bool enabled);
    bool IsWorldPoolShared(uint64_t worldId) const;
    void AttachViewToWorld(Rendering::ViewId viewId, uint64_t worldId);

    /// Sets the asset root directory for resolving relative `.vmat` bundle paths on materials.
    void SetAssetRoot(const std::filesystem::path& assetRoot);
    const std::filesystem::path& AssetRoot() const { return m_AssetRoot; }

    /// Runtime debug overlay mode and global mip bias carried in the page-table directory header.
    void SetDebugMode(Rendering::ViewId viewId, VirtualMaterialDebugMode mode);
    VirtualMaterialDebugMode GetDebugMode(Rendering::ViewId viewId) const;
    void SetDefaultDebugMode(VirtualMaterialDebugMode mode);
    VirtualMaterialDebugMode DefaultDebugMode() const;

    void SetMipBias(Rendering::ViewId viewId, float mipBias);
    float GetMipBias(Rendering::ViewId viewId) const;
    void SetDefaultMipBias(float mipBias);
    float DefaultMipBias() const;

    void SetMipFadeDurationSeconds(Rendering::ViewId viewId, float durationSeconds);
    float GetMipFadeDurationSeconds(Rendering::ViewId viewId) const;
    void SetDefaultMipFadeDurationSeconds(float durationSeconds);
    float DefaultMipFadeDurationSeconds() const;
    void AdvanceFadeClockForTesting(Rendering::ViewId viewId, double deltaSeconds);

    /// Sets project-wide defaults and applies them cleanly across existing views/world pools.
    void ApplyProjectConfiguration(const PageStreaming::VirtualMaterialPoolBudget& defaultBudget,
                                   bool shareWorldPoolByDefault, VirtualMaterialDebugMode debugMode,
                                   float mipBias, const std::filesystem::path& assetRoot = {},
                                   float mipFadeDurationSeconds = 0.0f);
    const PageStreaming::VirtualMaterialPoolBudget& DefaultBudget() const;
    bool DefaultWorldPoolSharing() const;

    /// Returns valid virtual-material inputs already published onto `frame` for `worldId`
    /// (or any valid published view pool when `worldId == 0`), without mutating graph state.
    VirtualMaterialViewInputs FindPublishedInputs(const Rendering::RenderGraph::RGFrame& frame,
                                                  uint64_t worldId = 0u) const;

    /// Returns true when `viewId`'s pool has at least one admitted bundle.
    bool HasAdmittedBundles(Rendering::ViewId viewId) const;

    /// Admits `.vmat` bundles referenced by visible materials on `viewId` that are not yet loaded.
    uint32_t AdmitAuthoredMaterialsForView(Rendering::ViewId viewId, RenderServices& services);

    /// Admits or reloads a cooked bundle on `viewId`.
    bool AdmitBundle(Rendering::ViewId viewId, const VirtualMaterialBundleRegistration& bundle);

    /// Admits a bundle on `viewId` and binds `material` to its `BundleId` for surface sampling.
    bool AdmitMaterialBundle(Rendering::ViewId viewId, Material& material,
                             const VirtualMaterialBundleRegistration& bundle);

    /// Reads the bundle header from `filePath` and streams pages on demand without buffering full payload bytes.
    bool AdmitBundleFromFile(Rendering::ViewId viewId, const std::filesystem::path& filePath,
                             uint64_t conventionalDuplicateBytes = 0, uint32_t* outBundleId = nullptr);

    /// Hot-reloads an already-admitted `.vmat` bundle from `filePath` across all matching pools,
    /// refreshing its header/page directory and invalidating cached GPU pages. Returns pools reloaded.
    uint32_t ReloadBundleFromFile(const std::filesystem::path& filePath);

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

    /// Scans `GPUScene` instances visible to `viewId`, auto-admits authored `.vmat` materials,
    /// and submits conservative distance/coverage demand.
    void SubmitWorldDrawDemand(Rendering::ViewId viewId, RenderServices& services);
    void SubmitWorldDrawDemand(Rendering::ViewId viewId, const RenderServices& services);

    /// Dispatches the compute tile-feedback pass against `depthTexture` to request fine pages.
    bool RecordTileFeedbackPass(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId,
                                const RenderServices& services,
                                Rendering::RenderGraph::RGTexture depthTexture,
                                uint32_t tileSize = 16u, uint32_t maxEntries = 256u);

    /// Interns and pre-warms the compute tile-feedback pipeline ahead of record.
    void RequestFeedbackPipelineAhead(Rendering::IDevice* device);

    /// Reserves a rotating GPU feedback buffer for a compute pass on `frame` and schedules header clear.
    VirtualMaterialFeedbackWriteInfo BeginFeedbackWrite(Rendering::RenderGraph::RGFrame& frame,
                                                        Rendering::ViewId viewId,
                                                        uint32_t maxEntries = 256u);

    /// Records the split-buffer resolve if required by the backend (safe no-op on mappable storage).
    void ResolveFeedbackWrite(Rendering::RenderGraph::RGContext& context, Rendering::ViewId viewId,
                              Rendering::BufferHandle writeHandle);

    /// Reclaims any completed GPU staging/table/pool retirements across active and retired pools.
    void CollectRetiredResources();

    /// Idempotent per `(frame, pool)` declaration: provisions pools/tables, fetches and copies queued
    /// page/tail payloads into `RGUploadRing`, and publishes `VirtualMaterialViewInputs`.
    VirtualMaterialViewInputs DeclareForView(Rendering::RenderGraph::RGFrame& frame,
                                             Rendering::ViewId viewId, RenderServices& services);

    /// Returns a diagnostic snapshot of every active view and unique pool allocation.
    VirtualMaterialDiagnosticsReport ReportDiagnostics() const;

    /// Returns the most recently packed `baseWord` offset for `bundleId` in `viewId`'s table slice.
    std::optional<uint32_t> FindBundleBaseWord(Rendering::ViewId viewId, uint32_t bundleId) const;

    const PageStreaming::VirtualMaterialResidencyManager* ViewResidency(Rendering::ViewId viewId) const;
    const VirtualMaterialGpuPool* ViewPool(Rendering::ViewId viewId) const;

    bool HasView(Rendering::ViewId viewId) const;
    size_t ActiveViewCount() const;
    size_t RetiredViewCount() const;
    size_t PendingUploadBatchCount(Rendering::ViewId viewId) const;
    size_t PendingPageUploadCount(Rendering::ViewId viewId) const;
    size_t PendingStagingBufferCount(Rendering::ViewId viewId) const;
    size_t PendingRetiredTableBufferCount(Rendering::ViewId viewId) const;
    uint64_t TotalPagesUploaded(Rendering::ViewId viewId) const;
    uint64_t TotalFeedbackRequestsProcessed(Rendering::ViewId viewId) const;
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
        bool TailFetchInFlight = false;
    };

    struct StagedTailUpload
    {
        uint32_t BundleId = 0;
        uint32_t PhysicalLayer = PageStreaming::kNoPage;
        Rendering::BufferHandle UploadBuffer{};
        uint64_t UploadOffset = 0;
        uint64_t ByteSize = 0;
    };

    struct StagedFineUpload
    {
        PageStreaming::VirtualMaterialPageKey Key{};
        uint32_t SlotGeneration = 0;
        uint32_t PhysicalLayer = PageStreaming::kNoPage;
        Rendering::BufferHandle UploadBuffer{};
        uint64_t UploadOffset = 0;
        uint64_t ByteSize = 0;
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
        std::unique_ptr<VirtualMaterialGpuPool> MigrationSource{};
        std::vector<uint32_t> MigrationLayers{};
        bool SkipTableUpload = false;
    };

    struct CompletedPageFetch
    {
        uint64_t PoolGeneration = 0;
        bool IsTail = false;
        uint32_t BundleId = 0;
        PageStreaming::VirtualMaterialPageKey Key{};
        uint32_t SlotGeneration = 0;
        uint32_t PhysicalLayer = PageStreaming::kNoPage;
        std::vector<uint8_t> Payload{};
        bool Succeeded = false;
    };
    struct PoolContext;
    struct ViewState;

    ViewState* EnsureViewLocked(Rendering::ViewId viewId);
    void AttachViewToWorldLocked(ViewState& viewState, uint64_t worldId);
    std::shared_ptr<PoolContext> FindPoolByGenerationLocked(uint64_t poolGeneration) const;
    void CollectUniqueActivePoolsLocked(std::vector<PoolContext*>& outPools) const;
    void DrainCompletedFeedbackLocked(PoolContext& pool, Rendering::IDevice* device);
    void RetireCompletedInPoolLocked(PoolContext& pool, Rendering::IDevice* device,
                                     std::vector<Rendering::BufferHandle>& buffersToDestroy,
                                     std::vector<RetiredPoolHandles>& poolsToDestroy);
    void CollectRetiredPoolsLocked(std::vector<Rendering::BufferHandle>& buffersToDestroy,
                                   std::vector<RetiredPoolHandles>& poolsToDestroy);
    void CancelUnsubmittedForFrameLocked(PoolContext& pool, const Rendering::RenderGraph::RGFrame& frame,
                                         std::vector<Rendering::BufferHandle>& buffersToDestroy);
    void ExecuteUploadBatch(uint64_t poolGeneration, uint64_t batchId, uint64_t frameIndex,
                            const VirtualMaterialViewInputs& published,
                            const Rendering::RenderGraph::RGUploadRing::Alloc& tableUpload,
                            Rendering::RenderGraph::RGContext& context);
    void SubmitWorldDrawDemandImpl(Rendering::ViewId viewId, const RenderServices& services,
                                   RenderServices* mutableServices);
    bool EnsureFeedbackPipelineLocked(Rendering::IDevice* device);
    void ResetFeedbackPipeline(Rendering::IDevice* device);
    void FlushRetiredResources(Rendering::IDevice* device,
                               std::vector<Rendering::BufferHandle>& buffersToDestroy,
                               std::vector<RetiredPoolHandles>& poolsToDestroy);

    mutable std::mutex m_Mutex;
    Rendering::IDevice* m_Device = nullptr;
    JobSystem::WorkStealingThreadPool* m_JobPool = nullptr;
    bool m_JobSystemExplicitlySet = false;
    bool m_AsyncPageFetchEnabled = true;
    uint64_t m_NextPoolGeneration = 1;
    uint64_t m_NextBatchId = 1;
    uint64_t m_DestroyedBufferCount = 0;
    std::filesystem::path m_AssetRoot{};
    VirtualMaterialDebugMode m_DefaultDebugMode = VirtualMaterialDebugMode::None;
    float m_DefaultMipBias = 0.0f;
    float m_DefaultMipFadeDurationSeconds = 0.0f;
    bool m_HasDefaultBudget = false;
    PageStreaming::VirtualMaterialPoolBudget m_DefaultBudget{};
    bool m_DefaultWorldPoolSharing = false;
    bool m_FeedbackLoadAttempted = false;
    std::unique_ptr<Rendering::ShaderMeta> m_FeedbackMeta;
    Rendering::ComputePipelineId m_FeedbackPipeline{};
    Rendering::DescriptorSetLayoutDesc m_FeedbackSet0Layout{};
    Rendering::SamplerHandle m_FeedbackDepthSampler{};
    FlatMap<Rendering::ViewId, std::unique_ptr<ViewState>> m_Views;
    FlatMap<uint64_t, bool> m_SharedWorldIds;
    FlatMap<uint64_t, std::shared_ptr<PoolContext>> m_SharedWorldPools;
    std::vector<std::shared_ptr<PoolContext>> m_RetiredPools;
    mutable std::mutex m_FetchMutex;
    JobSystem::JobCounter m_FetchCounter;
    size_t m_FetchesInFlight = 0;
    std::deque<CompletedPageFetch> m_CompletedFetches;
};

} // namespace GameEngine::Engine::Renderer
