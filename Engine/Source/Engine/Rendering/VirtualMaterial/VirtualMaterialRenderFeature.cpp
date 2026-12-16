#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"

#include "Core/Engine.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "JobSystem/ParallelAlgorithms.h"
#include "Logger/Logger.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGReadbackRing.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;

namespace
{

constexpr uint32_t kMinReservedTableWords = 256u;
constexpr uint32_t kFeedbackHeaderUints = 4u;

struct FeedbackReadbackPayload
{
    uint32_t Capacity = 0;
};

struct PageFetchJob
{
    bool IsTail = false;
    uint32_t BundleId = 0;
    PageStreaming::VirtualMaterialPageKey Key{};
    uint32_t SlotGeneration = 0;
    uint32_t PhysicalLayer = PageStreaming::kNoPage;
    PageStreaming::VirtualMaterialBundleHeader Header{};
    std::vector<uint8_t> PayloadBytes{};
    VirtualMaterialPayloadProviderFn PayloadProvider{};
    std::vector<uint8_t> FetchedPayload{};
    bool Succeeded = false;
};

PageStreaming::VirtualMaterialPoolBudget DefaultViewBudget(
    const Rendering::IDevice* device, PageStreaming::VirtualMaterialEncoding encoding)
{
    PageStreaming::VirtualMaterialPoolBudget budget{};
    budget.Encoding = encoding;
    budget.MaterialTextureBudgetBytes = 64ull * 1024ull * 1024ull;
    budget.ProfileLayerCap = 64u;
    budget.MinUsableLayers = 2u;
    budget.FramesInFlight = device ? std::max(1u, device->GetFramesInFlight()) : 3u;
    budget.MaxReadsPerFrame = 8u;
    budget.MaxUploadsPerFrame = 8u;
    budget.MaxTableUpdatesPerFrame = 16u;
    return budget;
}

uint32_t BundleTableWordRequirement(const PageStreaming::VirtualMaterialBundleHeader& header)
{
    uint32_t words = 4u + static_cast<uint32_t>(header.Mips.size()) * 4u;
    for (const auto& mip : header.Mips)
        words += mip.PagesX * mip.PagesY;
    return words;
}

bool FetchBundlePagePayload(const PageStreaming::VirtualMaterialBundleHeader& header,
                            std::span<const uint8_t> payloadBytes,
                            const VirtualMaterialPayloadProviderFn& provider,
                            const PageStreaming::VirtualMaterialPageKey& key,
                            std::vector<uint8_t>& outPayload)
{
    if (!payloadBytes.empty())
    {
        std::string err;
        return PageStreaming::ReadVirtualMaterialPagePayload(payloadBytes, header, key.MipLevel,
                                                             key.PageX, key.PageY, outPayload, err);
    }
    if (provider)
        return provider(key, outPayload);
    return false;
}

Rendering::TextureFormat ColorPoolFormatFor(PageStreaming::VirtualMaterialEncoding enc)
{
    return enc == PageStreaming::VirtualMaterialEncoding::Bc7Bc5
               ? Rendering::TextureFormat::BC7_SRGB
               : Rendering::TextureFormat::RGBA8_SRGB;
}

Rendering::TextureFormat NormalPoolFormatFor(PageStreaming::VirtualMaterialEncoding enc)
{
    return enc == PageStreaming::VirtualMaterialEncoding::Bc7Bc5
               ? Rendering::TextureFormat::BC5_UNORM
               : Rendering::TextureFormat::RGBA8_UNORM;
}

Rendering::TextureFormat OrmPoolFormatFor(PageStreaming::VirtualMaterialEncoding enc)
{
    return enc == PageStreaming::VirtualMaterialEncoding::Bc7Bc5
               ? Rendering::TextureFormat::BC7_UNORM
               : Rendering::TextureFormat::RGBA8_UNORM;
}

uint64_t EstimatePoolVramBytes(uint32_t physicalLayers, PageStreaming::VirtualMaterialEncoding encoding,
                               uint32_t ringSlots, uint32_t ringSlotWords)
{
    const uint64_t perLayerBytes = PageStreaming::VirtualMaterialPagePayloadBytes(encoding);
    const uint64_t textureBytes = static_cast<uint64_t>(physicalLayers) * perLayerBytes;
    const uint64_t tableBytes =
        static_cast<uint64_t>(ringSlots) * ringSlotWords * sizeof(uint32_t);
    return textureBytes + tableBytes;
}

} // namespace

struct VirtualMaterialRenderFeature::PoolContext
{
    explicit PoolContext(uint64_t generation,
                         const PageStreaming::VirtualMaterialPoolBudget& budget,
                         uint64_t worldId, bool isShared)
        : Generation(generation),
          WorldId(worldId),
          IsShared(isShared),
          Budget(budget),
          Residency(budget)
    {
    }

    uint64_t Generation = 0;
    uint64_t WorldId = 0;
    bool IsShared = false;
    PageStreaming::VirtualMaterialPoolBudget Budget{};
    uint32_t ReservedTailLayers = 8u;
    bool BudgetConfigured = false;
    bool HasCustomFormat = false;
    PageStreaming::VirtualMaterialResidencyManager Residency;
    VirtualMaterialGpuPool Pool{};
    uint32_t AllocatedFineLayers = 0;
    uint32_t AllocatedTailLayers = 0;
    Rendering::BufferHandle FallbackTableBuffer{};
    FlatMap<uint32_t, BundleRecord> Bundles{};
    FlatMap<uint32_t, VirtualMaterialGpuBundleTableRange> ActiveBundleRanges{};
    std::vector<RetiredPoolHandles> PendingRetiredPools{};
    std::vector<PendingFrameBatch> PendingBatches{};
    RenderGraph::RGFrame* DeclaredFrame = nullptr;
    uint64_t DeclaredFrameIndex = 0;
    VirtualMaterialViewInputs DeclaredInputs{};
    RenderGraph::RGReadbackRing<FeedbackReadbackPayload> FeedbackRing{};
    uint32_t FeedbackCapacity = 0;
    uint64_t TotalPagesUploaded = 0;
    uint64_t TotalFeedbackRequestsProcessed = 0;
    uint64_t ActiveUploadRingBytes = 0;

    bool HasLiveGpuWork() const
    {
        return !PendingBatches.empty() || !PendingRetiredPools.empty();
    }

    void CollectRetiredPoolHandlesFromPool(std::vector<RetiredPoolHandles>& outHandles)
    {
        if (!Pool.IsInitialized())
            return;
        RetiredPoolHandles retired{};
        retired.ColorView = Pool.ColorView();
        retired.NormalView = Pool.NormalView();
        retired.OrmView = Pool.OrmView();
        retired.ColorTexture = Pool.ColorTexture();
        retired.NormalTexture = Pool.NormalTexture();
        retired.OrmTexture = Pool.OrmTexture();
        retired.Sampler = Pool.LinearClampSampler();
        retired.TableBuffer = Pool.TableRingBuffer();
        outHandles.push_back(retired);
        Pool.ForgetHandlesForDeviceRebuild();
        AllocatedFineLayers = 0;
        AllocatedTailLayers = 0;
    }

    void ForgetAllHandlesOnRebuild(uint32_t maxDeviceLayers)
    {
        Pool.ForgetHandlesForDeviceRebuild();
        FeedbackRing.Destroy(nullptr);
        FeedbackCapacity = 0;
        AllocatedFineLayers = 0;
        AllocatedTailLayers = 0;
        FallbackTableBuffer = {};
        PendingRetiredPools.clear();
        for (auto& batch : PendingBatches)
        {
            batch.StagingBuffers.clear();
            batch.RetiredTableBuffers.clear();
            batch.RetiredPools.clear();
        }
        PendingBatches.clear();
        for (auto& [bundleId, record] : Bundles)
        {
            (void)bundleId;
            record.TailUploaded = false;
            record.TailLayer = PageStreaming::kNoPage;
        }
        ActiveBundleRanges.Clear();
        DeclaredFrame = nullptr;
        DeclaredFrameIndex = 0;
        DeclaredInputs = {};
        Residency.OnDeviceRebuild(maxDeviceLayers);
    }

    void ReleaseAllHandles(Rendering::IDevice* device,
                           std::vector<Rendering::BufferHandle>& buffersToDestroy,
                           std::vector<RetiredPoolHandles>& poolsToDestroy)
    {
        DeclaredFrame = nullptr;
        DeclaredFrameIndex = 0;
        DeclaredInputs = {};
        FeedbackRing.Destroy(device);
        FeedbackCapacity = 0;
        CollectRetiredPoolHandlesFromPool(poolsToDestroy);
        if (FallbackTableBuffer.IsValid())
        {
            buffersToDestroy.push_back(FallbackTableBuffer);
            FallbackTableBuffer = {};
        }
        for (const auto& pool : PendingRetiredPools)
            poolsToDestroy.push_back(pool);
        PendingRetiredPools.clear();
        for (const auto& batch : PendingBatches)
        {
            for (const auto buffer : batch.StagingBuffers)
                buffersToDestroy.push_back(buffer);
            for (const auto buffer : batch.RetiredTableBuffers)
                buffersToDestroy.push_back(buffer);
            for (const auto& retiredPool : batch.RetiredPools)
                poolsToDestroy.push_back(retiredPool);
        }
        PendingBatches.clear();
    }
};

struct VirtualMaterialRenderFeature::ViewState
{
    ViewState(Rendering::ViewId viewId, uint64_t worldId, std::shared_ptr<PoolContext> poolState)
        : ViewId(viewId), WorldId(worldId), PoolState(std::move(poolState))
    {
    }

    Rendering::ViewId ViewId{};
    uint64_t WorldId = 0;
    std::shared_ptr<PoolContext> PoolState;
};

VirtualMaterialRenderFeature::VirtualMaterialRenderFeature() = default;

VirtualMaterialRenderFeature::~VirtualMaterialRenderFeature()
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
            pool->ReleaseAllHandles(device, buffersToDestroy, poolsToDestroy);
        for (const auto& retired : m_RetiredPools)
            retired->ReleaseAllHandles(device, buffersToDestroy, poolsToDestroy);
        m_Views.Clear();
        m_SharedWorldPools.Clear();
        m_RetiredPools.clear();
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::Initialize(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    m_Device = device;
}

void VirtualMaterialRenderFeature::FlushRetiredResources(
    Rendering::IDevice* device, std::vector<Rendering::BufferHandle>& buffersToDestroy,
    std::vector<RetiredPoolHandles>& poolsToDestroy)
{
    if (!device)
        return;

    uint64_t destroyed = 0;
    for (const Rendering::BufferHandle buffer : buffersToDestroy)
    {
        if (buffer.IsValid())
        {
            device->DestroyBuffer(buffer);
            ++destroyed;
        }
    }
    for (const RetiredPoolHandles& pool : poolsToDestroy)
    {
        if (pool.ColorView.IsValid())
            device->DestroyTextureView(pool.ColorView);
        if (pool.NormalView.IsValid())
            device->DestroyTextureView(pool.NormalView);
        if (pool.OrmView.IsValid())
            device->DestroyTextureView(pool.OrmView);
        if (pool.ColorTexture.IsValid())
            device->DestroyTexture(pool.ColorTexture);
        if (pool.NormalTexture.IsValid())
            device->DestroyTexture(pool.NormalTexture);
        if (pool.OrmTexture.IsValid())
            device->DestroyTexture(pool.OrmTexture);
        if (pool.Sampler.IsValid())
            device->DestroySampler(pool.Sampler);
        if (pool.TableBuffer.IsValid())
        {
            device->DestroyBuffer(pool.TableBuffer);
            ++destroyed;
        }
    }
    if (destroyed > 0)
    {
        std::lock_guard lock(m_Mutex);
        m_DestroyedBufferCount += destroyed;
    }
}

VirtualMaterialRenderFeature::ViewState* VirtualMaterialRenderFeature::EnsureViewLocked(
    Rendering::ViewId viewId)
{
    if (auto* existing = m_Views.Find(viewId))
        return existing->get();

    const PageStreaming::VirtualMaterialPoolBudget budget =
        DefaultViewBudget(m_Device, PageStreaming::VirtualMaterialEncoding::Rgba8);
    auto poolState = std::make_shared<PoolContext>(m_NextPoolGeneration++, budget, 0u, false);
    auto created = std::make_unique<ViewState>(viewId, 0u, std::move(poolState));
    ViewState* createdView = created.get();
    m_Views.InsertOrAssign(viewId, std::move(created));
    return createdView;
}

void VirtualMaterialRenderFeature::AttachViewToWorldLocked(ViewState& viewState, uint64_t worldId)
{
    viewState.WorldId = worldId;
    if (worldId == 0u || !m_SharedWorldIds.Find(worldId))
        return;

    std::shared_ptr<PoolContext> sharedPool;
    if (auto* foundPool = m_SharedWorldPools.Find(worldId))
    {
        sharedPool = *foundPool;
    }
    else
    {
        const PageStreaming::VirtualMaterialPoolBudget budget =
            DefaultViewBudget(m_Device, PageStreaming::VirtualMaterialEncoding::Rgba8);
        sharedPool = std::make_shared<PoolContext>(m_NextPoolGeneration++, budget, worldId, true);
        m_SharedWorldPools.InsertOrAssign(worldId, sharedPool);
    }

    if (viewState.PoolState == sharedPool)
        return;

    std::shared_ptr<PoolContext> oldPool = std::move(viewState.PoolState);
    viewState.PoolState = std::move(sharedPool);
    if (oldPool && oldPool.use_count() == 1)
    {
        bool stillReferenced = false;
        for (const auto& [otherViewId, otherView] : m_Views)
        {
            (void)otherViewId;
            if (otherView->PoolState == oldPool)
            {
                stillReferenced = true;
                break;
            }
        }
        if (!stillReferenced)
            m_RetiredPools.push_back(std::move(oldPool));
    }
}

std::shared_ptr<VirtualMaterialRenderFeature::PoolContext>
VirtualMaterialRenderFeature::FindPoolByGenerationLocked(uint64_t poolGeneration) const
{
    for (const auto& [viewId, view] : m_Views)
    {
        (void)viewId;
        if (view->PoolState && view->PoolState->Generation == poolGeneration)
            return view->PoolState;
    }
    for (const auto& [worldId, pool] : m_SharedWorldPools)
    {
        (void)worldId;
        if (pool && pool->Generation == poolGeneration)
            return pool;
    }
    for (const auto& retired : m_RetiredPools)
    {
        if (retired && retired->Generation == poolGeneration)
            return retired;
    }
    return nullptr;
}

void VirtualMaterialRenderFeature::CollectUniqueActivePoolsLocked(
    std::vector<PoolContext*>& outPools) const
{
    outPools.clear();
    const auto addUnique = [&outPools](PoolContext* candidate)
    {
        if (!candidate)
            return;
        if (std::find(outPools.begin(), outPools.end(), candidate) == outPools.end())
            outPools.push_back(candidate);
    };
    for (const auto& [viewId, view] : m_Views)
    {
        (void)viewId;
        addUnique(view->PoolState.get());
    }
    for (const auto& [worldId, pool] : m_SharedWorldPools)
    {
        (void)worldId;
        addUnique(pool.get());
    }
}

void VirtualMaterialRenderFeature::DrainCompletedFeedbackLocked(PoolContext& pool,
                                                                Rendering::IDevice* device)
{
    if (!device || !pool.FeedbackRing.IsInitialized())
        return;

    FeedbackReadbackPayload payload{};
    const void* mapped = pool.FeedbackRing.MapNewestReady(device, &payload);
    if (!mapped)
        return;

    const auto* words = static_cast<const uint32_t*>(mapped);
    const uint32_t writtenCount = words[0];
    const uint32_t reportedCapacity = words[1];
    const uint32_t entryCount = std::min({writtenCount, reportedCapacity, payload.Capacity});
    if (entryCount > 0u)
    {
        std::vector<PageStreaming::VirtualMaterialPageKey> keys;
        keys.reserve(entryCount);
        for (uint32_t index = 0u; index < entryCount; ++index)
        {
            const uint32_t base = kFeedbackHeaderUints + index * 4u;
            const uint32_t bundleId = words[base + 0u];
            const uint32_t mipLevel = words[base + 1u];
            const uint32_t pageX = words[base + 2u];
            const uint32_t pageY = words[base + 3u];
            if (bundleId == 0u || !pool.Bundles.Find(bundleId))
                continue;
            keys.push_back(PageStreaming::VirtualMaterialPageKey{
                bundleId, pool.Residency.BundleRevision(bundleId),
                static_cast<uint8_t>(std::min<uint32_t>(mipLevel, 255u)), pageX, pageY});
        }
        if (!keys.empty())
        {
            pool.Residency.SubmitFeedbackRequests(keys, 1.0f);
            pool.TotalFeedbackRequestsProcessed += keys.size();
        }
    }
    pool.FeedbackRing.Unmap(device);
}

void VirtualMaterialRenderFeature::RetireCompletedInPoolLocked(
    PoolContext& pool, Rendering::IDevice* device,
    std::vector<Rendering::BufferHandle>& buffersToDestroy,
    std::vector<RetiredPoolHandles>& poolsToDestroy)
{
    if (!device)
        return;

    std::erase_if(pool.PendingBatches,
                  [device, &buffersToDestroy, &poolsToDestroy](PendingFrameBatch& batch)
                  {
                      if (!batch.Submitted)
                          return false;
                      bool ready = batch.NoGpuWorkSubmitted;
                      if (!ready && batch.CompletionToken.IsValid())
                      {
                          ready = device->QueryGpuSyncToken(batch.CompletionToken) ==
                                  Rendering::IDevice::GpuSyncStatus::Complete;
                      }
                      else if (!ready && batch.WaitPreviousGraphicsFallback)
                      {
                          if (!batch.FallbackArmed)
                          {
                              batch.FallbackArmed = true;
                              return false;
                          }
                          ready = device->IsPreviousFrameGraphicsComplete();
                      }
                      if (!ready)
                          return false;
                      for (const auto buffer : batch.StagingBuffers)
                          buffersToDestroy.push_back(buffer);
                      for (const auto buffer : batch.RetiredTableBuffers)
                          buffersToDestroy.push_back(buffer);
                      for (const auto& retiredPool : batch.RetiredPools)
                          poolsToDestroy.push_back(retiredPool);
                      return true;
                  });
}

void VirtualMaterialRenderFeature::CollectRetiredPoolsLocked(
    std::vector<Rendering::BufferHandle>& buffersToDestroy,
    std::vector<RetiredPoolHandles>& poolsToDestroy)
{
    std::erase_if(m_RetiredPools,
                  [this, &buffersToDestroy, &poolsToDestroy](std::shared_ptr<PoolContext>& retired)
                  {
                      RetireCompletedInPoolLocked(*retired, m_Device, buffersToDestroy,
                                                  poolsToDestroy);
                      if (retired->HasLiveGpuWork())
                          return false;
                      retired->ReleaseAllHandles(m_Device, buffersToDestroy, poolsToDestroy);
                      return true;
                  });
}

void VirtualMaterialRenderFeature::CancelUnsubmittedForFrameLocked(
    PoolContext& pool, const RenderGraph::RGFrame& frame,
    std::vector<Rendering::BufferHandle>& buffersToDestroy)
{
    if (pool.DeclaredFrame == &frame)
    {
        pool.DeclaredFrame = nullptr;
        pool.DeclaredFrameIndex = 0;
        pool.DeclaredInputs = {};
    }
    pool.FeedbackRing.CancelUnsubmitted(frame);

    std::erase_if(
        pool.PendingBatches,
        [&pool, &frame, &buffersToDestroy](PendingFrameBatch& batch)
        {
            if (batch.Frame != &frame || batch.Submitted)
                return false;
            if (!batch.Committed)
            {
                for (const auto& fineUpload : batch.FineUploads)
                    pool.Residency.CancelPendingUpload(fineUpload.Key, fineUpload.SlotGeneration);
            }
            for (const auto buffer : batch.StagingBuffers)
                buffersToDestroy.push_back(buffer);
            // Retired table buffers or pools from a resize may still be referenced by submitted
            // GPU frames; hand them back rather than freeing them before those frames complete.
            if (!batch.RetiredPools.empty())
            {
                pool.PendingRetiredPools.insert(pool.PendingRetiredPools.end(),
                                                batch.RetiredPools.begin(),
                                                batch.RetiredPools.end());
            }
            if (!batch.RetiredTableBuffers.empty())
            {
                if (!pool.PendingBatches.empty())
                {
                    PendingFrameBatch* latestSubmitted = nullptr;
                    for (auto& existing : pool.PendingBatches)
                    {
                        if (existing.Submitted)
                            latestSubmitted = &existing;
                    }
                    if (latestSubmitted)
                    {
                        latestSubmitted->RetiredTableBuffers.insert(
                            latestSubmitted->RetiredTableBuffers.end(),
                            batch.RetiredTableBuffers.begin(), batch.RetiredTableBuffers.end());
                        batch.RetiredTableBuffers.clear();
                    }
                }
                for (const auto buffer : batch.RetiredTableBuffers)
                {
                    RetiredPoolHandles dummy{};
                    dummy.TableBuffer = buffer;
                    pool.PendingRetiredPools.push_back(dummy);
                }
            }
            return true;
        });
}

void VirtualMaterialRenderFeature::SetWorldPoolSharing(uint64_t worldId, bool enabled)
{
    if (worldId == 0u)
        return;

    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        if (enabled)
        {
            m_SharedWorldIds.InsertOrAssign(worldId, true);
            for (auto& [viewId, view] : m_Views)
            {
                (void)viewId;
                if (view->WorldId == worldId)
                    AttachViewToWorldLocked(*view, worldId);
            }
        }
        else
        {
            m_SharedWorldIds.Erase(worldId);
            m_SharedWorldPools.Erase(worldId);
            for (auto& [viewId, view] : m_Views)
            {
                (void)viewId;
                if (view->WorldId == worldId && view->PoolState && view->PoolState->IsShared)
                {
                    const PageStreaming::VirtualMaterialPoolBudget budget =
                        DefaultViewBudget(device, PageStreaming::VirtualMaterialEncoding::Rgba8);
                    view->PoolState =
                        std::make_shared<PoolContext>(m_NextPoolGeneration++, budget, worldId, false);
                }
            }
        }
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

bool VirtualMaterialRenderFeature::IsWorldPoolShared(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    return m_SharedWorldIds.Find(worldId) != nullptr;
}

void VirtualMaterialRenderFeature::AttachViewToWorld(Rendering::ViewId viewId, uint64_t worldId)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        ViewState* view = EnsureViewLocked(viewId);
        AttachViewToWorldLocked(*view, worldId);
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

bool VirtualMaterialRenderFeature::ConfigureView(
    Rendering::ViewId viewId, const PageStreaming::VirtualMaterialPoolBudget& budget,
    uint32_t reservedTailLayers, uint64_t worldId)
{
    Rendering::IDevice* device = nullptr;
    std::lock_guard lock(m_Mutex);
    device = m_Device;
    ViewState* view = EnsureViewLocked(viewId);
    if (worldId != 0u)
        AttachViewToWorldLocked(*view, worldId);
    PoolContext& pool = *view->PoolState;

    PageStreaming::VirtualMaterialPoolBudget resolved = budget;
    if (resolved.FramesInFlight == 0u)
        resolved.FramesInFlight = device ? std::max(1u, device->GetFramesInFlight()) : 3u;
    pool.Budget = resolved;
    pool.ReservedTailLayers = std::max(1u, reservedTailLayers);
    pool.BudgetConfigured = true;
    pool.HasCustomFormat = true;
    pool.CollectRetiredPoolHandlesFromPool(pool.PendingRetiredPools);
    pool.Residency = PageStreaming::VirtualMaterialResidencyManager(resolved);

    // Preserve already-admitted bundles across budget reconfiguration.
    std::vector<BundleRecord> preserved;
    preserved.reserve(pool.Bundles.Size());
    for (const auto& [bundleId, record] : pool.Bundles)
    {
        (void)bundleId;
        preserved.push_back(record);
    }
    pool.Bundles.Clear();
    for (auto& record : preserved)
    {
        if (!pool.Residency.AdmitBundle(record.Registration.Header,
                                         record.Registration.ConventionalDuplicateBytes))
            return false;
        record.TailUploaded = false;
        record.TailLayer = PageStreaming::kNoPage;
        pool.Bundles.InsertOrAssign(record.Registration.Header.BundleId, std::move(record));
    }
    pool.DeclaredFrame = nullptr;
    pool.DeclaredFrameIndex = 0;
    pool.DeclaredInputs = {};
    return true;
}

bool VirtualMaterialRenderFeature::AdmitBundle(Rendering::ViewId viewId,
                                               const VirtualMaterialBundleRegistration& bundle)
{
    if (bundle.Header.Mips.empty() || bundle.Header.TailStartMip >= bundle.Header.Mips.size())
        return false;

    std::lock_guard lock(m_Mutex);
    ViewState* view = EnsureViewLocked(viewId);
    PoolContext& pool = *view->PoolState;
    if (!pool.BudgetConfigured && !pool.HasCustomFormat && pool.Bundles.Empty())
    {
        pool.Budget = DefaultViewBudget(m_Device, bundle.Header.Encoding);
        pool.HasCustomFormat = true;
        pool.Residency = PageStreaming::VirtualMaterialResidencyManager(pool.Budget);
    }

    const uint32_t oldPlanLayers = pool.Residency.PoolPlan().PhysicalLayers;
    if (!pool.Residency.AdmitBundle(bundle.Header, bundle.ConventionalDuplicateBytes))
        return false;

    uint32_t nextTailSlot = 0u;
    std::vector<bool> usedSlots(std::max<size_t>(pool.ReservedTailLayers, pool.Bundles.Size() + 1u),
                                false);
    for (const auto& [id, rec] : pool.Bundles)
    {
        (void)id;
        if (rec.TailSlot < usedSlots.size())
            usedSlots[rec.TailSlot] = true;
    }
    while (nextTailSlot < usedSlots.size() && usedSlots[nextTailSlot])
        ++nextTailSlot;

    BundleRecord record{};
    record.Registration = bundle;
    record.TailSlot = nextTailSlot;
    record.TailLayer = PageStreaming::kNoPage;
    record.TailUploaded = false;
    pool.Bundles.InsertOrAssign(bundle.Header.BundleId, std::move(record));

    if (pool.Residency.PoolPlan().PhysicalLayers != oldPlanLayers)
    {
        for (auto& [id, rec] : pool.Bundles)
        {
            (void)id;
            rec.TailUploaded = false;
            rec.TailLayer = PageStreaming::kNoPage;
        }
    }
    pool.DeclaredFrame = nullptr;
    return true;
}

bool VirtualMaterialRenderFeature::AdmitMaterialBundle(Rendering::ViewId viewId, Material& material,
                                                       const VirtualMaterialBundleRegistration& bundle)
{
    if (!AdmitBundle(viewId, bundle))
        return false;
    material.SetVirtualMaterialBundleId(bundle.Header.BundleId);
    return true;
}

bool VirtualMaterialRenderFeature::AdmitBundleFromFile(Rendering::ViewId viewId,
                                                       const std::filesystem::path& filePath,
                                                       uint64_t conventionalDuplicateBytes,
                                                       uint32_t* outBundleId)
{
    PageStreaming::VirtualMaterialBundleHeader diskHeader{};
    std::string error;
    if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(filePath, diskHeader, error))
    {
        LOG_WARNING("VirtualMaterial: failed to read bundle header '{}': {}", filePath.string(),
                    error);
        return false;
    }

    VirtualMaterialBundleRegistration reg{};
    reg.Header = diskHeader;
    reg.ConventionalDuplicateBytes = conventionalDuplicateBytes;
    reg.PayloadProvider = [filePath, cachedHeader = diskHeader](
                              const PageStreaming::VirtualMaterialPageKey& key,
                              std::vector<uint8_t>& outPayload) -> bool
    {
        std::string readError;
        return PageStreaming::ReadVirtualMaterialPagePayloadFromFile(
            filePath, cachedHeader, key.MipLevel, key.PageX, key.PageY, outPayload, readError);
    };

    if (!AdmitBundle(viewId, reg))
        return false;

    if (outBundleId)
        *outBundleId = diskHeader.BundleId;
    return true;
}

bool VirtualMaterialRenderFeature::RemoveBundle(Rendering::ViewId viewId, uint32_t bundleId)
{
    std::lock_guard lock(m_Mutex);
    auto* found = m_Views.Find(viewId);
    if (!found || !(*found)->PoolState)
        return false;
    PoolContext& pool = *(*found)->PoolState;
    if (!pool.Bundles.Erase(bundleId))
        return false;
    pool.ActiveBundleRanges.Erase(bundleId);
    pool.DeclaredFrame = nullptr;
    return true;
}

void VirtualMaterialRenderFeature::SubmitUvDemand(Rendering::ViewId viewId, uint32_t bundleId,
                                                  float uMin, float vMin, float uMax, float vMax,
                                                  uint8_t desiredMip, float projectedCoverage,
                                                  float distanceSq)
{
    std::lock_guard lock(m_Mutex);
    if (auto* found = m_Views.Find(viewId); found && (*found)->PoolState)
    {
        (*found)->PoolState->Residency.SubmitUvDemand(bundleId, uMin, vMin, uMax, vMax, desiredMip,
                                                      projectedCoverage, distanceSq);
    }
}

void VirtualMaterialRenderFeature::SubmitFeedbackRequests(
    Rendering::ViewId viewId, std::span<const PageStreaming::VirtualMaterialPageKey> feedback,
    float baseDistanceSq)
{
    std::lock_guard lock(m_Mutex);
    if (auto* found = m_Views.Find(viewId); found && (*found)->PoolState)
        (*found)->PoolState->Residency.SubmitFeedbackRequests(feedback, baseDistanceSq);
}

void VirtualMaterialRenderFeature::SubmitWorldDrawDemand(Rendering::ViewId viewId,
                                                         const RenderServices& services)
{
    const Rendering::GPUScene* scene = services.GetGPUScene();
    if (!scene)
        return;

    const auto& instances = scene->GetInstances();
    if (instances.empty())
        return;

    const Rendering::ViewDesc* viewDesc = services.Views().FindViewDesc(viewId);
    const Rendering::CameraData camera = services.Views().ResolveCameraData(viewId);
    Mathematics::Vector3Int eyeSector{};
    Mathematics::Vector3 eyeLocal{};
    camera.Eye.ToSector(eyeSector, eyeLocal);
    const float projScale = std::max(0.5f, std::abs(camera.proj[1][1]));
    const uint32_t viewLayerMask =
        viewDesc ? viewDesc->renderLayerMask.Bits : 0xFFFFFFFFu;
    const uint64_t descWorldId = viewDesc ? viewDesc->worldId : 0u;

    struct BundleDemandAggregate
    {
        uint8_t DesiredMip = 255u;
        float ProjectedCoverage = 0.0f;
        float MinDistanceSq = 0.0f;
        bool Initialized = false;
    };

    std::lock_guard lock(m_Mutex);
    auto* foundView = m_Views.Find(viewId);
    if (!foundView || !(*foundView)->PoolState)
        return;

    ViewState& view = *(*foundView);
    if (descWorldId != 0u && descWorldId != view.WorldId)
        AttachViewToWorldLocked(view, descWorldId);
    PoolContext& pool = *view.PoolState;
    if (pool.Bundles.Empty())
        return;

    const uint32_t viewWorldKey =
        view.WorldId != 0u ? Rendering::PackWorldKey16(view.WorldId) : 0u;
    FlatMap<uint32_t, BundleDemandAggregate> perBundleDemand;

    for (const Rendering::GPUInstance& instance : instances)
    {
        if (instance.meshIndex == Rendering::kTombstoneIndex ||
            instance.materialIndex == Rendering::kTombstoneIndex)
            continue;
        if ((instance.renderLayerMask & viewLayerMask) == 0u)
            continue;
        if (viewWorldKey != 0u)
        {
            const uint32_t instanceWorldKey = Rendering::UnpackWorldKey16(instance.flags);
            if (instanceWorldKey != 0u && instanceWorldKey != viewWorldKey)
                continue;
        }

        const Material* material =
            services.Materials().FindMaterialByGpuIndex(instance.materialIndex);
        if (!material)
            continue;
        const uint32_t bundleId = material->GetVirtualMaterialBundleId();
        if (bundleId == 0u)
            continue;
        const BundleRecord* record = pool.Bundles.Find(bundleId);
        if (!record || record->Registration.Header.Mips.empty())
            continue;

        const Mathematics::Vector3 centerRelative = Rendering::SectorLocalPointRelativeTo(
            instance.boundingCenter, instance.sectorPacked[0], instance.sectorPacked[1], eyeSector);
        const float centerDistance = (centerRelative - eyeLocal).Length();
        const float radius = std::max(0.05f, instance.boundingRadius);
        const float surfaceDistance = std::max(0.01f, centerDistance - radius);
        const float coverage = std::clamp((radius * projScale) / surfaceDistance, 0.0f, 1.0f);

        const uint8_t maxMip =
            static_cast<uint8_t>(std::max<size_t>(1u, record->Registration.Header.Mips.size()) - 1u);
        uint8_t desiredMip = 0u;
        if (coverage < 0.25f)
        {
            const float mipEstimate =
                std::max(0.0f, std::log2(std::max(1.0f, 0.25f / std::max(coverage, 1.0e-4f))));
            desiredMip = static_cast<uint8_t>(
                std::min<uint32_t>(maxMip, static_cast<uint32_t>(mipEstimate)));
        }

        BundleDemandAggregate& agg = perBundleDemand.GetOrInsert(bundleId);
        const float distanceSq = surfaceDistance * surfaceDistance;
        if (!agg.Initialized)
        {
            agg.DesiredMip = desiredMip;
            agg.ProjectedCoverage = coverage;
            agg.MinDistanceSq = distanceSq;
            agg.Initialized = true;
        }
        else
        {
            agg.DesiredMip = std::min(agg.DesiredMip, desiredMip);
            agg.ProjectedCoverage = std::max(agg.ProjectedCoverage, coverage);
            agg.MinDistanceSq = std::min(agg.MinDistanceSq, distanceSq);
        }
    }

    for (const auto& [bundleId, agg] : perBundleDemand)
    {
        if (!agg.Initialized)
            continue;
        pool.Residency.SubmitUvDemand(bundleId, 0.0f, 0.0f, 1.0f, 1.0f, agg.DesiredMip,
                                      agg.ProjectedCoverage, agg.MinDistanceSq);
    }
}

VirtualMaterialFeedbackWriteInfo VirtualMaterialRenderFeature::BeginFeedbackWrite(
    RenderGraph::RGFrame& frame, Rendering::ViewId viewId, uint32_t maxEntries)
{
    if (maxEntries == 0u)
        return {};

    Rendering::IDevice* device = nullptr;
    Rendering::BufferHandle ringWriteBuffer{};
    uint64_t ringByteSize = 0;
    uint32_t capacity = 0;
    std::string passName;
    std::string bufferName;

    {
        std::lock_guard lock(m_Mutex);
        if (!m_Device && frame.Device())
            m_Device = frame.Device();
        device = m_Device ? m_Device : frame.Device();
        if (!device)
            return {};

        ViewState* view = EnsureViewLocked(viewId);
        PoolContext& pool = *view->PoolState;

        if (!pool.FeedbackRing.IsInitialized() || pool.FeedbackCapacity < maxEntries)
        {
            const uint32_t framesInFlight =
                std::max(1u, pool.Budget.FramesInFlight > 0u ? pool.Budget.FramesInFlight
                                                             : device->GetFramesInFlight());
            const uint32_t slotCount =
                framesInFlight + RenderGraph::RGReadbackRing<FeedbackReadbackPayload>::kSlotsPastFramesInFlight;
            Rendering::BufferDesc ringDesc{};
            ringDesc.size = (static_cast<uint64_t>(kFeedbackHeaderUints) +
                             static_cast<uint64_t>(maxEntries) * 4u) *
                            sizeof(uint32_t);
            ringDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                                   Rendering::BufferUsage::TransferDst);
            ringDesc.memoryUsage = Rendering::BufferMemoryUsage::Readback;
            ringDesc.debugName = "VirtualMaterial.Feedback";
            if (!pool.FeedbackRing.Init(device, ringDesc, slotCount,
                                        RenderGraph::RGReadbackRetention::SupersedeUnread))
                return {};
            pool.FeedbackCapacity = maxEntries;
        }

        capacity = pool.FeedbackCapacity;
        ringByteSize = pool.FeedbackRing.SlotBytes();
        const FeedbackReadbackPayload payload{capacity};
        ringWriteBuffer = pool.FeedbackRing.BeginWrite(frame, payload);
        if (!ringWriteBuffer.IsValid())
            return {};

        const std::string suffix = ".View" + std::to_string(static_cast<uint32_t>(viewId));
        bufferName = "VirtualMaterial.FeedbackBuffer" + suffix;
        passName = "VirtualMaterial.FeedbackClear" + suffix;
    }

    const RenderGraph::RGUploadRing::Alloc headerUpload = frame.AllocUpload(16u, 16u);
    if (!headerUpload.Valid())
        return {};

    const uint32_t headerWords[4]{0u, capacity, 0u, 0u};
    std::memcpy(headerUpload.Ptr, headerWords, sizeof(headerWords));

    const RenderGraph::RGBuffer feedbackRg =
        frame.ImportExternalBuffer(bufferName.c_str(), ringWriteBuffer, ringByteSize);
    const auto clearPass = frame.AddPass(
        passName.c_str(), Rendering::PassPhase::kEarlySetup,
        [feedbackRg](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(feedbackRg, RenderGraph::RGBufferWrite::CopyDst);
        },
        [feedbackRg, headerUpload](RenderGraph::RGContext& context)
        {
            if (!context.Cmd)
                return;
            const Rendering::BufferHandle dstBuffer = context.GetBuffer(feedbackRg);
            if (dstBuffer.IsValid())
                context.Cmd->CopyBuffer(headerUpload.Buffer, dstBuffer, 16u, headerUpload.Offset, 0u);
        });

    if (!clearPass.IsValid())
        return {};

    return VirtualMaterialFeedbackWriteInfo{feedbackRg, capacity};
}

void VirtualMaterialRenderFeature::ResolveFeedbackWrite(RenderGraph::RGContext& context,
                                                        Rendering::ViewId viewId,
                                                        Rendering::BufferHandle writeHandle)
{
    if (!context.Cmd || !writeHandle.IsValid())
        return;

    std::lock_guard lock(m_Mutex);
    if (auto* found = m_Views.Find(viewId); found && (*found)->PoolState)
        (*found)->PoolState->FeedbackRing.RecordResolve(context.Cmd, writeHandle);
}

void VirtualMaterialRenderFeature::CollectRetiredResources()
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
            RetireCompletedInPoolLocked(*pool, device, buffersToDestroy, poolsToDestroy);
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::DeclareFrameStage(RenderGraph::RGFrame& frame,
                                                     RenderServices& /*services*/)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        if (!m_Device && frame.Device())
            m_Device = frame.Device();
        device = m_Device ? m_Device : frame.Device();
        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
        {
            RetireCompletedInPoolLocked(*pool, device, buffersToDestroy, poolsToDestroy);
            DrainCompletedFeedbackLocked(*pool, device);
        }
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnViewReleased(Rendering::ViewId viewId)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        auto* found = m_Views.Find(viewId);
        if (found)
        {
            std::shared_ptr<PoolContext> poolState = std::move((*found)->PoolState);
            const uint64_t worldId = (*found)->WorldId;
            m_Views.Erase(viewId);

            if (poolState)
            {
                bool stillReferencedByView = false;
                for (const auto& [otherViewId, otherView] : m_Views)
                {
                    (void)otherViewId;
                    if (otherView->PoolState == poolState)
                    {
                        stillReferencedByView = true;
                        break;
                    }
                }
                if (!stillReferencedByView)
                {
                    if (poolState->IsShared && worldId != 0u)
                    {
                        if (auto* sharedEntry = m_SharedWorldPools.Find(worldId);
                            sharedEntry && *sharedEntry == poolState)
                        {
                            m_SharedWorldPools.Erase(worldId);
                        }
                    }
                    RetireCompletedInPoolLocked(*poolState, device, buffersToDestroy, poolsToDestroy);
                    if (poolState->HasLiveGpuWork())
                        m_RetiredPools.push_back(std::move(poolState));
                    else
                        poolState->ReleaseAllHandles(device, buffersToDestroy, poolsToDestroy);
                }
            }
        }
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnFrameSubmittedRG(RenderGraph::RGFrame& frame,
                                                        const Rendering::IDevice::GpuSyncToken& token)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        const bool noGpuSubmissions = (frame.Stats().SubmissionsMade == 0u);
        const auto stampPool =
            [device, &frame, &token, noGpuSubmissions, &buffersToDestroy, &poolsToDestroy,
             this](PoolContext& pool)
        {
            pool.FeedbackRing.OnFrameSubmitted(frame, token);
            for (auto& batch : pool.PendingBatches)
            {
                if (batch.Frame == &frame && !batch.Submitted)
                {
                    if (!batch.Committed)
                    {
                        for (const auto& fineUpload : batch.FineUploads)
                        {
                            pool.Residency.CancelPendingUpload(fineUpload.Key,
                                                               fineUpload.SlotGeneration);
                        }
                        batch.FineUploads.clear();
                        batch.TailUploads.clear();
                    }
                    batch.Submitted = true;
                    if (token.IsValid())
                        batch.CompletionToken = token;
                    else if (noGpuSubmissions)
                        batch.NoGpuWorkSubmitted = true;
                    else
                        batch.WaitPreviousGraphicsFallback = true;
                }
            }
            RetireCompletedInPoolLocked(pool, device, buffersToDestroy, poolsToDestroy);
        };

        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
            stampPool(*pool);
        for (const auto& retired : m_RetiredPools)
            stampPool(*retired);
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnFrameAbortedRG(RenderGraph::RGFrame& frame)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
            CancelUnsubmittedForFrameLocked(*pool, frame, buffersToDestroy);
        for (const auto& retired : m_RetiredPools)
            CancelUnsubmittedForFrameLocked(*retired, frame, buffersToDestroy);
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnFrameStreamRetiredRG(RenderGraph::RGFrame& frame)
{
    frame.WaitForPendingWork();
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        const auto retireStream =
            [device, &frame, &buffersToDestroy, &poolsToDestroy, this](PoolContext& pool)
        {
            CancelUnsubmittedForFrameLocked(pool, frame, buffersToDestroy);
            pool.FeedbackRing.OnFrameStreamRetired(frame);
            std::erase_if(
                pool.PendingBatches,
                [framePtr = &frame, &buffersToDestroy, &poolsToDestroy](PendingFrameBatch& batch)
                {
                    if (batch.Frame != framePtr || !batch.Submitted)
                        return false;
                    // frame.WaitForPendingWork() guarantees every submission on `frame` completed.
                    for (const auto buffer : batch.StagingBuffers)
                        buffersToDestroy.push_back(buffer);
                    for (const auto buffer : batch.RetiredTableBuffers)
                        buffersToDestroy.push_back(buffer);
                    for (const auto& retiredPool : batch.RetiredPools)
                        poolsToDestroy.push_back(retiredPool);
                    return true;
                });
            RetireCompletedInPoolLocked(pool, device, buffersToDestroy, poolsToDestroy);
        };

        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
            retireStream(*pool);
        for (const auto& retired : m_RetiredPools)
            retireStream(*retired);
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    m_Device = device;
    const uint32_t maxLayers =
        device ? device->GetCapabilities().maxTextureArrayLayers : 0u;
    std::vector<PoolContext*> uniquePools;
    CollectUniqueActivePoolsLocked(uniquePools);
    for (PoolContext* pool : uniquePools)
        pool->ForgetAllHandlesOnRebuild(maxLayers);
    for (const auto& retired : m_RetiredPools)
        retired->ForgetAllHandlesOnRebuild(maxLayers);
    m_RetiredPools.clear();
}

VirtualMaterialViewInputs VirtualMaterialRenderFeature::DeclareForView(
    RenderGraph::RGFrame& frame, Rendering::ViewId viewId, RenderServices& services)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    VirtualMaterialViewInputs published{};
    Rendering::IDevice* device = nullptr;
    bool needPublishToServices = false;

    const Rendering::ViewDesc* viewDesc = services.Views().FindViewDesc(viewId);
    const uint64_t descWorldId = viewDesc ? viewDesc->worldId : 0u;

    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        if (!m_Device && frame.Device())
            m_Device = frame.Device();
        device = m_Device ? m_Device : frame.Device();
        if (!device)
            return {};

        auto* found = m_Views.Find(viewId);
        if (!found)
            return {};
        ViewState& viewState = *(*found);
        if (descWorldId != 0u && descWorldId != viewState.WorldId)
            AttachViewToWorldLocked(viewState, descWorldId);

        std::shared_ptr<PoolContext> poolPtr = viewState.PoolState;
        PoolContext& pool = *poolPtr;
        RetireCompletedInPoolLocked(pool, device, buffersToDestroy, poolsToDestroy);
        DrainCompletedFeedbackLocked(pool, device);

        if (pool.DeclaredFrame == &frame && pool.DeclaredFrameIndex == frame.FrameIndex() &&
            pool.DeclaredInputs.IsValid())
        {
            published = pool.DeclaredInputs;
            needPublishToServices = true;
        }
        else if (!pool.Bundles.Empty() && !pool.Residency.PoolPlan().UseConventionalFallback)
        {
            const uint32_t fineLayers = pool.Residency.PoolPlan().PhysicalLayers;
            uint32_t maxTailSlotUsed = 0u;
            for (const auto& [bundleId, record] : pool.Bundles)
            {
                (void)bundleId;
                maxTailSlotUsed = std::max(maxTailSlotUsed, record.TailSlot + 1u);
            }
            const uint32_t neededTailLayers = std::max(pool.ReservedTailLayers, maxTailSlotUsed);
            const uint32_t totalLayers = fineLayers + neededTailLayers;
            if (totalLayers == 0u)
                return {};

            const VirtualMaterialGpuFormat poolFmt =
                pool.Budget.Encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5
                    ? VirtualMaterialGpuFormat::Bc7Bc5
                    : VirtualMaterialGpuFormat::Rgba8;

            if (!pool.Pool.IsInitialized() || pool.AllocatedFineLayers != fineLayers ||
                pool.AllocatedTailLayers < neededTailLayers || pool.Pool.Format() != poolFmt)
            {
                if (pool.Pool.IsInitialized())
                {
                    pool.CollectRetiredPoolHandlesFromPool(pool.PendingRetiredPools);
                    for (auto& [bundleId, record] : pool.Bundles)
                    {
                        (void)bundleId;
                        record.TailUploaded = false;
                        record.TailLayer = PageStreaming::kNoPage;
                    }
                    pool.Residency.OnDeviceRebuild(0u);
                }

                VirtualMaterialGpuPoolDesc desc{};
                desc.PhysicalLayers = totalLayers;
                desc.FramesInFlight = std::max(1u, pool.Budget.FramesInFlight);
                desc.Format = poolFmt;
                if (!pool.Pool.Initialize(*device, desc))
                    return {};

                pool.AllocatedFineLayers = fineLayers;
                pool.AllocatedTailLayers = neededTailLayers;
            }

            uint32_t totalBundleWords = 2u + static_cast<uint32_t>(pool.Bundles.Size()) * 2u;
            for (const auto& [bundleId, record] : pool.Bundles)
            {
                (void)bundleId;
                totalBundleWords += BundleTableWordRequirement(record.Registration.Header);
            }
            const uint32_t requiredWords = std::max(kMinReservedTableWords, totalBundleWords);

            std::vector<Rendering::BufferHandle> retiredTables;
            if (!pool.Pool.ReserveTableRingCapacity(*device, requiredWords, &retiredTables))
                return {};

            const uint32_t frameSlot = static_cast<uint32_t>(frame.FrameIndex());
            const VirtualMaterialGpuTableSlice slice = pool.Pool.TableSliceForSlot(frameSlot, 0u);
            if (!slice.Buffer.IsValid() || slice.ByteSize == 0u)
                return {};

            const uint64_t totalRingBytes =
                static_cast<uint64_t>(pool.Pool.RingSlotCount()) * pool.Pool.RingSlotWords() *
                sizeof(uint32_t);
            const std::string suffix = pool.IsShared
                                           ? ".World" + std::to_string(pool.WorldId)
                                           : ".View" + std::to_string(static_cast<uint32_t>(viewId));
            const std::string colorName = "VirtualMaterial.ColorPool" + suffix;
            const std::string normalName = "VirtualMaterial.NormalPool" + suffix;
            const std::string ormName = "VirtualMaterial.OrmPool" + suffix;
            const std::string tableName = "VirtualMaterial.PageTable" + suffix;

            published.ColorPool = frame.ImportExternalTexture(
                colorName.c_str(), pool.Pool.ColorTexture(),
                Rendering::ResourceState::ShaderResource,
                ColorPoolFormatFor(pool.Budget.Encoding), 1u, totalLayers);
            published.NormalPool = frame.ImportExternalTexture(
                normalName.c_str(), pool.Pool.NormalTexture(),
                Rendering::ResourceState::ShaderResource,
                NormalPoolFormatFor(pool.Budget.Encoding), 1u, totalLayers);
            published.OrmPool = frame.ImportExternalTexture(
                ormName.c_str(), pool.Pool.OrmTexture(),
                Rendering::ResourceState::ShaderResource,
                OrmPoolFormatFor(pool.Budget.Encoding), 1u, totalLayers);
            published.PageTable = frame.ImportExternalBuffer(
                tableName.c_str(), slice.Buffer, totalRingBytes);
            published.PageTableOffset = slice.ByteOffset;
            published.PageTableBytes = slice.ByteSize;
            published.PoolSampler = pool.Pool.LinearClampSampler();

            PendingFrameBatch batch{};
            batch.BatchId = m_NextBatchId++;
            batch.Frame = &frame;
            batch.FrameIndex = frame.FrameIndex();
            batch.RetiredTableBuffers = std::move(retiredTables);
            batch.RetiredPools = std::move(pool.PendingRetiredPools);
            pool.PendingRetiredPools.clear();

            // Gather tail and fine upload jobs, then unlock m_Mutex across JobSystem::ParallelFor
            // file/provider fetches before copying into RGUploadRing.
            std::vector<PageFetchJob> fetchJobs;
            for (const auto& [bundleId, record] : pool.Bundles)
            {
                if (record.TailUploaded)
                    continue;
                const uint32_t tailLayer = pool.AllocatedFineLayers + record.TailSlot;
                if (tailLayer >= totalLayers)
                    continue;
                PageFetchJob job{};
                job.IsTail = true;
                job.BundleId = bundleId;
                job.Key = PageStreaming::VirtualMaterialPageKey{
                    bundleId, pool.Residency.BundleRevision(bundleId),
                    record.Registration.Header.TailStartMip, 0u, 0u};
                job.PhysicalLayer = tailLayer;
                job.Header = record.Registration.Header;
                job.PayloadBytes = record.Registration.PayloadBytes;
                job.PayloadProvider = record.Registration.PayloadProvider;
                fetchJobs.push_back(std::move(job));
            }

            const auto fineReqs = pool.Residency.BeginFrame(frame.FrameIndex());
            for (const auto& req : fineReqs)
            {
                const BundleRecord* record = pool.Bundles.Find(req.Key.BundleId);
                if (!record || req.PhysicalSlot == PageStreaming::kNoPage ||
                    req.PhysicalSlot >= pool.AllocatedFineLayers)
                {
                    pool.Residency.CancelPendingUpload(req.Key, req.SlotGeneration);
                    continue;
                }
                PageFetchJob job{};
                job.IsTail = false;
                job.BundleId = req.Key.BundleId;
                job.Key = req.Key;
                job.SlotGeneration = req.SlotGeneration;
                job.PhysicalLayer = req.PhysicalSlot;
                job.Header = record->Registration.Header;
                job.PayloadBytes = record->Registration.PayloadBytes;
                job.PayloadProvider = record->Registration.PayloadProvider;
                fetchJobs.push_back(std::move(job));
            }

            const uint64_t expectedPageBytes =
                PageStreaming::VirtualMaterialPagePayloadBytes(pool.Budget.Encoding);
            const uint64_t poolGen = pool.Generation;
            const uint64_t frameIndex = frame.FrameIndex();

            if (!fetchJobs.empty())
            {
                lock.unlock();
                JobSystem::WorkStealingThreadPool* jobPool =
                    GameEngine::EngineCore::GetInstance().FindJobSystem();
                JobSystem::ParallelFor(
                    jobPool, fetchJobs.size(),
                    [&fetchJobs](size_t begin, size_t end)
                    {
                        for (size_t index = begin; index < end; ++index)
                        {
                            PageFetchJob& job = fetchJobs[index];
                            job.Succeeded = FetchBundlePagePayload(
                                job.Header, job.PayloadBytes, job.PayloadProvider, job.Key,
                                job.FetchedPayload);
                        }
                    },
                    1u);
                lock.lock();

                std::shared_ptr<PoolContext> relockedPool = FindPoolByGenerationLocked(poolGen);
                if (!relockedPool)
                {
                    for (const auto retiredTable : batch.RetiredTableBuffers)
                        buffersToDestroy.push_back(retiredTable);
                    for (const auto& retiredPool : batch.RetiredPools)
                        poolsToDestroy.push_back(retiredPool);
                    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
                    return {};
                }
            }

            pool.ActiveUploadRingBytes = slice.ByteSize;
            for (const PageFetchJob& job : fetchJobs)
            {
                if (!job.Succeeded || job.FetchedPayload.size() != expectedPageBytes)
                {
                    if (!job.IsTail)
                        pool.Residency.CancelPendingUpload(job.Key, job.SlotGeneration);
                    continue;
                }
                const RenderGraph::RGUploadRing::Alloc pageAlloc =
                    frame.AllocUpload(expectedPageBytes, 256u);
                if (!pageAlloc.Valid())
                {
                    if (!job.IsTail)
                        pool.Residency.CancelPendingUpload(job.Key, job.SlotGeneration);
                    continue;
                }
                std::memcpy(pageAlloc.Ptr, job.FetchedPayload.data(), expectedPageBytes);
                pool.ActiveUploadRingBytes += expectedPageBytes;

                if (job.IsTail)
                {
                    if (BundleRecord* rec = pool.Bundles.Find(job.BundleId))
                        rec->TailLayer = job.PhysicalLayer;
                    batch.TailUploads.push_back(StagedTailUpload{
                        job.BundleId, job.PhysicalLayer, pageAlloc.Buffer, pageAlloc.Offset,
                        expectedPageBytes});
                }
                else
                {
                    batch.FineUploads.push_back(StagedFineUpload{
                        job.Key, job.SlotGeneration, job.PhysicalLayer, pageAlloc.Buffer,
                        pageAlloc.Offset, expectedPageBytes});
                }
            }

            const bool hasTextureUploads =
                !batch.TailUploads.empty() || !batch.FineUploads.empty();
            const RenderGraph::RGUploadRing::Alloc tableUpload =
                frame.AllocUpload(slice.ByteSize, 256u);
            if (!tableUpload.Valid())
            {
                for (const auto& fineUpload : batch.FineUploads)
                    pool.Residency.CancelPendingUpload(fineUpload.Key, fineUpload.SlotGeneration);
                batch.FineUploads.clear();
                batch.TailUploads.clear();
                if (!batch.RetiredTableBuffers.empty() || !batch.RetiredPools.empty())
                    pool.PendingBatches.push_back(std::move(batch));
                return {};
            }

            const uint64_t batchId = batch.BatchId;
            const std::string passName = "VirtualMaterial.Upload" + suffix;

            std::vector<uint32_t> uploadLayers;
            uploadLayers.reserve(batch.TailUploads.size() + batch.FineUploads.size());
            for (const auto& tailUpload : batch.TailUploads)
                uploadLayers.push_back(tailUpload.PhysicalLayer);
            for (const auto& fineUpload : batch.FineUploads)
                uploadLayers.push_back(fineUpload.PhysicalLayer);

            if (hasTextureUploads)
            {
                // Keep upload passes live and exported to ShaderReadOnly even if a warm-up
                // frame has no consumer pass reading the pool arrays yet.
                frame.MarkOutput(published.ColorPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                frame.MarkOutput(published.NormalPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                frame.MarkOutput(published.OrmPool, RenderGraph::RGImageLayout::ShaderReadOnly);
            }

            pool.PendingBatches.push_back(std::move(batch));
            pool.DeclaredFrame = &frame;
            pool.DeclaredFrameIndex = frameIndex;
            pool.DeclaredInputs = published;
            needPublishToServices = true;

            // Release m_Mutex BEFORE frame.AddPass because RGFrame::AddPass invokes the setup
            // callback synchronously on this thread (and must never re-enter m_Mutex).
            lock.unlock();

            const auto pass = frame.AddPass(
                passName.c_str(), Rendering::PassPhase::kEarlySetup,
                [published, hasTextureUploads, uploadLayers = std::move(uploadLayers)](
                    RenderGraph::RGPassBuilder& builder)
                {
                    builder.Write(published.PageTable, RenderGraph::RGBufferWrite::CopyDst);
                    for (const uint32_t layer : uploadLayers)
                    {
                        const RenderGraph::RGRange range{0u, 1u, layer, 1u};
                        builder.Write(published.ColorPool, RenderGraph::RGTextureWrite::CopyDst,
                                      range);
                        builder.Write(published.NormalPool, RenderGraph::RGTextureWrite::CopyDst,
                                      range);
                        builder.Write(published.OrmPool, RenderGraph::RGTextureWrite::CopyDst,
                                      range);
                    }
                    if (hasTextureUploads)
                        builder.PreventCulling();
                },
                [this, poolGen, batchId, frameIndex, published, tableUpload](
                    RenderGraph::RGContext& context)
                {
                    ExecuteUploadBatch(poolGen, batchId, frameIndex, published, tableUpload,
                                       context);
                });

            if (!pass.IsValid())
            {
                lock.lock();
                if (std::shared_ptr<PoolContext> relocked = FindPoolByGenerationLocked(poolGen))
                {
                    if (relocked->DeclaredFrame == &frame &&
                        relocked->DeclaredFrameIndex == frameIndex)
                    {
                        relocked->DeclaredFrame = nullptr;
                        relocked->DeclaredFrameIndex = 0;
                        relocked->DeclaredInputs = {};
                    }
                    std::erase_if(
                        relocked->PendingBatches,
                        [&relocked, batchId, &buffersToDestroy](PendingFrameBatch& pendingBatch)
                        {
                            if (pendingBatch.BatchId != batchId)
                                return false;
                            for (const auto& fineUpload : pendingBatch.FineUploads)
                            {
                                relocked->Residency.CancelPendingUpload(fineUpload.Key,
                                                                        fineUpload.SlotGeneration);
                            }
                            for (const auto stagingBuffer : pendingBatch.StagingBuffers)
                                buffersToDestroy.push_back(stagingBuffer);
                            pendingBatch.FineUploads.clear();
                            pendingBatch.TailUploads.clear();
                            pendingBatch.StagingBuffers.clear();
                            return pendingBatch.RetiredTableBuffers.empty() &&
                                   pendingBatch.RetiredPools.empty();
                        });
                }
                needPublishToServices = false;
                published = {};
            }
        }
    }

    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
    if (needPublishToServices && published.IsValid())
        services.PublishVirtualMaterialInputs(frame, viewId, published);
    return published;
}

void VirtualMaterialRenderFeature::ExecuteUploadBatch(
    uint64_t poolGeneration, uint64_t batchId, uint64_t frameIndex,
    const VirtualMaterialViewInputs& published,
    const RenderGraph::RGUploadRing::Alloc& tableUpload, RenderGraph::RGContext& context)
{
    if (!context.Cmd)
        return;

    std::lock_guard innerLock(m_Mutex);
    std::shared_ptr<PoolContext> poolPtr = FindPoolByGenerationLocked(poolGeneration);
    if (!poolPtr)
        return;
    PoolContext& pool = *poolPtr;

    PendingFrameBatch* targetBatch = nullptr;
    for (auto& batch : pool.PendingBatches)
    {
        if (batch.BatchId == batchId)
        {
            targetBatch = &batch;
            break;
        }
    }
    if (!targetBatch || targetBatch->Committed)
        return;

    for (const auto& tailUpload : targetBatch->TailUploads)
    {
        if (pool.Pool.RecordStagedPageUpload(
                *context.Cmd, tailUpload.PhysicalLayer, tailUpload.UploadBuffer,
                Rendering::ResourceState::CopyDest, false,
                static_cast<size_t>(tailUpload.UploadOffset)))
        {
            if (BundleRecord* record = pool.Bundles.Find(tailUpload.BundleId))
                record->TailUploaded = true;
            pool.Residency.MarkTailResident(tailUpload.BundleId, tailUpload.PhysicalLayer);
            ++pool.TotalPagesUploaded;
        }
    }

    for (const auto& fineUpload : targetBatch->FineUploads)
    {
        if (pool.Pool.RecordStagedPageUpload(
                *context.Cmd, fineUpload.PhysicalLayer, fineUpload.UploadBuffer,
                Rendering::ResourceState::CopyDest, false,
                static_cast<size_t>(fineUpload.UploadOffset)))
        {
            pool.Residency.CompleteUpload(fineUpload.Key, fineUpload.SlotGeneration);
            ++pool.TotalPagesUploaded;
        }
    }

    pool.Residency.EndFramePublish(frameIndex);

    std::vector<uint32_t> words;
    std::vector<PageStreaming::VirtualMaterialPackedBundleRange> packedRanges;
    if (pool.Residency.PageTables().PackFrameTableWordsWithDirectory(words, packedRanges,
                                                                     frameIndex) &&
        !words.empty())
    {
        const uint64_t byteCount = std::min<uint64_t>(
            static_cast<uint64_t>(words.size()) * sizeof(uint32_t), published.PageTableBytes);
        std::memcpy(tableUpload.Ptr, words.data(), byteCount);
        const Rendering::BufferHandle dstBuffer = context.GetBuffer(published.PageTable);
        if (dstBuffer.IsValid())
        {
            context.Cmd->CopyBuffer(tableUpload.Buffer, dstBuffer, byteCount, tableUpload.Offset,
                                    published.PageTableOffset);
        }
        pool.ActiveBundleRanges.Clear();
        for (const auto& range : packedRanges)
        {
            pool.ActiveBundleRanges.InsertOrAssign(
                range.BundleId, VirtualMaterialGpuBundleTableRange{
                                    range.BundleId, range.FirstWord, range.WordCount});
        }
    }
    else
    {
        const Rendering::BufferHandle dstBuffer = context.GetBuffer(published.PageTable);
        const uint32_t zeroHeader[4]{};
        std::memcpy(tableUpload.Ptr, zeroHeader, sizeof(zeroHeader));
        if (dstBuffer.IsValid())
        {
            context.Cmd->CopyBuffer(tableUpload.Buffer, dstBuffer, sizeof(zeroHeader),
                                    tableUpload.Offset, published.PageTableOffset);
        }
    }

    targetBatch->Committed = true;
}

VirtualMaterialDiagnosticsReport VirtualMaterialRenderFeature::ReportDiagnostics() const
{
    std::lock_guard lock(m_Mutex);
    VirtualMaterialDiagnosticsReport report{};
    report.ActiveViewCount = m_Views.Size();
    report.RetiredViewCount = m_RetiredPools.size();
    report.DestroyedBufferCount = m_DestroyedBufferCount;

    std::vector<const PoolContext*> countedPools;
    for (const auto& [viewId, viewPtr] : m_Views)
    {
        const ViewState& view = *viewPtr;
        const PoolContext& pool = *view.PoolState;

        VirtualMaterialViewDiagnostics diag{};
        diag.ViewId = viewId;
        diag.WorldId = view.WorldId != 0u ? view.WorldId : pool.WorldId;
        diag.SharedPool = pool.IsShared;
        diag.PoolInitialized = pool.Pool.IsInitialized();
        diag.UseConventionalFallback = pool.Residency.PoolPlan().UseConventionalFallback;
        diag.PhysicalLayers = pool.Pool.PhysicalLayers();
        diag.FineLayers = pool.AllocatedFineLayers;
        diag.TailLayers = pool.AllocatedTailLayers;
        diag.BundleCount = static_cast<uint32_t>(pool.Bundles.Size());
        diag.ResidentFinePages = pool.Residency.ResidentFinePageCount();
        diag.QuarantinedSlots = pool.Residency.QuarantinedSlotCount();
        diag.PendingLoadCount = pool.Residency.QueuedDemandCount();
        for (const auto& batch : pool.PendingBatches)
        {
            diag.PendingPageUploads += batch.TailUploads.size() + batch.FineUploads.size();
            diag.PendingStagingBuffers += batch.StagingBuffers.size();
            diag.PendingRetiredTableBuffers += batch.RetiredTableBuffers.size();
        }
        diag.TotalPagesUploaded = pool.TotalPagesUploaded;
        diag.TotalFeedbackRequestsProcessed = pool.TotalFeedbackRequestsProcessed;
        diag.ActiveUploadRingBytes = pool.ActiveUploadRingBytes;
        diag.EstimatedPoolVramBytes =
            pool.Pool.IsInitialized()
                ? EstimatePoolVramBytes(pool.Pool.PhysicalLayers(), pool.Budget.Encoding,
                                        pool.Pool.RingSlotCount(), pool.Pool.RingSlotWords())
                : 0u;
        for (const auto& [bundleId, record] : pool.Bundles)
        {
            (void)record;
            diag.ResidentBundleIds.push_back(bundleId);
        }
        std::sort(diag.ResidentBundleIds.begin(), diag.ResidentBundleIds.end());

        if (std::find(countedPools.begin(), countedPools.end(), &pool) == countedPools.end())
        {
            countedPools.push_back(&pool);
            report.TotalPoolVramBytes += diag.EstimatedPoolVramBytes;
        }
        report.Views.push_back(std::move(diag));
    }

    return report;
}

std::optional<uint32_t> VirtualMaterialRenderFeature::FindBundleBaseWord(
    Rendering::ViewId viewId, uint32_t bundleId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found || !(*found)->PoolState)
        return std::nullopt;
    const auto* range = (*found)->PoolState->ActiveBundleRanges.Find(bundleId);
    if (!range)
        return std::nullopt;
    return range->LocalFirstWord;
}

const PageStreaming::VirtualMaterialResidencyManager* VirtualMaterialRenderFeature::ViewResidency(
    Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? &(*found)->PoolState->Residency : nullptr;
}

const VirtualMaterialGpuPool* VirtualMaterialRenderFeature::ViewPool(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? &(*found)->PoolState->Pool : nullptr;
}

bool VirtualMaterialRenderFeature::HasView(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    return m_Views.Find(viewId) != nullptr;
}

size_t VirtualMaterialRenderFeature::ActiveViewCount() const
{
    std::lock_guard lock(m_Mutex);
    return m_Views.Size();
}

size_t VirtualMaterialRenderFeature::RetiredViewCount() const
{
    std::lock_guard lock(m_Mutex);
    return m_RetiredPools.size();
}

size_t VirtualMaterialRenderFeature::PendingUploadBatchCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? (*found)->PoolState->PendingBatches.size() : 0u;
}

size_t VirtualMaterialRenderFeature::PendingPageUploadCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found || !(*found)->PoolState)
        return 0u;
    size_t count = 0u;
    for (const auto& batch : (*found)->PoolState->PendingBatches)
        count += batch.TailUploads.size() + batch.FineUploads.size();
    return count;
}

size_t VirtualMaterialRenderFeature::PendingStagingBufferCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found || !(*found)->PoolState)
        return 0u;
    size_t count = 0u;
    for (const auto& batch : (*found)->PoolState->PendingBatches)
        count += batch.StagingBuffers.size();
    return count;
}

size_t VirtualMaterialRenderFeature::PendingRetiredTableBufferCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found || !(*found)->PoolState)
        return 0u;
    size_t count = 0u;
    for (const auto& batch : (*found)->PoolState->PendingBatches)
        count += batch.RetiredTableBuffers.size();
    return count;
}

uint64_t VirtualMaterialRenderFeature::TotalPagesUploaded(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? (*found)->PoolState->TotalPagesUploaded : 0u;
}

uint64_t VirtualMaterialRenderFeature::TotalFeedbackRequestsProcessed(
    Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState)
               ? (*found)->PoolState->TotalFeedbackRequestsProcessed
               : 0u;
}

uint64_t VirtualMaterialRenderFeature::DestroyedBufferCount() const
{
    std::lock_guard lock(m_Mutex);
    return m_DestroyedBufferCount;
}

} // namespace GameEngine::Engine::Renderer
