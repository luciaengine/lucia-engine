#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"

#include "Core/Engine.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "JobSystem/ParallelAlgorithms.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/GPUInstanceWorldKey.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGReadbackRing.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderMeta.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;

namespace
{

constexpr uint32_t kMinReservedTableWords = 256u;
constexpr uint32_t kFeedbackHeaderUints = 4u;
constexpr uint32_t kMaxFeedbackInstances = 4096u;
constexpr double kMaxFadeFrameStepSeconds = 0.25;

struct FeedbackInstanceGpu
{
    Mathematics::Vector4 CenterAndRadius{};        // xyz = origin-sector-relative center, w = scaled radius
    Mathematics::Vector4 ScreenRectNdc{};          // xy = min NDC, zw = max NDC
    Mathematics::Vector4 LocalAxisXAndInvExtent{}; // xyz = normalized local X axis, w = 1 / (2 * extentX)
    Mathematics::Vector4 LocalAxisYAndInvExtent{}; // xyz = normalized local Y axis, w = 1 / (2 * extentY)
    Mathematics::Vector4 LocalAxisZAndInvExtent{}; // xyz = normalized local Z axis, w = 1 / (2 * extentZ)
    uint32_t BundleInfo[4]{};                      // x = bundleId, y = maxMip, z = topWidth, w = topHeight
    uint32_t FlagsAndPad[4]{};
};
static_assert(sizeof(FeedbackInstanceGpu) == 112u);

struct FeedbackParamsGpu
{
    Mathematics::Matrix4x4 InvViewProjRel{};
    Mathematics::Vector4 CameraPosRelAndProjScale{}; // xyz = cam pos in origin sector, w = projScale
    uint32_t ScreenDimsAndFrame[4]{};
    uint32_t Counts[4]{};
};
static_assert(sizeof(FeedbackParamsGpu) == 112u);

uint32_t NonZeroGuidBundleId(const GUID& guid)
{
    uint8 raw[GUID::kSize]{};
    if (!guid.IsNull())
        guid.WriteBytes(raw);
    return PageStreaming::DeriveVirtualMaterialBundleId(
        guid.IsNull() ? std::span<const uint8>{} : std::span<const uint8>{raw});
}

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
    std::shared_ptr<const std::vector<uint8_t>> SharedPayloadBytes{};
    VirtualMaterialPayloadProviderFn PayloadProvider{};
    std::vector<uint8_t> FetchedPayload{};
    bool Succeeded = false;
};

PageStreaming::VirtualMaterialPoolBudget DefaultViewBudget(
    const Rendering::IDevice* device, PageStreaming::VirtualMaterialEncoding encoding)
{
    PageStreaming::VirtualMaterialPoolBudget budget{};
    budget.Encoding = encoding;
    budget.MaterialTextureBudgetBytes = 256ull * 1024ull * 1024ull;
    budget.ProfileLayerCap =
        encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5 ? 1024u : 128u;
    if (device != nullptr)
    {
        const uint32_t maxLayers = std::max<uint32_t>(
            12u, device->GetCapabilities().maxTextureArrayLayers);
        const uint32_t tailReserve =
            maxLayers <= 64u ? std::max<uint32_t>(4u, maxLayers / 4u) : 64u;
        const uint32_t maxFine = std::max<uint32_t>(8u, maxLayers - tailReserve);
        budget.ProfileLayerCap = std::min(budget.ProfileLayerCap, maxFine);
    }
    budget.MinUsableLayers = 4u;
    budget.FramesInFlight = device ? std::max(1u, device->GetFramesInFlight()) : 3u;
    budget.MaxReadsPerFrame = 32u;
    budget.MaxUploadsPerFrame = 16u;
    budget.MaxTableUpdatesPerFrame = 32u;
    return budget;
}

uint32_t ResolveDefaultReservedTailLayers(const Rendering::IDevice* device)
{
    if (!device)
        return 64u;
    const uint32_t maxLayers = device->GetCapabilities().maxTextureArrayLayers;
    if (maxLayers <= 64u)
        return std::max<uint32_t>(4u, maxLayers / 4u);
    return 64u;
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
    uint32_t ReservedTailLayers = 64u;
    bool BudgetConfigured = false;
    bool HasCustomFormat = false;
    PageStreaming::VirtualMaterialResidencyManager Residency;
    VirtualMaterialGpuPool Pool{};
    uint32_t AllocatedFineLayers = 0;
    uint32_t AllocatedTailLayers = 0;
    VirtualMaterialDebugMode DebugMode = VirtualMaterialDebugMode::None;
    float MipBias = 0.0f;
    float MipFadeDurationSeconds = 0.0f;
    double FadeClockSeconds = 0.0;
    std::chrono::steady_clock::time_point LastFadeTick{};
    bool HasLastFadeTick = false;
    uint64_t LastFadeAdvanceFrame = UINT64_MAX;
    bool ManualFadeClockUsed = false;
    FlatMap<uint32_t, double> LayerArrivalTimes{};
    bool HadActiveFadesLastFrame = false;
    Rendering::BufferHandle FallbackTableBuffer{};
    FlatMap<uint32_t, BundleRecord> Bundles{};
    FlatMap<uint32_t, VirtualMaterialGpuBundleTableRange> ActiveBundleRanges{};
    std::vector<uint64_t> SlotTableVersions{};
    std::vector<RetiredPoolHandles> PendingRetiredPools{};
    std::vector<PendingFrameBatch> PendingBatches{};
    RenderGraph::RGFrame* DeclaredFrame = nullptr;
    uint64_t DeclaredFrameIndex = 0;
    VirtualMaterialViewInputs DeclaredInputs{};
    RenderGraph::RGReadbackRing<FeedbackReadbackPayload> FeedbackRing{};
    uint32_t FeedbackCapacity = 0;
    uint64_t TotalPagesUploaded = 0;
    uint64_t TotalFeedbackRequestsProcessed = 0;
    uint64_t SkippedUnchangedTableUploads = 0;
    uint64_t PoolMigrationCount = 0;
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
        SlotTableVersions.clear();
        DeclaredFrame = nullptr;
        DeclaredFrameIndex = 0;
        DeclaredInputs = {};
        LayerArrivalTimes.Clear();
        HadActiveFadesLastFrame = false;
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

VirtualMaterialRenderFeature::VirtualMaterialRenderFeature()
    : m_JobPool(GameEngine::EngineCore::GetInstance().FindJobSystem())
{
}

VirtualMaterialRenderFeature::~VirtualMaterialRenderFeature()
{
    WaitForPendingFetches();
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
        ResetFeedbackPipeline(device);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::Initialize(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    ResetFeedbackPipeline(m_Device);
    m_Device = device;
    if (!m_JobSystemExplicitlySet && m_JobPool == nullptr)
        m_JobPool = GameEngine::EngineCore::GetInstance().FindJobSystem();
}

void VirtualMaterialRenderFeature::SetJobSystem(JobSystem::WorkStealingThreadPool* pool)
{
    WaitForPendingFetches();
    std::lock_guard lock(m_Mutex);
    m_JobSystemExplicitlySet = true;
    m_JobPool = pool;
}

JobSystem::WorkStealingThreadPool* VirtualMaterialRenderFeature::JobSystem() const
{
    std::lock_guard lock(m_Mutex);
    return m_JobPool;
}

void VirtualMaterialRenderFeature::SetAsyncPageFetchEnabled(bool enabled)
{
    std::lock_guard lock(m_Mutex);
    m_AsyncPageFetchEnabled = enabled;
}

bool VirtualMaterialRenderFeature::IsAsyncPageFetchEnabled() const
{
    std::lock_guard lock(m_Mutex);
    return m_AsyncPageFetchEnabled;
}

void VirtualMaterialRenderFeature::WaitForPendingFetches()
{
    JobSystem::WorkStealingThreadPool* pool = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        pool = m_JobPool;
    }
    if (pool)
        pool->Wait(m_FetchCounter);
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
        m_HasDefaultBudget
            ? m_DefaultBudget
            : DefaultViewBudget(m_Device, PageStreaming::VirtualMaterialEncoding::Rgba8);
    auto poolState = std::make_shared<PoolContext>(m_NextPoolGeneration++, budget, 0u, false);
    poolState->BudgetConfigured = m_HasDefaultBudget;
    poolState->DebugMode = m_DefaultDebugMode;
    poolState->MipBias = m_DefaultMipBias;
    poolState->MipFadeDurationSeconds = m_DefaultMipFadeDurationSeconds;
    auto created = std::make_unique<ViewState>(viewId, 0u, std::move(poolState));
    ViewState* createdView = created.get();
    m_Views.InsertOrAssign(viewId, std::move(created));
    return createdView;
}

void VirtualMaterialRenderFeature::AttachViewToWorldLocked(ViewState& viewState, uint64_t worldId)
{
    viewState.WorldId = worldId;
    if (worldId != 0u && m_DefaultWorldPoolSharing && !m_SharedWorldIds.Find(worldId))
        m_SharedWorldIds.InsertOrAssign(worldId, true);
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
            m_HasDefaultBudget
                ? m_DefaultBudget
                : DefaultViewBudget(m_Device, PageStreaming::VirtualMaterialEncoding::Rgba8);
        sharedPool = std::make_shared<PoolContext>(m_NextPoolGeneration++, budget, worldId, true);
        sharedPool->BudgetConfigured = m_HasDefaultBudget;
        sharedPool->DebugMode = m_DefaultDebugMode;
        sharedPool->MipBias = m_DefaultMipBias;
        sharedPool->MipFadeDurationSeconds = m_DefaultMipFadeDurationSeconds;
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
                    view->PoolState->DebugMode = m_DefaultDebugMode;
                    view->PoolState->MipBias = m_DefaultMipBias;
                    view->PoolState->MipFadeDurationSeconds = m_DefaultMipFadeDurationSeconds;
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

void VirtualMaterialRenderFeature::SetAssetRoot(const std::filesystem::path& assetRoot)
{
    std::lock_guard lock(m_Mutex);
    m_AssetRoot = assetRoot;
}

void VirtualMaterialRenderFeature::SetDebugMode(Rendering::ViewId viewId,
                                                VirtualMaterialDebugMode mode)
{
    std::lock_guard lock(m_Mutex);
    ViewState* view = EnsureViewLocked(viewId);
    if (view && view->PoolState)
    {
        if (view->PoolState->DebugMode != mode)
            view->PoolState->SlotTableVersions.assign(view->PoolState->SlotTableVersions.size(), 0u);
        view->PoolState->DebugMode = mode;
        view->PoolState->DeclaredFrame = nullptr;
    }
}

VirtualMaterialDebugMode VirtualMaterialRenderFeature::GetDebugMode(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? (*found)->PoolState->DebugMode : m_DefaultDebugMode;
}

void VirtualMaterialRenderFeature::SetDefaultDebugMode(VirtualMaterialDebugMode mode)
{
    std::lock_guard lock(m_Mutex);
    m_DefaultDebugMode = mode;
}

VirtualMaterialDebugMode VirtualMaterialRenderFeature::DefaultDebugMode() const
{
    std::lock_guard lock(m_Mutex);
    return m_DefaultDebugMode;
}

void VirtualMaterialRenderFeature::SetMipBias(Rendering::ViewId viewId, float mipBias)
{
    std::lock_guard lock(m_Mutex);
    ViewState* view = EnsureViewLocked(viewId);
    if (view && view->PoolState)
    {
        if (view->PoolState->MipBias != mipBias)
            view->PoolState->SlotTableVersions.assign(view->PoolState->SlotTableVersions.size(), 0u);
        view->PoolState->MipBias = mipBias;
        view->PoolState->DeclaredFrame = nullptr;
    }
}

float VirtualMaterialRenderFeature::GetMipBias(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? (*found)->PoolState->MipBias : m_DefaultMipBias;
}

void VirtualMaterialRenderFeature::SetDefaultMipBias(float mipBias)
{
    std::lock_guard lock(m_Mutex);
    m_DefaultMipBias = mipBias;
}

float VirtualMaterialRenderFeature::DefaultMipBias() const
{
    std::lock_guard lock(m_Mutex);
    return m_DefaultMipBias;
}

void VirtualMaterialRenderFeature::SetMipFadeDurationSeconds(Rendering::ViewId viewId,
                                                             float durationSeconds)
{
    const float clamped = Math::Clamp01(durationSeconds);
    std::lock_guard lock(m_Mutex);
    ViewState* view = EnsureViewLocked(viewId);
    if (view && view->PoolState)
    {
        view->PoolState->MipFadeDurationSeconds = clamped;
        if (clamped <= 1.0e-4f && !view->PoolState->LayerArrivalTimes.Empty())
        {
            view->PoolState->LayerArrivalTimes.Clear();
            view->PoolState->HadActiveFadesLastFrame = true;
        }
        view->PoolState->SlotTableVersions.assign(view->PoolState->SlotTableVersions.size(), 0u);
        view->PoolState->DeclaredFrame = nullptr;
    }
}

float VirtualMaterialRenderFeature::GetMipFadeDurationSeconds(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return (found && (*found)->PoolState) ? (*found)->PoolState->MipFadeDurationSeconds
                                          : m_DefaultMipFadeDurationSeconds;
}

void VirtualMaterialRenderFeature::SetDefaultMipFadeDurationSeconds(float durationSeconds)
{
    std::lock_guard lock(m_Mutex);
    m_DefaultMipFadeDurationSeconds = Math::Clamp01(durationSeconds);
}

float VirtualMaterialRenderFeature::DefaultMipFadeDurationSeconds() const
{
    std::lock_guard lock(m_Mutex);
    return m_DefaultMipFadeDurationSeconds;
}

void VirtualMaterialRenderFeature::AdvanceFadeClockForTesting(Rendering::ViewId viewId,
                                                              double deltaSeconds)
{
    std::lock_guard lock(m_Mutex);
    ViewState* view = EnsureViewLocked(viewId);
    if (view && view->PoolState)
    {
        view->PoolState->ManualFadeClockUsed = true;
        view->PoolState->FadeClockSeconds += std::max(0.0, deltaSeconds);
        view->PoolState->DeclaredFrame = nullptr;
    }
}

void VirtualMaterialRenderFeature::ApplyProjectConfiguration(
    const PageStreaming::VirtualMaterialPoolBudget& defaultBudget, bool shareWorldPoolByDefault,
    VirtualMaterialDebugMode debugMode, float mipBias, const std::filesystem::path& assetRoot,
    float mipFadeDurationSeconds)
{
    const float clampedFade = Math::Clamp01(mipFadeDurationSeconds);
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;

    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        if (!m_JobSystemExplicitlySet && m_JobPool == nullptr)
            m_JobPool = GameEngine::EngineCore::GetInstance().FindJobSystem();
        m_DefaultBudget = defaultBudget;
        m_HasDefaultBudget = true;
        m_DefaultWorldPoolSharing = shareWorldPoolByDefault;
        m_DefaultDebugMode = debugMode;
        m_DefaultMipBias = mipBias;
        m_DefaultMipFadeDurationSeconds = clampedFade;
        if (!assetRoot.empty())
            m_AssetRoot = assetRoot;

        std::vector<uint64_t> worldIds;
        for (const auto& [viewId, viewPtr] : m_Views)
        {
            (void)viewId;
            if (viewPtr && viewPtr->WorldId != 0u &&
                std::find(worldIds.begin(), worldIds.end(), viewPtr->WorldId) == worldIds.end())
            {
                worldIds.push_back(viewPtr->WorldId);
            }
        }

        if (shareWorldPoolByDefault)
        {
            for (const uint64_t worldId : worldIds)
                m_SharedWorldIds.InsertOrAssign(worldId, true);
            for (const auto& [viewId, viewPtr] : m_Views)
            {
                (void)viewId;
                if (viewPtr && viewPtr->WorldId != 0u)
                    AttachViewToWorldLocked(*viewPtr, viewPtr->WorldId);
            }
        }
        else
        {
            m_SharedWorldIds.Clear();
            m_SharedWorldPools.Clear();
            for (const auto& [viewId, viewPtr] : m_Views)
            {
                (void)viewId;
                if (viewPtr && viewPtr->PoolState && viewPtr->PoolState->IsShared)
                {
                    auto detached = std::make_shared<PoolContext>(
                        m_NextPoolGeneration++, defaultBudget, viewPtr->WorldId, false);
                    detached->BudgetConfigured = true;
                    viewPtr->PoolState = std::move(detached);
                }
            }
        }

        std::vector<PoolContext*> uniquePools;
        CollectUniqueActivePoolsLocked(uniquePools);
        for (PoolContext* pool : uniquePools)
        {
            const bool budgetChanged =
                pool->Budget.Encoding != defaultBudget.Encoding ||
                pool->Budget.MaterialTextureBudgetBytes != defaultBudget.MaterialTextureBudgetBytes;
            if (budgetChanged)
            {
                pool->Budget = defaultBudget;
                pool->HasCustomFormat = true;
                pool->BudgetConfigured = true;
                const uint32_t oldLayers = pool->Residency.PoolPlan().PhysicalLayers;
                pool->Residency = PageStreaming::VirtualMaterialResidencyManager(defaultBudget);
                for (const auto& [bundleId, record] : pool->Bundles)
                {
                    (void)bundleId;
                    pool->Residency.AdmitBundle(record.Registration.Header,
                                                record.Registration.ConventionalDuplicateBytes);
                }
                if (pool->Residency.PoolPlan().PhysicalLayers != oldLayers)
                {
                    for (auto& [bundleId, record] : pool->Bundles)
                    {
                        (void)bundleId;
                        record.TailUploaded = false;
                        record.TailLayer = PageStreaming::kNoPage;
                    }
                }
            }
            pool->DebugMode = debugMode;
            pool->MipBias = mipBias;
            pool->MipFadeDurationSeconds = clampedFade;
            if (clampedFade <= 1.0e-4f)
                pool->LayerArrivalTimes.Clear();
            pool->SlotTableVersions.assign(pool->SlotTableVersions.size(), 0u);
            pool->DeclaredFrame = nullptr;
        }
        CollectRetiredPoolsLocked(buffersToDestroy, poolsToDestroy);
    }

    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

const PageStreaming::VirtualMaterialPoolBudget& VirtualMaterialRenderFeature::DefaultBudget() const
{
    std::lock_guard lock(m_Mutex);
    return m_DefaultBudget;
}

bool VirtualMaterialRenderFeature::DefaultWorldPoolSharing() const
{
    std::lock_guard lock(m_Mutex);
    return m_DefaultWorldPoolSharing;
}

VirtualMaterialViewInputs VirtualMaterialRenderFeature::FindPublishedInputs(
    const RenderGraph::RGFrame& frame, uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    VirtualMaterialViewInputs fallback{};
    for (const auto& [viewId, viewPtr] : m_Views)
    {
        (void)viewId;
        if (!viewPtr || !viewPtr->PoolState)
            continue;
        const PoolContext& pool = *viewPtr->PoolState;
        if (pool.DeclaredFrame != &frame || pool.DeclaredFrameIndex != frame.FrameIndex() ||
            !pool.DeclaredInputs.IsValid() || pool.Bundles.Empty())
        {
            continue;
        }
        const uint64_t resolvedWorld =
            viewPtr->WorldId != 0u ? viewPtr->WorldId : pool.WorldId;
        if (worldId != 0u && resolvedWorld == worldId)
            return pool.DeclaredInputs;
        if (!fallback.IsValid())
            fallback = pool.DeclaredInputs;
    }
    return fallback;
}

bool VirtualMaterialRenderFeature::HasAdmittedBundles(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return found && (*found)->PoolState && !(*found)->PoolState->Bundles.Empty();
}

uint32_t VirtualMaterialRenderFeature::AdmitAuthoredMaterialsForView(Rendering::ViewId viewId,
                                                                     RenderServices& services)
{
    const Rendering::GPUScene* scene = services.GetGPUScene();
    if (!scene)
        return 0u;

    const auto& instances = scene->GetInstances();
    if (instances.empty())
        return 0u;

    const Rendering::ViewDesc* viewDesc = services.Views().FindViewDesc(viewId);
    const uint32_t viewLayerMask = viewDesc ? viewDesc->renderLayerMask.Bits : 0xFFFFFFFFu;
    const uint64_t descWorldId = viewDesc ? viewDesc->worldId : 0u;

    struct PendingMaterialAdmission
    {
        GUID MaterialGuid{};
        std::filesystem::path BundlePath{};
        uint32_t PreferredBundleId = 0u;
    };

    std::filesystem::path assetRootCopy;
    uint32_t viewWorldKey = 0u;
    std::vector<PendingMaterialAdmission> candidates;
    {
        std::lock_guard lock(m_Mutex);
        ViewState* view = EnsureViewLocked(viewId);
        if (!view || !view->PoolState)
            return 0u;
        if (descWorldId != 0u && descWorldId != view->WorldId)
            AttachViewToWorldLocked(*view, descWorldId);
        PoolContext& pool = *view->PoolState;
        assetRootCopy = m_AssetRoot;
        viewWorldKey = view->WorldId != 0u ? Rendering::PackWorldKey16(view->WorldId) : 0u;

        std::vector<GUID> seenGuids;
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
            const Material* mat = services.Materials().FindMaterialByGpuIndex(instance.materialIndex);
            if (!mat || mat->GetVirtualMaterialBundlePath().empty())
                continue;

            const uint32_t currentId = mat->GetVirtualMaterialBundleId();
            if (currentId != 0u && pool.Bundles.Find(currentId))
                continue;
            const GUID guid = mat->GetGuid();
            if (std::find(seenGuids.begin(), seenGuids.end(), guid) != seenGuids.end())
                continue;
            seenGuids.push_back(guid);

            std::filesystem::path resolvedPath(mat->GetVirtualMaterialBundlePath());
            if (resolvedPath.is_relative() && !assetRootCopy.empty())
                resolvedPath = assetRootCopy / resolvedPath;
            candidates.push_back(PendingMaterialAdmission{guid, std::move(resolvedPath), currentId});
        }
    }

    uint32_t admittedCount = 0u;
    for (const PendingMaterialAdmission& item : candidates)
    {
        PageStreaming::VirtualMaterialBundleHeader header{};
        std::string err;
        if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(item.BundlePath, header, err))
        {
            LOG_WARNING("VirtualMaterial: failed reading authored bundle '{}': {}",
                        item.BundlePath.string(), err);
            continue;
        }
        const uint32_t effectiveBundleId =
            item.PreferredBundleId != 0u
                ? item.PreferredBundleId
                : (header.BundleId != 0u ? header.BundleId : NonZeroGuidBundleId(item.MaterialGuid));
        header.BundleId = effectiveBundleId;

        VirtualMaterialBundleRegistration reg{};
        reg.Header = header;
        reg.SourceFilePath = item.BundlePath;
        reg.PayloadProvider = [filePath = item.BundlePath, cachedHeader = header](
                                  const PageStreaming::VirtualMaterialPageKey& key,
                                  std::vector<uint8_t>& outPayload) -> bool
        {
            std::string readError;
            return PageStreaming::ReadVirtualMaterialPagePayloadFromFile(
                filePath, cachedHeader, key.MipLevel, key.PageX, key.PageY, outPayload, readError);
        };

        if (!AdmitBundle(viewId, reg))
            continue;

        if (Material* mutableMat = services.Materials().Registry().Find(item.MaterialGuid))
            mutableMat->SetVirtualMaterialBundleId(effectiveBundleId);
        ++admittedCount;
    }
    return admittedCount;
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
    pool.SlotTableVersions.clear();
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
        record.TailFetchInFlight = false;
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
        pool.ReservedTailLayers = ResolveDefaultReservedTailLayers(m_Device);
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
    if (!record.Registration.SharedPayloadBytes && !record.Registration.PayloadBytes.empty())
    {
        record.Registration.SharedPayloadBytes =
            std::make_shared<std::vector<uint8_t>>(std::move(record.Registration.PayloadBytes));
        record.Registration.PayloadBytes.clear();
        record.Registration.PayloadBytes.shrink_to_fit();
    }
    record.TailSlot = nextTailSlot;
    record.TailLayer = PageStreaming::kNoPage;
    record.TailUploaded = false;
    record.TailFetchInFlight = false;
    pool.Bundles.InsertOrAssign(bundle.Header.BundleId, std::move(record));

    if (pool.Residency.PoolPlan().PhysicalLayers != oldPlanLayers)
    {
        for (auto& [id, rec] : pool.Bundles)
        {
            (void)id;
            rec.TailUploaded = false;
            rec.TailFetchInFlight = false;
            rec.TailLayer = PageStreaming::kNoPage;
        }
    }
    pool.SlotTableVersions.assign(pool.SlotTableVersions.size(), 0u);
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
    reg.SourceFilePath = filePath;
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

uint32_t VirtualMaterialRenderFeature::ReloadBundleFromFile(const std::filesystem::path& filePath)
{
    if (filePath.empty())
        return 0u;

    PageStreaming::VirtualMaterialBundleHeader diskHeader{};
    std::string error;
    if (!PageStreaming::ReadVirtualMaterialBundleHeaderFromFile(filePath, diskHeader, error))
    {
        LOG_WARNING("VirtualMaterial: failed to read reloaded bundle header '{}': {}",
                    filePath.string(), error);
        return 0u;
    }

    auto normalizePath = [](const std::filesystem::path& p) -> std::filesystem::path
    {
        std::error_code ec;
        const std::filesystem::path canon = std::filesystem::weakly_canonical(p, ec);
        return ec ? p.lexically_normal() : canon;
    };
    const std::filesystem::path normalizedTarget = normalizePath(filePath);

    std::lock_guard lock(m_Mutex);
    std::vector<PoolContext*> uniquePools;
    CollectUniqueActivePoolsLocked(uniquePools);
    uint32_t reloadedPools = 0u;

    for (PoolContext* pool : uniquePools)
    {
        if (!pool)
            continue;

        bool touchedPool = false;
        std::vector<uint32_t> matchingBundleIds;
        for (const auto& [bundleId, record] : pool->Bundles)
        {
            const bool pathMatch =
                !record.Registration.SourceFilePath.empty() &&
                normalizePath(record.Registration.SourceFilePath) == normalizedTarget;
            const bool idMatch =
                record.Registration.SourceFilePath.empty() &&
                diskHeader.BundleId != 0u && bundleId == diskHeader.BundleId;
            if (pathMatch || idMatch)
                matchingBundleIds.push_back(bundleId);
        }

        for (const uint32_t bundleId : matchingBundleIds)
        {
            BundleRecord* record = pool->Bundles.Find(bundleId);
            if (!record)
                continue;
            PageStreaming::VirtualMaterialBundleHeader reloadedHeader = diskHeader;
            reloadedHeader.BundleId = bundleId;
            pool->Residency.ReloadBundle(bundleId, reloadedHeader);
            record->Registration.Header = reloadedHeader;
            record->Registration.SourceFilePath = normalizedTarget;
            record->Registration.PayloadBytes.clear();
            record->Registration.PayloadBytes.shrink_to_fit();
            record->Registration.SharedPayloadBytes.reset();
            record->Registration.PayloadProvider =
                [filePathCopy = normalizedTarget, cachedHeader = reloadedHeader](
                    const PageStreaming::VirtualMaterialPageKey& key,
                    std::vector<uint8_t>& outPayload) -> bool
            {
                std::string readError;
                return PageStreaming::ReadVirtualMaterialPagePayloadFromFile(
                    filePathCopy, cachedHeader, key.MipLevel, key.PageX, key.PageY, outPayload,
                    readError);
            };
            record->TailUploaded = false;
            record->TailFetchInFlight = false;
            record->TailLayer = PageStreaming::kNoPage;
            pool->ActiveBundleRanges.Erase(bundleId);
            touchedPool = true;
        }

        if (touchedPool)
        {
            pool->SlotTableVersions.assign(pool->SlotTableVersions.size(), 0u);
            pool->DeclaredFrame = nullptr;
            pool->DeclaredInputs = {};
            ++reloadedPools;
        }
    }

    return reloadedPools;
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
    pool.SlotTableVersions.assign(pool.SlotTableVersions.size(), 0u);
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
                                                         RenderServices& services)
{
    AdmitAuthoredMaterialsForView(viewId, services);
    SubmitWorldDrawDemandImpl(viewId, services, &services);
}

void VirtualMaterialRenderFeature::SubmitWorldDrawDemand(Rendering::ViewId viewId,
                                                         const RenderServices& services)
{
    SubmitWorldDrawDemandImpl(viewId, services, nullptr);
}

void VirtualMaterialRenderFeature::SubmitWorldDrawDemandImpl(Rendering::ViewId viewId,
                                                             const RenderServices& services,
                                                             RenderServices* /*mutableServices*/)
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
    const float viewportHeight = static_cast<float>(
        std::max<uint32_t>(360u, services.Views().GetViewWorldViewportHeight(viewId)));
    const float focalPx = projScale * 0.5f * viewportHeight;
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
        const auto colLen3 = [](const glm::vec4& c) -> float
        {
            return std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
        };
        const float axisScale = std::max({colLen3(instance.transform[0]),
                                          colLen3(instance.transform[1]),
                                          colLen3(instance.transform[2]), 1.0e-3f});
        const float radius = std::max(0.05f, instance.boundingRadius * axisScale);
        const float surfaceDistance = std::max(0.01f, centerDistance - radius);
        const float screenDiameterPx = (2.0f * radius * focalPx) / surfaceDistance;
        const float coverage = Math::Clamp01(screenDiameterPx / viewportHeight);

        const uint8_t maxMip =
            static_cast<uint8_t>(std::max<size_t>(1u, record->Registration.Header.Mips.size()) - 1u);
        const uint32_t topDim = std::max(record->Registration.Header.BaseWidth,
                                         record->Registration.Header.BaseHeight);
        const float texelRatio =
            static_cast<float>(std::max(1u, topDim)) / std::max(screenDiameterPx, 1.0f);
        const float mipEstimate =
            std::max(0.0f, std::log2(std::max(1.0f, texelRatio)));
        const uint8_t desiredMip = static_cast<uint8_t>(
            std::min<uint32_t>(maxMip, static_cast<uint32_t>(std::floor(mipEstimate))));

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

    return VirtualMaterialFeedbackWriteInfo{feedbackRg, capacity, ringByteSize};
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

void VirtualMaterialRenderFeature::ResetFeedbackPipeline(Rendering::IDevice* device)
{
    if (device && m_FeedbackDepthSampler.IsValid())
        device->DestroySampler(m_FeedbackDepthSampler);
    m_FeedbackDepthSampler = {};
    m_FeedbackPipeline = {};
    m_FeedbackSet0Layout = {};
    m_FeedbackMeta.reset();
    m_FeedbackLoadAttempted = false;
}

bool VirtualMaterialRenderFeature::EnsureFeedbackPipelineLocked(Rendering::IDevice* device)
{
    if (!device)
        return false;
    if (m_FeedbackPipeline.IsValid() && m_FeedbackMeta && m_FeedbackDepthSampler.IsValid())
        return true;
    if (m_FeedbackLoadAttempted)
        return false;
    m_FeedbackLoadAttempted = true;

    Rendering::ShaderPackage pkg{};
    std::string err;
    if (!Rendering::LoadShaderPkg("Shaders/virtual_material_feedback.shaderpkg",
                                  device->PreferredShaderSource(), pkg, &err))
    {
        LOG_WARNING("VirtualMaterial: failed to load Shaders/virtual_material_feedback.shaderpkg: {}",
                    err);
        return false;
    }
    const auto itCs = pkg.stageBytes.find("cs");
    if (itCs == pkg.stageBytes.end() || itCs->second.empty())
    {
        LOG_WARNING("VirtualMaterial: virtual_material_feedback.shaderpkg missing cs stage");
        return false;
    }

    m_FeedbackMeta = std::make_unique<Rendering::ShaderMeta>(std::move(pkg.meta));
    Rendering::ComputePipelineDesc cd{};
    cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(itCs->second);
    cd.DebugName = "VirtualMaterial.Feedback";
    m_FeedbackSet0Layout = Rendering::DescriptorSetLayoutDesc{};
    const auto patch = [&set0Layout = m_FeedbackSet0Layout](
                           uint32_t setIdx, Rendering::DescriptorSetLayoutDesc& dsl)
    {
        if (setIdx == 0u)
            set0Layout = dsl;
    };
    if (!Rendering::MaterialHelper::ApplyShaderMetaToComputeDesc(
            *device, *m_FeedbackMeta, cd, Rendering::MaterialBuilder::MergeMode::Auto, {true, 128},
            patch, &err))
    {
        LOG_WARNING("VirtualMaterial: feedback shader reflection failed: {}", err);
        m_FeedbackMeta.reset();
        return false;
    }

    m_FeedbackPipeline = device->InternComputePipeline(std::move(cd));
    if (!m_FeedbackDepthSampler.IsValid())
    {
        m_FeedbackDepthSampler =
            device->CreateSampler(Rendering::SamplerDesc::PointClamp("VirtualMaterial.FeedbackDepth"));
    }
    return m_FeedbackPipeline.IsValid() && m_FeedbackMeta && m_FeedbackDepthSampler.IsValid();
}

void VirtualMaterialRenderFeature::RequestFeedbackPipelineAhead(Rendering::IDevice* device)
{
    if (!device)
        return;
    Rendering::ComputePipelineId pipelineId{};
    {
        std::lock_guard lock(m_Mutex);
        if (!EnsureFeedbackPipelineLocked(device))
            return;
        pipelineId = m_FeedbackPipeline;
    }
    if (pipelineId.IsValid())
        device->RequestComputePipeline(pipelineId);
}

bool VirtualMaterialRenderFeature::RecordTileFeedbackPass(
    RenderGraph::RGFrame& frame, Rendering::ViewId viewId, const RenderServices& services,
    RenderGraph::RGTexture depthTexture, uint32_t tileSize, uint32_t maxEntries)
{
    if (!depthTexture.IsValid() || maxEntries == 0u)
        return false;

    const Rendering::GPUScene* scene = services.GetGPUScene();
    if (!scene || scene->GetInstances().empty())
        return false;

    const Rendering::ViewDesc* viewDesc = services.Views().FindViewDesc(viewId);
    const Rendering::CameraData camera = services.Views().ResolveCameraData(viewId);
    const uint32_t viewLayerMask = viewDesc ? viewDesc->renderLayerMask.Bits : 0xFFFFFFFFu;
    const uint64_t descWorldId = viewDesc ? viewDesc->worldId : 0u;

    const bool hasViewProjRel =
        std::abs(camera.viewProjRel[3][3]) > 1.0e-6f ||
        std::abs(camera.viewProjRel[2][3]) > 1.0e-6f;
    const bool hasViewProj =
        std::abs(camera.viewProj[3][3]) > 1.0e-6f || std::abs(camera.viewProj[2][3]) > 1.0e-6f;
    const Mathematics::Matrix4x4 activeViewProj =
        hasViewProjRel ? camera.viewProjRel
                       : (hasViewProj ? camera.viewProj : (camera.proj * camera.view));
    const Mathematics::Matrix4x4 invViewProjRel = Mathematics::Inverse(activeViewProj);
    const Mathematics::Matrix4x4& activeView =
        hasViewProjRel ? camera.viewRel : camera.view;
    const Mathematics::Matrix4x4 viewToPos = Mathematics::Inverse(activeView);
    const Mathematics::Vector3 cameraPosInSector(viewToPos[3][0], viewToPos[3][1], viewToPos[3][2]);

    Mathematics::Vector3Int originSector{camera.renderOriginSector[0], camera.renderOriginSector[1],
                                       camera.renderOriginSector[2]};
    if (camera.renderOriginSector[3] == 0)
    {
        Mathematics::Vector3 unusedLocal{};
        camera.Eye.ToSector(originSector, unusedLocal);
    }

    VirtualMaterialViewInputs vmInputs{};
    std::vector<FeedbackInstanceGpu> activeInstances;
    Rendering::IDevice* device = nullptr;
    Rendering::ComputePipelineId pipelineId{};
    const Rendering::ShaderMeta* metaPtr = nullptr;
    Rendering::DescriptorSetLayoutDesc set0Layout{};
    Rendering::SamplerHandle depthSampler{};

    {
        std::lock_guard lock(m_Mutex);
        if (!m_Device && frame.Device())
            m_Device = frame.Device();
        device = m_Device ? m_Device : frame.Device();
        if (!device)
            return false;

        auto* found = m_Views.Find(viewId);
        if (!found || !(*found)->PoolState)
            return false;
        ViewState& viewState = *(*found);
        if (descWorldId != 0u && descWorldId != viewState.WorldId)
            AttachViewToWorldLocked(viewState, descWorldId);
        PoolContext& pool = *viewState.PoolState;
        if (pool.Bundles.Empty() || !pool.DeclaredInputs.IsValid() ||
            pool.DeclaredFrame != &frame || pool.DeclaredFrameIndex != frame.FrameIndex())
        {
            return false;
        }
        if (!EnsureFeedbackPipelineLocked(device))
            return false;

        vmInputs = pool.DeclaredInputs;
        pipelineId = m_FeedbackPipeline;
        metaPtr = m_FeedbackMeta.get();
        set0Layout = m_FeedbackSet0Layout;
        depthSampler = m_FeedbackDepthSampler;

        struct PrioritizedFeedbackCandidate
        {
            FeedbackInstanceGpu Gpu{};
            float ScreenCoverage = 0.0f;
        };
        std::vector<PrioritizedFeedbackCandidate> candidates;
        const uint32_t viewWorldKey =
            viewState.WorldId != 0u ? Rendering::PackWorldKey16(viewState.WorldId) : 0u;
        const auto& sceneInstances = scene->GetInstances();
        candidates.reserve(std::min<size_t>(kMaxFeedbackInstances, sceneInstances.size()));
        for (const Rendering::GPUInstance& instance : sceneInstances)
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
            const Material* mat =
                services.Materials().FindMaterialByGpuIndex(instance.materialIndex);
            if (!mat)
                continue;
            const uint32_t bundleId = mat->GetVirtualMaterialBundleId();
            if (bundleId == 0u)
                continue;
            const BundleRecord* record = pool.Bundles.Find(bundleId);
            if (!record || record->Registration.Header.Mips.empty())
                continue;

            const Mathematics::Vector3 centerInOriginSector = Rendering::SectorLocalPointRelativeTo(
                instance.boundingCenter, instance.sectorPacked[0], instance.sectorPacked[1],
                originSector);

            const auto colLen3 = [](const glm::vec4& c) -> float
            {
                return std::sqrt(c.x * c.x + c.y * c.y + c.z * c.z);
            };
            const float lenX = colLen3(instance.transform[0]);
            const float lenY = colLen3(instance.transform[1]);
            const float lenZ = colLen3(instance.transform[2]);
            Mathematics::Vector3 axisX(1.0f, 0.0f, 0.0f);
            Mathematics::Vector3 axisY(0.0f, 1.0f, 0.0f);
            Mathematics::Vector3 axisZ(0.0f, 0.0f, 1.0f);
            float scaleX = 1.0f;
            float scaleY = 1.0f;
            float scaleZ = 1.0f;
            if (lenX > 1.0e-5f && lenY > 1.0e-5f && lenZ > 1.0e-5f)
            {
                scaleX = lenX;
                scaleY = lenY;
                scaleZ = lenZ;
                axisX = Mathematics::Vector3(instance.transform[0].x / lenX,
                                             instance.transform[0].y / lenX,
                                             instance.transform[0].z / lenX);
                axisY = Mathematics::Vector3(instance.transform[1].x / lenY,
                                             instance.transform[1].y / lenY,
                                             instance.transform[1].z / lenY);
                axisZ = Mathematics::Vector3(instance.transform[2].x / lenZ,
                                             instance.transform[2].y / lenZ,
                                             instance.transform[2].z / lenZ);
            }

            const float extentX = std::max(0.05f, instance.boundingRadius * scaleX);
            const float extentY = std::max(0.05f, instance.boundingRadius * scaleY);
            const float extentZ = std::max(0.05f, instance.boundingRadius * scaleZ);
            const float worldRadius = std::max({extentX, extentY, extentZ});
            const float camDist = (centerInOriginSector - cameraPosInSector).Length();

            float minNdcX = -1.0f;
            float minNdcY = -1.0f;
            float maxNdcX = 1.0f;
            float maxNdcY = 1.0f;
            if (camDist > worldRadius * 1.15f)
            {
                minNdcX = 1.0e30f;
                minNdcY = 1.0e30f;
                maxNdcX = -1.0e30f;
                maxNdcY = -1.0e30f;
                bool anyInFront = false;
                bool anyBehindOrNear = false;
                const Mathematics::Vector3 ex = axisX * extentX;
                const Mathematics::Vector3 ey = axisY * extentY;
                const Mathematics::Vector3 ez = axisZ * extentZ;
                for (int corner = 0; corner < 8; ++corner)
                {
                    const float sx = (corner & 1) ? 1.0f : -1.0f;
                    const float sy = (corner & 2) ? 1.0f : -1.0f;
                    const float sz = (corner & 4) ? 1.0f : -1.0f;
                    const Mathematics::Vector3 p = centerInOriginSector + ex * sx + ey * sy + ez * sz;
                    const float cx = activeViewProj[0][0] * p.x + activeViewProj[1][0] * p.y +
                                     activeViewProj[2][0] * p.z + activeViewProj[3][0];
                    const float cy = activeViewProj[0][1] * p.x + activeViewProj[1][1] * p.y +
                                     activeViewProj[2][1] * p.z + activeViewProj[3][1];
                    const float cw = activeViewProj[0][3] * p.x + activeViewProj[1][3] * p.y +
                                     activeViewProj[2][3] * p.z + activeViewProj[3][3];
                    if (cw <= 1.0e-4f)
                    {
                        anyBehindOrNear = true;
                        continue;
                    }
                    anyInFront = true;
                    const float nx = cx / cw;
                    const float ny = cy / cw;
                    minNdcX = std::min(minNdcX, nx);
                    minNdcY = std::min(minNdcY, ny);
                    maxNdcX = std::max(maxNdcX, nx);
                    maxNdcY = std::max(maxNdcY, ny);
                }
                if (!anyInFront)
                    continue;
                if (anyBehindOrNear)
                {
                    minNdcX = -1.0f;
                    minNdcY = -1.0f;
                    maxNdcX = 1.0f;
                    maxNdcY = 1.0f;
                }
                else
                {
                    if (maxNdcX < -1.0f || minNdcX > 1.0f || maxNdcY < -1.0f || minNdcY > 1.0f)
                        continue;
                    minNdcX = std::clamp(minNdcX, -1.0f, 1.0f);
                    minNdcY = std::clamp(minNdcY, -1.0f, 1.0f);
                    maxNdcX = std::clamp(maxNdcX, -1.0f, 1.0f);
                    maxNdcY = std::clamp(maxNdcY, -1.0f, 1.0f);
                }
            }

            FeedbackInstanceGpu gpuInst{};
            gpuInst.CenterAndRadius = Mathematics::Vector4(
                centerInOriginSector.x, centerInOriginSector.y, centerInOriginSector.z,
                worldRadius);
            gpuInst.ScreenRectNdc = Mathematics::Vector4(minNdcX, minNdcY, maxNdcX, maxNdcY);
            gpuInst.LocalAxisXAndInvExtent =
                Mathematics::Vector4(axisX.x, axisX.y, axisX.z, 0.5f / extentX);
            gpuInst.LocalAxisYAndInvExtent =
                Mathematics::Vector4(axisY.x, axisY.y, axisY.z, 0.5f / extentY);
            gpuInst.LocalAxisZAndInvExtent =
                Mathematics::Vector4(axisZ.x, axisZ.y, axisZ.z, 0.5f / extentZ);
            gpuInst.BundleInfo[0] = bundleId;
            gpuInst.BundleInfo[1] = static_cast<uint32_t>(
                std::max<size_t>(1u, record->Registration.Header.Mips.size()) - 1u);
            gpuInst.BundleInfo[2] = record->Registration.Header.Mips[0].Width;
            gpuInst.BundleInfo[3] = record->Registration.Header.Mips[0].Height;

            const float coverageScore = worldRadius / std::max(0.05f, camDist - worldRadius);
            candidates.push_back(PrioritizedFeedbackCandidate{gpuInst, coverageScore});
        }

        if (candidates.size() > kMaxFeedbackInstances)
        {
            std::nth_element(
                candidates.begin(), candidates.begin() + kMaxFeedbackInstances, candidates.end(),
                [](const PrioritizedFeedbackCandidate& a, const PrioritizedFeedbackCandidate& b)
                { return a.ScreenCoverage > b.ScreenCoverage; });
            candidates.resize(kMaxFeedbackInstances);
        }
        activeInstances.reserve(candidates.size());
        for (const auto& candidate : candidates)
            activeInstances.push_back(candidate.Gpu);
    }

    if (activeInstances.empty() || !metaPtr || !pipelineId.IsValid())
        return false;

    const VirtualMaterialFeedbackWriteInfo writeInfo =
        BeginFeedbackWrite(frame, viewId, maxEntries);
    if (!writeInfo.IsValid())
        return false;

    const uint64_t instBytes =
        static_cast<uint64_t>(activeInstances.size()) * sizeof(FeedbackInstanceGpu);
    const RenderGraph::RGUploadRing::Alloc paramsUpload =
        frame.AllocUpload(sizeof(FeedbackParamsGpu), 256u);
    const RenderGraph::RGUploadRing::Alloc instUpload = frame.AllocUpload(instBytes, 256u);
    if (!paramsUpload.Valid() || !instUpload.Valid())
        return false;

    std::memcpy(instUpload.Ptr, activeInstances.data(), instBytes);

    FeedbackParamsGpu baseParams{};
    baseParams.InvViewProjRel = invViewProjRel;
    baseParams.CameraPosRelAndProjScale = Mathematics::Vector4(
        cameraPosInSector.x, cameraPosInSector.y, cameraPosInSector.z,
        std::max(0.5f, std::abs(camera.proj[1][1])));
    baseParams.ScreenDimsAndFrame[2] = std::max(1u, tileSize);
    baseParams.ScreenDimsAndFrame[3] = static_cast<uint32_t>(frame.FrameIndex());
    baseParams.Counts[0] = static_cast<uint32_t>(activeInstances.size());
    baseParams.Counts[1] = (camera.proj[3][2] >= 0.0f) ? 1u : 0u;
    std::memcpy(paramsUpload.Ptr, &baseParams, sizeof(baseParams));

    const std::string passName =
        "VirtualMaterial.Feedback." + std::to_string(static_cast<uint32_t>(viewId));
    const RenderGraph::RGBuffer pageTableBuf = vmInputs.PageTable;
    const uint64_t pageTableOffset = vmInputs.PageTableOffset;
    const uint64_t pageTableBytes = vmInputs.PageTableBytes;
    const RenderGraph::RGBuffer feedbackBuf = writeInfo.FeedbackBuffer;
    const uint64_t feedbackBytes = writeInfo.ByteSize;
    const uint32_t resolvedTileSize = std::max(1u, tileSize);

    const auto pass = frame.AddComputePass(
        passName.c_str(), Rendering::PassPhase::kWorldRender,
        [pipelineId, depthTexture, pageTableBuf, feedbackBuf](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(pipelineId);
            builder.Read(depthTexture, RenderGraph::RGTextureRead::Sampled);
            builder.Read(pageTableBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(feedbackBuf, RenderGraph::RGBufferWrite::Storage);
            builder.PreventCulling();
        },
        [this, viewId, device, pipelineId, metaPtr, set0Layout, depthSampler, depthTexture,
         pageTableBuf, pageTableOffset, pageTableBytes, feedbackBuf, feedbackBytes, paramsUpload,
         instUpload, instBytes, baseParams, resolvedTileSize](RenderGraph::RGContext& context)
        {
            if (!context.Cmd || !device || !metaPtr)
                return;

            const Rendering::TextureHandle depthHandle = context.GetTexture(depthTexture);
            const Rendering::BufferHandle ptHandle = context.GetBuffer(pageTableBuf);
            const Rendering::BufferHandle fbHandle = context.GetBuffer(feedbackBuf);
            if (!depthHandle.IsValid() || !ptHandle.IsValid() || !fbHandle.IsValid())
                return;

            uint32_t texW = 0u;
            uint32_t texH = 0u;
            device->GetTextureSize(depthHandle, texW, texH);
            if (texW == 0u || texH == 0u)
                return;

            FeedbackParamsGpu execParams = baseParams;
            execParams.ScreenDimsAndFrame[0] = texW;
            execParams.ScreenDimsAndFrame[1] = texH;
            std::memcpy(paramsUpload.Ptr, &execParams, sizeof(execParams));

            Rendering::DescriptorSetDesc dsDesc{};
            dsDesc.layout = set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "VirtualMaterial.Feedback.Set0";
            const Rendering::DescriptorSetHandle ds = device->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            Rendering::NamedDescriptorWriter writer(device, ds, *metaPtr, 0u);
            bool ok = true;
            ok &= writer.TryAddUniformBuffer("FeedbackParams", paramsUpload.Buffer,
                                             paramsUpload.Offset, sizeof(FeedbackParamsGpu));
            ok &= writer.TryAddCombinedImageSampler("uDepthTex", depthHandle, depthSampler);
            ok &= writer.TryAddStorageBuffer("FeedbackInstanceBuffer", instUpload.Buffer,
                                             instUpload.Offset, instBytes);
            ok &= writer.TryAddStorageBuffer("VirtualMaterialPageTableBuffer", ptHandle,
                                             pageTableOffset, pageTableBytes);
            ok &= writer.TryAddStorageBuffer("VirtualMaterialFeedbackBuffer", fbHandle, 0u,
                                             feedbackBytes);
            if (!ok)
                return;
            writer.Flush();

            const Rendering::PipelineHandle pipe = context.GetOrCreatePipelineVariant(pipelineId);
            if (!pipe.IsValid())
                return;

            const uint32_t tilesX = (texW + resolvedTileSize - 1u) / resolvedTileSize;
            const uint32_t tilesY = (texH + resolvedTileSize - 1u) / resolvedTileSize;
            const uint32_t groupsX = std::max(1u, (tilesX + 7u) / 8u);
            const uint32_t groupsY = std::max(1u, (tilesY + 7u) / 8u);
            context.Cmd->SetPipeline(pipe);
            context.Cmd->BindDescriptorSet(0u, ds, pipe);
            context.Cmd->Dispatch(groupsX, groupsY, 1u);

            ResolveFeedbackWrite(context, viewId, fbHandle);
        });

    return pass.IsValid();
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
    WaitForPendingFetches();
    {
        std::lock_guard fetchLock(m_FetchMutex);
        m_CompletedFetches.clear();
    }

    std::lock_guard lock(m_Mutex);
    ResetFeedbackPipeline(m_Device);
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

            PendingFrameBatch batch{};
            batch.BatchId = m_NextBatchId++;
            batch.Frame = &frame;
            batch.FrameIndex = frame.FrameIndex();
            batch.RetiredPools = std::move(pool.PendingRetiredPools);
            pool.PendingRetiredPools.clear();

            const bool needsPoolCreateOrResize =
                !pool.Pool.IsInitialized() || pool.AllocatedFineLayers != fineLayers ||
                pool.AllocatedTailLayers < neededTailLayers || pool.Pool.Format() != poolFmt;
            if (needsPoolCreateOrResize)
            {
                const bool canMigrateLiveLayers =
                    pool.Pool.IsInitialized() && pool.Pool.Format() == poolFmt &&
                    pool.AllocatedFineLayers == fineLayers &&
                    pool.AllocatedTailLayers < neededTailLayers;
                if (canMigrateLiveLayers)
                {
                    std::vector<uint32_t> layersToMigrate;
                    pool.Residency.CollectResidentFineLayers(layersToMigrate);
                    for (const auto& [bundleId, rec] : pool.Bundles)
                    {
                        (void)bundleId;
                        if (rec.TailUploaded && rec.TailLayer != PageStreaming::kNoPage &&
                            rec.TailLayer < pool.Pool.PhysicalLayers())
                        {
                            layersToMigrate.push_back(rec.TailLayer);
                        }
                    }
                    std::sort(layersToMigrate.begin(), layersToMigrate.end());
                    layersToMigrate.erase(
                        std::unique(layersToMigrate.begin(), layersToMigrate.end()),
                        layersToMigrate.end());

                    auto prevPool = std::make_unique<VirtualMaterialGpuPool>(std::move(pool.Pool));
                    RetiredPoolHandles retired{};
                    retired.ColorView = prevPool->ColorView();
                    retired.NormalView = prevPool->NormalView();
                    retired.OrmView = prevPool->OrmView();
                    retired.ColorTexture = prevPool->ColorTexture();
                    retired.NormalTexture = prevPool->NormalTexture();
                    retired.OrmTexture = prevPool->OrmTexture();
                    retired.Sampler = prevPool->LinearClampSampler();
                    retired.TableBuffer = prevPool->TableRingBuffer();
                    batch.RetiredPools.push_back(retired);
                    batch.MigrationSource = std::move(prevPool);
                    batch.MigrationLayers = std::move(layersToMigrate);
                    ++pool.PoolMigrationCount;
                }
                else if (pool.Pool.IsInitialized())
                {
                    pool.CollectRetiredPoolHandlesFromPool(batch.RetiredPools);
                    for (auto& [bundleId, record] : pool.Bundles)
                    {
                        (void)bundleId;
                        record.TailUploaded = false;
                        record.TailFetchInFlight = false;
                        record.TailLayer = PageStreaming::kNoPage;
                    }
                    pool.Residency.OnDeviceRebuild(0u);
                    pool.LayerArrivalTimes.Clear();
                    pool.HadActiveFadesLastFrame = false;
                }

                VirtualMaterialGpuPoolDesc desc{};
                desc.PhysicalLayers = totalLayers;
                desc.FramesInFlight = std::max(1u, pool.Budget.FramesInFlight);
                desc.Format = poolFmt;
                if (!pool.Pool.Initialize(*device, desc))
                    return {};

                pool.AllocatedFineLayers = fineLayers;
                pool.AllocatedTailLayers = neededTailLayers;
                pool.SlotTableVersions.assign(pool.Pool.RingSlotCount(), 0u);
            }

            uint32_t directLutSize = 0u;
            uint32_t totalBundleWords = 0u;
            for (const auto& [bundleId, record] : pool.Bundles)
            {
                if (bundleId < PageStreaming::kVirtualMaterialDirectLutCap)
                    directLutSize = std::max(directLutSize, bundleId + 1u);
                totalBundleWords += BundleTableWordRequirement(record.Registration.Header);
            }
            const uint32_t fadeTableReserveWords = 2u + ((totalLayers + 3u) / 4u);
            totalBundleWords +=
                7u + directLutSize + static_cast<uint32_t>(pool.Bundles.Size()) * 2u +
                fadeTableReserveWords;
            const uint32_t requiredWords = std::max(kMinReservedTableWords, totalBundleWords);

            std::vector<Rendering::BufferHandle> tableRetiredBuffers;
            if (!pool.Pool.ReserveTableRingCapacity(*device, requiredWords, &tableRetiredBuffers))
                return {};
            if (!tableRetiredBuffers.empty())
            {
                pool.SlotTableVersions.assign(pool.Pool.RingSlotCount(), 0u);
                batch.RetiredTableBuffers.insert(batch.RetiredTableBuffers.end(),
                                                 tableRetiredBuffers.begin(),
                                                 tableRetiredBuffers.end());
            }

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

            const uint64_t expectedPageBytes =
                PageStreaming::VirtualMaterialPagePayloadBytes(pool.Budget.Encoding);
            const uint64_t poolGen = pool.Generation;
            const uint64_t frameIndex = frame.FrameIndex();

            // Advance temporal mip-arrival fade clock once per frame and prune settled layers.
            if (pool.LastFadeAdvanceFrame != frameIndex)
            {
                pool.LastFadeAdvanceFrame = frameIndex;
                const auto now = std::chrono::steady_clock::now();
                if (!pool.ManualFadeClockUsed && pool.HasLastFadeTick)
                {
                    const double dt = std::chrono::duration<double>(now - pool.LastFadeTick).count();
                    pool.FadeClockSeconds += std::clamp(dt, 0.0, kMaxFadeFrameStepSeconds);
                }
                pool.LastFadeTick = now;
                pool.HasLastFadeTick = true;
            }
            if (pool.MipFadeDurationSeconds <= 1.0e-4f)
            {
                pool.LayerArrivalTimes.Clear();
            }
            else if (!pool.LayerArrivalTimes.Empty())
            {
                std::vector<uint32_t> settledLayers;
                for (const auto& [layerIdx, arrivalTime] : pool.LayerArrivalTimes)
                {
                    if (pool.FadeClockSeconds - arrivalTime >=
                        static_cast<double>(pool.MipFadeDurationSeconds))
                    {
                        settledLayers.push_back(layerIdx);
                    }
                }
                for (const uint32_t layerIdx : settledLayers)
                    pool.LayerArrivalTimes.Erase(layerIdx);
            }
            const bool hasActiveFadesNow = !pool.LayerArrivalTimes.Empty();
            if (hasActiveFadesNow)
            {
                pool.SlotTableVersions.assign(pool.SlotTableVersions.size(), 0u);
                pool.HadActiveFadesLastFrame = true;
            }
            else if (pool.HadActiveFadesLastFrame)
            {
                // Flush the settled V2 table across all ring slots before resuming unchanged-table skips.
                pool.SlotTableVersions.assign(pool.SlotTableVersions.size(), 0u);
                pool.HadActiveFadesLastFrame = false;
            }

            // Drain completed background page fetches for this pool before scheduling new ones.
            std::vector<CompletedPageFetch> readyAsyncFetches;
            {
                std::lock_guard fetchLock(m_FetchMutex);
                std::deque<CompletedPageFetch> remainingFetches;
                while (!m_CompletedFetches.empty())
                {
                    CompletedPageFetch item = std::move(m_CompletedFetches.front());
                    m_CompletedFetches.pop_front();
                    if (item.PoolGeneration == poolGen)
                        readyAsyncFetches.push_back(std::move(item));
                    else
                        remainingFetches.push_back(std::move(item));
                }
                m_CompletedFetches = std::move(remainingFetches);
            }
            for (const CompletedPageFetch& ready : readyAsyncFetches)
            {
                if (ready.Succeeded && ready.Payload.size() == expectedPageBytes)
                    continue;
                if (ready.IsTail)
                {
                    if (BundleRecord* rec = pool.Bundles.Find(ready.BundleId))
                        rec->TailFetchInFlight = false;
                }
                else
                {
                    pool.Residency.CancelPendingUpload(ready.Key, ready.SlotGeneration);
                }
            }

            // Gather tail and fine upload jobs, routing PayloadProvider work to background workers
            // when an async pool is configured and keeping SharedPayloadBytes inline/zero-copy.
            std::vector<PageFetchJob> inlineJobs;
            std::vector<PageFetchJob> asyncJobs;
            const bool dispatchAsyncProviders =
                m_AsyncPageFetchEnabled && m_JobPool != nullptr;

            for (auto& [bundleId, record] : pool.Bundles)
            {
                if (record.TailUploaded || record.TailFetchInFlight)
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
                job.SharedPayloadBytes = record.Registration.SharedPayloadBytes;
                job.PayloadProvider = record.Registration.PayloadProvider;
                if (!job.SharedPayloadBytes && job.PayloadProvider && dispatchAsyncProviders)
                {
                    record.TailFetchInFlight = true;
                    asyncJobs.push_back(std::move(job));
                }
                else
                {
                    inlineJobs.push_back(std::move(job));
                }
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
                job.SharedPayloadBytes = record->Registration.SharedPayloadBytes;
                job.PayloadProvider = record->Registration.PayloadProvider;
                if (!job.SharedPayloadBytes && job.PayloadProvider && dispatchAsyncProviders)
                    asyncJobs.push_back(std::move(job));
                else
                    inlineJobs.push_back(std::move(job));
            }

            if (!asyncJobs.empty())
            {
                JobSystem::WorkStealingThreadPool* asyncPool = m_JobPool;
                {
                    std::lock_guard fetchLock(m_FetchMutex);
                    m_FetchesInFlight += asyncJobs.size();
                }
                m_FetchCounter.Add(static_cast<uint32_t>(asyncJobs.size()));
                for (PageFetchJob& asyncJob : asyncJobs)
                {
                    asyncPool->EnqueueWork(
                        [this, poolGen, jobData = std::move(asyncJob)]() mutable
                        {
                            struct FetchCounterGuard
                            {
                                JobSystem::JobCounter& Counter;
                                ~FetchCounterGuard() { Counter.Decrement(); }
                            } counterGuard{m_FetchCounter};

                            std::vector<uint8_t> payload;
                            const bool ok = FetchBundlePagePayload(
                                jobData.Header, {}, jobData.PayloadProvider, jobData.Key, payload);
                            {
                                std::lock_guard fetchLock(m_FetchMutex);
                                CompletedPageFetch done{};
                                done.PoolGeneration = poolGen;
                                done.IsTail = jobData.IsTail;
                                done.BundleId = jobData.BundleId;
                                done.Key = jobData.Key;
                                done.SlotGeneration = jobData.SlotGeneration;
                                done.PhysicalLayer = jobData.PhysicalLayer;
                                done.Payload = std::move(payload);
                                done.Succeeded = ok;
                                m_CompletedFetches.push_back(std::move(done));
                                if (m_FetchesInFlight > 0u)
                                    --m_FetchesInFlight;
                            }
                        },
                        JobSystem::JobPriority::Background);
                }
            }

            if (!inlineJobs.empty())
            {
                lock.unlock();
                JobSystem::WorkStealingThreadPool* jobPool =
                    GameEngine::EngineCore::GetInstance().FindJobSystem();
                JobSystem::ParallelFor(
                    jobPool, inlineJobs.size(),
                    [&inlineJobs](size_t begin, size_t end)
                    {
                        for (size_t index = begin; index < end; ++index)
                        {
                            PageFetchJob& job = inlineJobs[index];
                            const std::span<const uint8_t> bytesSpan =
                                job.SharedPayloadBytes
                                    ? std::span<const uint8_t>(*job.SharedPayloadBytes)
                                    : std::span<const uint8_t>{};
                            job.Succeeded = FetchBundlePagePayload(
                                job.Header, bytesSpan, job.PayloadProvider, job.Key,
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

            pool.ActiveUploadRingBytes = 0u;
            for (const PageFetchJob& job : inlineJobs)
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

            for (const CompletedPageFetch& ready : readyAsyncFetches)
            {
                if (!ready.Succeeded || ready.Payload.size() != expectedPageBytes)
                    continue;
                if (ready.IsTail)
                {
                    BundleRecord* rec = pool.Bundles.Find(ready.BundleId);
                    if (!rec)
                        continue;
                    rec->TailFetchInFlight = false;
                    const uint32_t tailLayer = pool.AllocatedFineLayers + rec->TailSlot;
                    if (rec->TailUploaded || tailLayer >= totalLayers)
                        continue;
                    const RenderGraph::RGUploadRing::Alloc pageAlloc =
                        frame.AllocUpload(expectedPageBytes, 256u);
                    if (!pageAlloc.Valid())
                        continue;
                    std::memcpy(pageAlloc.Ptr, ready.Payload.data(), expectedPageBytes);
                    pool.ActiveUploadRingBytes += expectedPageBytes;
                    rec->TailLayer = tailLayer;
                    batch.TailUploads.push_back(StagedTailUpload{
                        ready.BundleId, tailLayer, pageAlloc.Buffer, pageAlloc.Offset,
                        expectedPageBytes});
                }
                else
                {
                    if (pool.Residency.BundleRevision(ready.BundleId) != ready.Key.Revision)
                        continue;
                    const PageStreaming::ResidentSlotRef slotRef =
                        pool.Residency.FindResidentSlot(ready.Key);
                    if (!slotRef.IsResident() || slotRef.Generation != ready.SlotGeneration)
                        continue;
                    const RenderGraph::RGUploadRing::Alloc pageAlloc =
                        frame.AllocUpload(expectedPageBytes, 256u);
                    if (!pageAlloc.Valid())
                    {
                        pool.Residency.CancelPendingUpload(ready.Key, ready.SlotGeneration);
                        continue;
                    }
                    std::memcpy(pageAlloc.Ptr, ready.Payload.data(), expectedPageBytes);
                    pool.ActiveUploadRingBytes += expectedPageBytes;
                    batch.FineUploads.push_back(StagedFineUpload{
                        ready.Key, ready.SlotGeneration, slotRef.Slot, pageAlloc.Buffer,
                        pageAlloc.Offset, expectedPageBytes});
                }
            }

            const bool hasMigration =
                batch.MigrationSource != nullptr && !batch.MigrationLayers.empty();
            const bool hasTextureUploads =
                !batch.TailUploads.empty() || !batch.FineUploads.empty();
            const bool hasGpuWork = hasTextureUploads || hasMigration;

            const uint32_t ringSlot =
                pool.Pool.RingSlotCount() > 0u ? (frameSlot % pool.Pool.RingSlotCount()) : 0u;
            const uint64_t currentTableVersion = pool.Residency.PageTableVersion();
            const bool skipTableUpload =
                !needsPoolCreateOrResize && !hasMigration && !hasTextureUploads &&
                batch.RetiredTableBuffers.empty() && ringSlot < pool.SlotTableVersions.size() &&
                currentTableVersion != 0u &&
                pool.SlotTableVersions[ringSlot] == currentTableVersion;
            batch.SkipTableUpload = skipTableUpload;

            if (skipTableUpload)
                ++pool.SkippedUnchangedTableUploads;

            if (!hasGpuWork && skipTableUpload)
            {
                pool.Residency.EndFramePublish(frameIndex);
                batch.Committed = true;
                if (!batch.RetiredTableBuffers.empty() || !batch.RetiredPools.empty())
                    pool.PendingBatches.push_back(std::move(batch));
                pool.DeclaredFrame = &frame;
                pool.DeclaredFrameIndex = frameIndex;
                pool.DeclaredInputs = published;
                needPublishToServices = true;
            }
            else
            {
                RenderGraph::RGUploadRing::Alloc tableUpload{};
                if (!skipTableUpload)
                {
                    tableUpload = frame.AllocUpload(slice.ByteSize, 256u);
                    if (!tableUpload.Valid())
                    {
                        for (const auto& fineUpload : batch.FineUploads)
                        {
                            pool.Residency.CancelPendingUpload(fineUpload.Key,
                                                               fineUpload.SlotGeneration);
                        }
                        batch.FineUploads.clear();
                        batch.TailUploads.clear();
                        if (!batch.RetiredTableBuffers.empty() || !batch.RetiredPools.empty())
                            pool.PendingBatches.push_back(std::move(batch));
                        return {};
                    }
                    pool.ActiveUploadRingBytes += slice.ByteSize;
                }

                const uint64_t batchId = batch.BatchId;
                const std::string passName = "VirtualMaterial.Upload" + suffix;

                std::vector<uint32_t> uploadLayers;
                uploadLayers.reserve(batch.TailUploads.size() + batch.FineUploads.size());
                for (const auto& tailUpload : batch.TailUploads)
                    uploadLayers.push_back(tailUpload.PhysicalLayer);
                for (const auto& fineUpload : batch.FineUploads)
                    uploadLayers.push_back(fineUpload.PhysicalLayer);

                if (hasGpuWork)
                {
                    // Keep upload/migration passes live and exported to ShaderReadOnly even on warm-up frames.
                    frame.MarkOutput(published.ColorPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                    frame.MarkOutput(published.NormalPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                    frame.MarkOutput(published.OrmPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                }

                pool.PendingBatches.push_back(std::move(batch));
                pool.DeclaredFrame = &frame;
                pool.DeclaredFrameIndex = frameIndex;
                pool.DeclaredInputs = published;
                needPublishToServices = true;

                // Release m_Mutex BEFORE frame.AddPass because RGFrame::AddPass invokes setup synchronously.
                lock.unlock();

                const auto pass = frame.AddPass(
                    passName.c_str(), Rendering::PassPhase::kEarlySetup,
                    [published, hasGpuWork, skipTableUpload,
                     uploadLayers = std::move(uploadLayers)](RenderGraph::RGPassBuilder& builder)
                    {
                        if (!skipTableUpload)
                            builder.Write(published.PageTable, RenderGraph::RGBufferWrite::CopyDst);
                        for (const uint32_t layer : uploadLayers)
                        {
                            const RenderGraph::RGRange range{0u, 1u, layer, 1u};
                            builder.Write(published.ColorPool,
                                          RenderGraph::RGTextureWrite::CopyDst, range);
                            builder.Write(published.NormalPool,
                                          RenderGraph::RGTextureWrite::CopyDst, range);
                            builder.Write(published.OrmPool,
                                          RenderGraph::RGTextureWrite::CopyDst, range);
                        }
                        if (hasGpuWork)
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
                    if (std::shared_ptr<PoolContext> relocked =
                            FindPoolByGenerationLocked(poolGen))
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
                                    relocked->Residency.CancelPendingUpload(
                                        fineUpload.Key, fineUpload.SlotGeneration);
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

    if (targetBatch->MigrationSource && !targetBatch->MigrationLayers.empty())
    {
        pool.Pool.RecordLayerMigrationFrom(*context.Cmd, *targetBatch->MigrationSource,
                                           targetBatch->MigrationLayers);
        targetBatch->MigrationSource->ForgetHandlesForDeviceRebuild();
        targetBatch->MigrationSource.reset();
    }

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
            if (pool.Residency.CompleteUpload(fineUpload.Key, fineUpload.SlotGeneration) &&
                pool.MipFadeDurationSeconds > 1.0e-4f)
            {
                pool.LayerArrivalTimes.InsertOrAssign(fineUpload.PhysicalLayer,
                                                      pool.FadeClockSeconds);
                pool.HadActiveFadesLastFrame = true;
                pool.SlotTableVersions.assign(pool.SlotTableVersions.size(), 0u);
            }
            ++pool.TotalPagesUploaded;
        }
    }

    pool.Residency.EndFramePublish(frameIndex);

    if (!targetBatch->SkipTableUpload && tableUpload.Valid())
    {
        std::vector<uint8_t> layerFadeWeights;
        if (!pool.LayerArrivalTimes.Empty() && pool.MipFadeDurationSeconds > 1.0e-4f &&
            pool.AllocatedFineLayers > 0u)
        {
            layerFadeWeights.assign(pool.AllocatedFineLayers, 255u);
            const double invDuration = 1.0 / static_cast<double>(pool.MipFadeDurationSeconds);
            for (const auto& [layerIdx, arrivalTime] : pool.LayerArrivalTimes)
            {
                if (layerIdx >= layerFadeWeights.size())
                    continue;
                const float t = Math::Clamp01(
                    static_cast<float>((pool.FadeClockSeconds - arrivalTime) * invDuration));
                layerFadeWeights[layerIdx] =
                    static_cast<uint8_t>(std::lround(t * 255.0f));
            }
        }

        std::vector<uint32_t> words;
        std::vector<PageStreaming::VirtualMaterialPackedBundleRange> packedRanges;
        if (pool.Residency.PageTables().PackFrameTableWordsWithDirectory(
                words, packedRanges, frameIndex, static_cast<uint32_t>(pool.DebugMode),
                pool.MipBias, layerFadeWeights) &&
            !words.empty())
        {
            const uint64_t byteCount = std::min<uint64_t>(
                static_cast<uint64_t>(words.size()) * sizeof(uint32_t), published.PageTableBytes);
            std::memcpy(tableUpload.Ptr, words.data(), byteCount);
            const Rendering::BufferHandle dstBuffer = context.GetBuffer(published.PageTable);
            if (dstBuffer.IsValid())
            {
                context.Cmd->CopyBuffer(tableUpload.Buffer, dstBuffer, byteCount,
                                        tableUpload.Offset, published.PageTableOffset);
            }
            pool.ActiveBundleRanges.Clear();
            for (const auto& range : packedRanges)
            {
                pool.ActiveBundleRanges.InsertOrAssign(
                    range.BundleId, VirtualMaterialGpuBundleTableRange{
                                        range.BundleId, range.FirstWord, range.WordCount});
            }
            const uint32_t ringSlot =
                pool.Pool.RingSlotCount() > 0u
                    ? (static_cast<uint32_t>(frameIndex) % pool.Pool.RingSlotCount())
                    : 0u;
            if (ringSlot < pool.SlotTableVersions.size())
            {
                pool.SlotTableVersions[ringSlot] =
                    pool.LayerArrivalTimes.Empty() ? pool.Residency.PageTableVersion() : 0u;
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
        diag.DebugMode = pool.DebugMode;
        diag.MipBias = pool.MipBias;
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
        diag.SkippedUnchangedTableUploads = pool.SkippedUnchangedTableUploads;
        diag.PoolMigrationCount = pool.PoolMigrationCount;
        {
            std::lock_guard fetchLock(m_FetchMutex);
            diag.AsyncFetchesInFlight = m_FetchesInFlight;
        }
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
