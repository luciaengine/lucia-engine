#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"

#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialCooker.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;

namespace
{

constexpr uint32_t kMinReservedTableWords = 256u;

PageStreaming::VirtualMaterialPoolBudget DefaultViewBudget(const Rendering::IDevice* device,
                                                           PageStreaming::VirtualMaterialEncoding encoding)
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

} // namespace

struct VirtualMaterialRenderFeature::ViewState
{
    explicit ViewState(Rendering::ViewId viewId, uint64_t generation,
                       const PageStreaming::VirtualMaterialPoolBudget& budget)
        : ViewId(viewId), Generation(generation), Budget(budget), Residency(budget)
    {
    }

    Rendering::ViewId ViewId{};
    uint64_t Generation = 0;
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

    bool HasLiveGpuWork() const
    {
        return !PendingBatches.empty() || !PendingRetiredPools.empty();
    }

    void CollectRetiredPoolHandlesFromPool(std::vector<RetiredPoolHandles>& out)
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
        out.push_back(retired);
        Pool.ForgetHandlesForDeviceRebuild();
        AllocatedFineLayers = 0;
        AllocatedTailLayers = 0;
    }

    void ForgetAllHandlesOnRebuild(uint32_t maxDeviceLayers)
    {
        Pool.ForgetHandlesForDeviceRebuild();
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

    void ReleaseAllHandles(std::vector<Rendering::BufferHandle>& buffersToDestroy,
                           std::vector<RetiredPoolHandles>& poolsToDestroy)
    {
        DeclaredFrame = nullptr;
        DeclaredFrameIndex = 0;
        DeclaredInputs = {};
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

VirtualMaterialRenderFeature::VirtualMaterialRenderFeature() = default;

VirtualMaterialRenderFeature::~VirtualMaterialRenderFeature()
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        for (auto& [viewId, state] : m_Views)
        {
            (void)viewId;
            state->ReleaseAllHandles(buffersToDestroy, poolsToDestroy);
        }
        for (auto& state : m_RetiredViews)
            state->ReleaseAllHandles(buffersToDestroy, poolsToDestroy);
        m_Views.Clear();
        m_RetiredViews.clear();
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::Initialize(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    m_Device = device;
}

void VirtualMaterialRenderFeature::FlushRetiredResources(
    Rendering::IDevice* device,
    std::vector<Rendering::BufferHandle>& buffersToDestroy,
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
    auto created = std::make_unique<ViewState>(viewId, m_NextViewGeneration++, budget);
    ViewState* createdView = created.get();
    m_Views.InsertOrAssign(viewId, std::move(created));
    return createdView;
}

VirtualMaterialRenderFeature::ViewState* VirtualMaterialRenderFeature::FindViewByGenerationLocked(
    Rendering::ViewId viewId, uint64_t generation)
{
    if (auto* found = m_Views.Find(viewId); found && (*found)->Generation == generation)
        return found->get();
    for (const auto& retired : m_RetiredViews)
    {
        if (retired->ViewId == viewId && retired->Generation == generation)
            return retired.get();
    }
    return nullptr;
}

void VirtualMaterialRenderFeature::RetireCompletedInViewLocked(
    ViewState& state, Rendering::IDevice* device,
    std::vector<Rendering::BufferHandle>& buffersToDestroy,
    std::vector<RetiredPoolHandles>& poolsToDestroy)
{
    if (!device)
        return;

    std::erase_if(state.PendingBatches,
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

void VirtualMaterialRenderFeature::CollectRetiredViewsLocked(
    std::vector<Rendering::BufferHandle>& buffersToDestroy,
    std::vector<RetiredPoolHandles>& poolsToDestroy)
{
    std::erase_if(m_RetiredViews,
                  [this, &buffersToDestroy, &poolsToDestroy](std::unique_ptr<ViewState>& retired)
                  {
                      RetireCompletedInViewLocked(*retired, m_Device, buffersToDestroy,
                                                  poolsToDestroy);
                      if (retired->HasLiveGpuWork())
                          return false;
                      retired->CollectRetiredPoolHandlesFromPool(poolsToDestroy);
                      if (retired->FallbackTableBuffer.IsValid())
                      {
                          buffersToDestroy.push_back(retired->FallbackTableBuffer);
                          retired->FallbackTableBuffer = {};
                      }
                      return true;
                  });
}

void VirtualMaterialRenderFeature::CancelUnsubmittedForFrameLocked(
    ViewState& state, const RenderGraph::RGFrame& frame,
    std::vector<Rendering::BufferHandle>& buffersToDestroy)
{
    if (state.DeclaredFrame == &frame)
    {
        state.DeclaredFrame = nullptr;
        state.DeclaredFrameIndex = 0;
        state.DeclaredInputs = {};
    }

    std::erase_if(
        state.PendingBatches,
        [&state, &frame, &buffersToDestroy](PendingFrameBatch& batch)
        {
            if (batch.Frame != &frame || batch.Submitted)
                return false;
            if (!batch.Committed)
            {
                for (const auto& fineUpload : batch.FineUploads)
                    state.Residency.CancelPendingUpload(fineUpload.Key, fineUpload.SlotGeneration);
            }
            for (const auto buffer : batch.StagingBuffers)
                buffersToDestroy.push_back(buffer);
            // Retired table buffers or pools from a resize may still be referenced by submitted
            // GPU frames; hand them back rather than freeing them before those frames complete.
            if (!batch.RetiredPools.empty())
            {
                state.PendingRetiredPools.insert(state.PendingRetiredPools.end(),
                                                 batch.RetiredPools.begin(),
                                                 batch.RetiredPools.end());
            }
            if (!batch.RetiredTableBuffers.empty())
            {
                if (!state.PendingBatches.empty())
                {
                    PendingFrameBatch* latestSubmitted = nullptr;
                    for (auto& existing : state.PendingBatches)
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
                    state.PendingRetiredPools.push_back(dummy);
                }
            }
            return true;
        });
}

bool VirtualMaterialRenderFeature::ConfigureView(
    Rendering::ViewId viewId, const PageStreaming::VirtualMaterialPoolBudget& budget,
    uint32_t reservedTailLayers)
{
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        ViewState* state = EnsureViewLocked(viewId);
        PageStreaming::VirtualMaterialPoolBudget resolved = budget;
        if (resolved.FramesInFlight == 0u)
            resolved.FramesInFlight = device ? std::max(1u, device->GetFramesInFlight()) : 3u;
        state->Budget = resolved;
        state->ReservedTailLayers = std::max(1u, reservedTailLayers);
        state->BudgetConfigured = true;
        state->HasCustomFormat = true;
        state->CollectRetiredPoolHandlesFromPool(state->PendingRetiredPools);
        state->Residency = PageStreaming::VirtualMaterialResidencyManager(resolved);

        // Preserve any already-admitted bundles cleanly across budget reconfiguration.
        std::vector<BundleRecord> preserved;
        preserved.reserve(state->Bundles.Size());
        for (const auto& [bundleId, record] : state->Bundles)
        {
            (void)bundleId;
            preserved.push_back(record);
        }
        state->Bundles.Clear();
        for (auto& record : preserved)
        {
            if (!state->Residency.AdmitBundle(record.Registration.Header,
                                              record.Registration.ConventionalDuplicateBytes))
                return false;
            record.TailUploaded = false;
            record.TailLayer = PageStreaming::kNoPage;
            state->Bundles.InsertOrAssign(record.Registration.Header.BundleId, std::move(record));
        }
        state->DeclaredFrame = nullptr;
        state->DeclaredFrameIndex = 0;
        state->DeclaredInputs = {};
    }
    return true;
}

bool VirtualMaterialRenderFeature::AdmitBundle(Rendering::ViewId viewId,
                                               const VirtualMaterialBundleRegistration& bundle)
{
    if (bundle.Header.Mips.empty() || bundle.Header.TailStartMip >= bundle.Header.Mips.size())
        return false;

    std::lock_guard lock(m_Mutex);
    ViewState* state = EnsureViewLocked(viewId);
    if (!state->BudgetConfigured && !state->HasCustomFormat && state->Bundles.Empty())
    {
        state->Budget = DefaultViewBudget(m_Device, bundle.Header.Encoding);
        state->HasCustomFormat = true;
        state->Residency = PageStreaming::VirtualMaterialResidencyManager(state->Budget);
    }

    const uint32_t oldPlanLayers = state->Residency.PoolPlan().PhysicalLayers;
    const bool existingBundle = state->Bundles.Find(bundle.Header.BundleId) != nullptr;
    if (existingBundle)
    {
        BundleRecord* existing = state->Bundles.Find(bundle.Header.BundleId);
        state->Residency.ReloadBundle(bundle.Header.BundleId, bundle.Header);
        existing->Registration = bundle;
        existing->TailUploaded = false;
        existing->TailLayer = PageStreaming::kNoPage;
        return true;
    }

    if (!state->Residency.AdmitBundle(bundle.Header, bundle.ConventionalDuplicateBytes))
        return false;

    uint32_t nextTailSlot = 0u;
    std::vector<bool> usedSlots(std::max<size_t>(state->ReservedTailLayers, state->Bundles.Size() + 1u),
                                false);
    for (const auto& [id, rec] : state->Bundles)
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
    state->Bundles.InsertOrAssign(bundle.Header.BundleId, std::move(record));

    if (state->Residency.PoolPlan().PhysicalLayers != oldPlanLayers)
    {
        for (auto& [id, rec] : state->Bundles)
        {
            (void)id;
            rec.TailUploaded = false;
            rec.TailLayer = PageStreaming::kNoPage;
        }
    }
    state->DeclaredFrame = nullptr;
    return true;
}

bool VirtualMaterialRenderFeature::RemoveBundle(Rendering::ViewId viewId, uint32_t bundleId)
{
    std::lock_guard lock(m_Mutex);
    auto* found = m_Views.Find(viewId);
    if (!found)
        return false;
    if (!(*found)->Bundles.Erase(bundleId))
        return false;
    (*found)->ActiveBundleRanges.Erase(bundleId);
    (*found)->DeclaredFrame = nullptr;
    return true;
}

void VirtualMaterialRenderFeature::SubmitUvDemand(Rendering::ViewId viewId, uint32_t bundleId,
                                                  float uMin, float vMin, float uMax, float vMax,
                                                  uint8_t desiredMip, float projectedCoverage,
                                                  float distanceSq)
{
    std::lock_guard lock(m_Mutex);
    if (auto* found = m_Views.Find(viewId))
    {
        (*found)->Residency.SubmitUvDemand(bundleId, uMin, vMin, uMax, vMax, desiredMip,
                                           projectedCoverage, distanceSq);
    }
}

void VirtualMaterialRenderFeature::SubmitFeedbackRequests(
    Rendering::ViewId viewId, std::span<const PageStreaming::VirtualMaterialPageKey> feedback,
    float baseDistanceSq)
{
    std::lock_guard lock(m_Mutex);
    if (auto* found = m_Views.Find(viewId))
        (*found)->Residency.SubmitFeedbackRequests(feedback, baseDistanceSq);
}

void VirtualMaterialRenderFeature::CollectRetiredResources()
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    Rendering::IDevice* device = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        device = m_Device;
        for (auto& [viewId, state] : m_Views)
        {
            (void)viewId;
            RetireCompletedInViewLocked(*state, device, buffersToDestroy, poolsToDestroy);
        }
        CollectRetiredViewsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::DeclareFrameStage(RenderGraph::RGFrame& frame,
                                                     RenderServices& /*services*/)
{
    {
        std::unique_lock<std::mutex> lock(m_Mutex);
        if (!m_Device && frame.Device())
            m_Device = frame.Device();
    }
    CollectRetiredResources();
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
            std::unique_ptr<ViewState> state = std::move(*found);
            m_Views.Erase(viewId);
            state->DeclaredFrame = nullptr;
            state->DeclaredInputs = {};
            RetireCompletedInViewLocked(*state, device, buffersToDestroy, poolsToDestroy);
            if (state->HasLiveGpuWork())
            {
                m_RetiredViews.push_back(std::move(state));
            }
            else
            {
                state->CollectRetiredPoolHandlesFromPool(poolsToDestroy);
                if (state->FallbackTableBuffer.IsValid())
                {
                    buffersToDestroy.push_back(state->FallbackTableBuffer);
                    state->FallbackTableBuffer = {};
                }
            }
        }
        CollectRetiredViewsLocked(buffersToDestroy, poolsToDestroy);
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
        const auto stampView =
            [device, &frame, &token, noGpuSubmissions, &buffersToDestroy, &poolsToDestroy,
             this](ViewState& state)
        {
            for (auto& batch : state.PendingBatches)
            {
                if (batch.Frame == &frame && !batch.Submitted)
                {
                    if (!batch.Committed)
                    {
                        for (const auto& fineUpload : batch.FineUploads)
                        {
                            state.Residency.CancelPendingUpload(fineUpload.Key,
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
            RetireCompletedInViewLocked(state, device, buffersToDestroy, poolsToDestroy);
        };
        for (auto& [viewId, state] : m_Views)
        {
            (void)viewId;
            stampView(*state);
        }
        for (auto& state : m_RetiredViews)
            stampView(*state);
        CollectRetiredViewsLocked(buffersToDestroy, poolsToDestroy);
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
        for (auto& [viewId, state] : m_Views)
        {
            (void)viewId;
            CancelUnsubmittedForFrameLocked(*state, frame, buffersToDestroy);
        }
        for (auto& state : m_RetiredViews)
            CancelUnsubmittedForFrameLocked(*state, frame, buffersToDestroy);
        CollectRetiredViewsLocked(buffersToDestroy, poolsToDestroy);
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
            [device, &frame, &buffersToDestroy, &poolsToDestroy, this](ViewState& state)
        {
            CancelUnsubmittedForFrameLocked(state, frame, buffersToDestroy);
            std::erase_if(state.PendingBatches,
                          [framePtr = &frame, &buffersToDestroy, &poolsToDestroy](
                              PendingFrameBatch& batch)
                          {
                              if (batch.Frame != framePtr || !batch.Submitted)
                                  return false;
                              // frame.WaitForPendingWork() guarantees all submissions on `frame` finished.
                              for (const auto buffer : batch.StagingBuffers)
                                  buffersToDestroy.push_back(buffer);
                              for (const auto buffer : batch.RetiredTableBuffers)
                                  buffersToDestroy.push_back(buffer);
                              for (const auto& retiredPool : batch.RetiredPools)
                                  poolsToDestroy.push_back(retiredPool);
                              return true;
                          });
            RetireCompletedInViewLocked(state, device, buffersToDestroy, poolsToDestroy);
        };
        for (auto& [viewId, state] : m_Views)
        {
            (void)viewId;
            retireStream(*state);
        }
        for (auto& state : m_RetiredViews)
            retireStream(*state);
        CollectRetiredViewsLocked(buffersToDestroy, poolsToDestroy);
    }
    FlushRetiredResources(device, buffersToDestroy, poolsToDestroy);
}

void VirtualMaterialRenderFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    std::lock_guard lock(m_Mutex);
    m_Device = device;
    const uint32_t maxLayers =
        device ? device->GetCapabilities().maxTextureArrayLayers : 0u;
    for (auto& [viewId, state] : m_Views)
    {
        (void)viewId;
        state->ForgetAllHandlesOnRebuild(maxLayers);
    }
    // Any retired views held handles from the destroyed device; drop them safely now.
    for (auto& retired : m_RetiredViews)
        retired->ForgetAllHandlesOnRebuild(maxLayers);
    m_RetiredViews.clear();
}

VirtualMaterialViewInputs VirtualMaterialRenderFeature::DeclareForView(
    RenderGraph::RGFrame& frame, Rendering::ViewId viewId, RenderServices& services)
{
    std::vector<Rendering::BufferHandle> buffersToDestroy;
    std::vector<RetiredPoolHandles> poolsToDestroy;
    VirtualMaterialViewInputs published{};
    Rendering::IDevice* device = nullptr;
    bool needPublishToServices = false;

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
        ViewState& state = *(*found);
        RetireCompletedInViewLocked(state, device, buffersToDestroy, poolsToDestroy);

        if (state.DeclaredFrame == &frame && state.DeclaredFrameIndex == frame.FrameIndex() &&
            state.DeclaredInputs.IsValid())
        {
            published = state.DeclaredInputs;
            needPublishToServices = true;
        }
        else if (!state.Bundles.Empty() && !state.Residency.PoolPlan().UseConventionalFallback)
        {
            const uint32_t fineLayers = state.Residency.PoolPlan().PhysicalLayers;
            uint32_t maxTailSlotUsed = 0u;
            for (const auto& [bundleId, record] : state.Bundles)
            {
                (void)bundleId;
                maxTailSlotUsed = std::max(maxTailSlotUsed, record.TailSlot + 1u);
            }
            const uint32_t neededTailLayers = std::max(state.ReservedTailLayers, maxTailSlotUsed);
            const uint32_t totalLayers = fineLayers + neededTailLayers;
            if (totalLayers == 0u)
                return {};

            const VirtualMaterialGpuFormat poolFmt =
                state.Budget.Encoding == PageStreaming::VirtualMaterialEncoding::Bc7Bc5
                    ? VirtualMaterialGpuFormat::Bc7Bc5
                    : VirtualMaterialGpuFormat::Rgba8;

            if (!state.Pool.IsInitialized() || state.AllocatedFineLayers != fineLayers ||
                state.AllocatedTailLayers < neededTailLayers || state.Pool.Format() != poolFmt)
            {
                if (state.Pool.IsInitialized())
                {
                    state.CollectRetiredPoolHandlesFromPool(state.PendingRetiredPools);
                    for (auto& [bundleId, record] : state.Bundles)
                    {
                        (void)bundleId;
                        record.TailUploaded = false;
                        record.TailLayer = PageStreaming::kNoPage;
                    }
                    state.Residency.OnDeviceRebuild(0u);
                }

                VirtualMaterialGpuPoolDesc desc{};
                desc.PhysicalLayers = totalLayers;
                desc.FramesInFlight = std::max(1u, state.Budget.FramesInFlight);
                desc.Format = poolFmt;
                if (!state.Pool.Initialize(*device, desc))
                    return {};

                state.AllocatedFineLayers = fineLayers;
                state.AllocatedTailLayers = neededTailLayers;
            }

            uint32_t requiredWords = kMinReservedTableWords;
            uint32_t totalBundleWords = 0u;
            for (const auto& [bundleId, record] : state.Bundles)
            {
                (void)bundleId;
                totalBundleWords += BundleTableWordRequirement(record.Registration.Header);
            }
            requiredWords = std::max(requiredWords, totalBundleWords);

            std::vector<Rendering::BufferHandle> retiredTables;
            if (!state.Pool.ReserveTableRingCapacity(*device, requiredWords, &retiredTables))
                return {};

            const uint32_t frameSlot = static_cast<uint32_t>(frame.FrameIndex());
            const VirtualMaterialGpuTableSlice slice = state.Pool.TableSliceForSlot(frameSlot, 0u);
            if (!slice.Buffer.IsValid() || slice.ByteSize == 0u)
                return {};

            const uint64_t totalRingBytes =
                static_cast<uint64_t>(state.Pool.RingSlotCount()) * state.Pool.RingSlotWords() *
                sizeof(uint32_t);
            const std::string viewSuffix = ".View" + std::to_string(static_cast<uint32_t>(viewId));
            const std::string colorName = "VirtualMaterial.ColorPool" + viewSuffix;
            const std::string normalName = "VirtualMaterial.NormalPool" + viewSuffix;
            const std::string ormName = "VirtualMaterial.OrmPool" + viewSuffix;
            const std::string tableName = "VirtualMaterial.PageTable" + viewSuffix;

            published.ColorPool = frame.ImportExternalTexture(
                colorName.c_str(), state.Pool.ColorTexture(),
                Rendering::ResourceState::ShaderResource,
                ColorPoolFormatFor(state.Budget.Encoding), 1u, totalLayers);
            published.NormalPool = frame.ImportExternalTexture(
                normalName.c_str(), state.Pool.NormalTexture(),
                Rendering::ResourceState::ShaderResource,
                NormalPoolFormatFor(state.Budget.Encoding), 1u, totalLayers);
            published.OrmPool = frame.ImportExternalTexture(
                ormName.c_str(), state.Pool.OrmTexture(),
                Rendering::ResourceState::ShaderResource,
                OrmPoolFormatFor(state.Budget.Encoding), 1u, totalLayers);
            published.PageTable = frame.ImportExternalBuffer(
                tableName.c_str(), slice.Buffer, totalRingBytes);
            published.PageTableOffset = slice.ByteOffset;
            published.PageTableBytes = slice.ByteSize;
            published.PoolSampler = state.Pool.LinearClampSampler();

            PendingFrameBatch batch{};
            batch.BatchId = m_NextBatchId++;
            batch.Frame = &frame;
            batch.FrameIndex = frame.FrameIndex();
            batch.RetiredTableBuffers = std::move(retiredTables);
            batch.RetiredPools = std::move(state.PendingRetiredPools);
            state.PendingRetiredPools.clear();

            std::vector<uint8_t> scratchPayload;
            for (auto& [bundleId, record] : state.Bundles)
            {
                if (record.TailUploaded)
                    continue;
                const uint32_t tailLayer = state.AllocatedFineLayers + record.TailSlot;
                if (tailLayer >= totalLayers)
                    continue;
                const PageStreaming::VirtualMaterialPageKey tailKey{
                    bundleId,
                    state.Residency.BundleRevision(bundleId),
                    record.Registration.Header.TailStartMip,
                    0u,
                    0u};
                if (!FetchBundlePagePayload(record.Registration.Header,
                                            record.Registration.PayloadBytes,
                                            record.Registration.PayloadProvider,
                                            tailKey, scratchPayload))
                    continue;

                Rendering::BufferHandle staging{};
                if (state.Pool.StagePagePayload(*device, scratchPayload, staging))
                {
                    record.TailLayer = tailLayer;
                    batch.TailUploads.push_back(StagedTailUpload{bundleId, tailLayer, staging});
                    batch.StagingBuffers.push_back(staging);
                }
            }

            const auto fineReqs = state.Residency.BeginFrame(frame.FrameIndex());
            for (const auto& req : fineReqs)
            {
                const BundleRecord* record = state.Bundles.Find(req.Key.BundleId);
                if (!record || req.PhysicalSlot == PageStreaming::kNoPage ||
                    req.PhysicalSlot >= state.AllocatedFineLayers)
                {
                    state.Residency.CancelPendingUpload(req.Key, req.SlotGeneration);
                    continue;
                }
                if (!FetchBundlePagePayload(record->Registration.Header,
                                            record->Registration.PayloadBytes,
                                            record->Registration.PayloadProvider,
                                            req.Key, scratchPayload))
                {
                    state.Residency.CancelPendingUpload(req.Key, req.SlotGeneration);
                    continue;
                }
                Rendering::BufferHandle staging{};
                if (!state.Pool.StagePagePayload(*device, scratchPayload, staging))
                {
                    state.Residency.CancelPendingUpload(req.Key, req.SlotGeneration);
                    continue;
                }
                batch.FineUploads.push_back(
                    StagedFineUpload{req.Key, req.SlotGeneration, req.PhysicalSlot, staging});
                batch.StagingBuffers.push_back(staging);
            }

            const bool hasTextureUploads =
                !batch.TailUploads.empty() || !batch.FineUploads.empty();
            const RenderGraph::RGUploadRing::Alloc tableUpload =
                frame.AllocUpload(slice.ByteSize, 256u);
            if (!tableUpload.Valid())
            {
                for (const auto& f : batch.FineUploads)
                    state.Residency.CancelPendingUpload(f.Key, f.SlotGeneration);
                for (const auto b : batch.StagingBuffers)
                    buffersToDestroy.push_back(b);
                batch.StagingBuffers.clear();
                batch.FineUploads.clear();
                batch.TailUploads.clear();
                if (!batch.RetiredTableBuffers.empty() || !batch.RetiredPools.empty())
                    state.PendingBatches.push_back(std::move(batch));
                return {};
            }

            const uint64_t batchId = batch.BatchId;
            const uint64_t viewGen = state.Generation;
            const uint64_t frameIndex = frame.FrameIndex();
            const std::string passName = "VirtualMaterial.Upload" + viewSuffix;

            std::vector<uint32_t> uploadLayers;
            uploadLayers.reserve(batch.TailUploads.size() + batch.FineUploads.size());
            for (const auto& t : batch.TailUploads)
                uploadLayers.push_back(t.PhysicalLayer);
            for (const auto& f : batch.FineUploads)
                uploadLayers.push_back(f.PhysicalLayer);

            if (hasTextureUploads)
            {
                // Keep upload passes live and exported to ShaderReadOnly even if a warm-up
                // frame has no consumer pass reading the pool arrays yet.
                frame.MarkOutput(published.ColorPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                frame.MarkOutput(published.NormalPool, RenderGraph::RGImageLayout::ShaderReadOnly);
                frame.MarkOutput(published.OrmPool, RenderGraph::RGImageLayout::ShaderReadOnly);
            }

            state.PendingBatches.push_back(std::move(batch));
            state.DeclaredFrame = &frame;
            state.DeclaredFrameIndex = frame.FrameIndex();
            state.DeclaredInputs = published;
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
                [this, viewId, viewGen, batchId, frameIndex, published, tableUpload](
                    RenderGraph::RGContext& context)
                {
                    ExecuteUploadBatch(viewId, viewGen, batchId, frameIndex, published, tableUpload,
                                       context);
                });

            if (!pass.IsValid())
            {
                lock.lock();
                if (ViewState* vs = FindViewByGenerationLocked(viewId, viewGen))
                {
                    if (vs->DeclaredFrame == &frame && vs->DeclaredFrameIndex == frameIndex)
                    {
                        vs->DeclaredFrame = nullptr;
                        vs->DeclaredFrameIndex = 0;
                        vs->DeclaredInputs = {};
                    }
                    std::erase_if(vs->PendingBatches,
                                  [vs, batchId, &buffersToDestroy](PendingFrameBatch& batch)
                                  {
                                      if (batch.BatchId != batchId)
                                          return false;
                                      for (const auto& fineUpload : batch.FineUploads)
                                      {
                                          vs->Residency.CancelPendingUpload(
                                              fineUpload.Key, fineUpload.SlotGeneration);
                                      }
                                      for (const auto stagingBuffer : batch.StagingBuffers)
                                          buffersToDestroy.push_back(stagingBuffer);
                                      batch.FineUploads.clear();
                                      batch.TailUploads.clear();
                                      batch.StagingBuffers.clear();
                                      return batch.RetiredTableBuffers.empty() &&
                                             batch.RetiredPools.empty();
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
    Rendering::ViewId viewId, uint64_t viewGeneration, uint64_t batchId, uint64_t frameIndex,
    const VirtualMaterialViewInputs& published,
    const RenderGraph::RGUploadRing::Alloc& tableUpload, RenderGraph::RGContext& context)
{
    if (!context.Cmd)
        return;

    std::lock_guard innerLock(m_Mutex);
    ViewState* viewState = FindViewByGenerationLocked(viewId, viewGeneration);
    if (!viewState)
        return;

    PendingFrameBatch* targetBatch = nullptr;
    for (auto& batch : viewState->PendingBatches)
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
        if (viewState->Pool.RecordStagedPageUpload(
                *context.Cmd, tailUpload.PhysicalLayer, tailUpload.StagingBuffer,
                Rendering::ResourceState::CopyDest, false))
        {
            if (BundleRecord* record = viewState->Bundles.Find(tailUpload.BundleId))
                record->TailUploaded = true;
            viewState->Residency.MarkTailResident(tailUpload.BundleId, tailUpload.PhysicalLayer);
        }
    }

    for (const auto& fineUpload : targetBatch->FineUploads)
    {
        if (viewState->Pool.RecordStagedPageUpload(
                *context.Cmd, fineUpload.PhysicalLayer, fineUpload.StagingBuffer,
                Rendering::ResourceState::CopyDest, false))
        {
            viewState->Residency.CompleteUpload(fineUpload.Key, fineUpload.SlotGeneration);
        }
    }

    viewState->Residency.EndFramePublish(frameIndex);

    std::vector<uint32_t> words;
    std::vector<PageStreaming::VirtualMaterialPackedBundleRange> packedRanges;
    if (viewState->Residency.PageTables().PackFrameTableWords(words, packedRanges, frameIndex) &&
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
        viewState->ActiveBundleRanges.Clear();
        for (const auto& range : packedRanges)
        {
            viewState->ActiveBundleRanges.InsertOrAssign(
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

std::optional<uint32_t> VirtualMaterialRenderFeature::FindBundleBaseWord(
    Rendering::ViewId viewId, uint32_t bundleId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found)
        return std::nullopt;
    const auto* range = (*found)->ActiveBundleRanges.Find(bundleId);
    if (!range)
        return std::nullopt;
    return range->LocalFirstWord;
}

const PageStreaming::VirtualMaterialResidencyManager* VirtualMaterialRenderFeature::ViewResidency(
    Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return found ? &(*found)->Residency : nullptr;
}

const VirtualMaterialGpuPool* VirtualMaterialRenderFeature::ViewPool(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return found ? &(*found)->Pool : nullptr;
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
    return m_RetiredViews.size();
}

size_t VirtualMaterialRenderFeature::PendingUploadBatchCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    return found ? (*found)->PendingBatches.size() : 0u;
}

size_t VirtualMaterialRenderFeature::PendingStagingBufferCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found)
        return 0u;
    size_t count = 0u;
    for (const auto& b : (*found)->PendingBatches)
        count += b.StagingBuffers.size();
    return count;
}

size_t VirtualMaterialRenderFeature::PendingRetiredTableBufferCount(Rendering::ViewId viewId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* found = m_Views.Find(viewId);
    if (!found)
        return 0u;
    size_t count = 0u;
    for (const auto& b : (*found)->PendingBatches)
        count += b.RetiredTableBuffers.size();
    return count;
}

uint64_t VirtualMaterialRenderFeature::DestroyedBufferCount() const
{
    std::lock_guard lock(m_Mutex);
    return m_DestroyedBufferCount;
}

} // namespace GameEngine::Engine::Renderer
