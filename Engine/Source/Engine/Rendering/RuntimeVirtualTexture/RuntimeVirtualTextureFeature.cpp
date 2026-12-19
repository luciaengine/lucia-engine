#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureFeature.h"

#include "RuntimeVirtualTextureDepthFeedback.h"
#include "RuntimeVirtualTextureFeedback.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureGpuCache.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTexturePageCache.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureProjector.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureVolumeResolver.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/PassPhase.h"

#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr uint32 kProjectionPagesPerFrame = 8u;

struct PendingProjectionPage
{
    RuntimeVirtualTexturePageRequest Request{};
    bool Recorded = false;
};

struct FrameUse
{
    const Rendering::RenderGraph::RGFrame* Frame = nullptr;
    bool Submitted = false;
    bool NoGpuWork = false;
    bool WaitPreviousGraphicsFallback = false;
    bool FallbackArmed = false;
    Rendering::IDevice::GpuSyncToken Token{};

    void Submit(const Rendering::IDevice::GpuSyncToken& token, bool noGpuWork)
    {
        Submitted = true;
        Token = token;
        NoGpuWork = noGpuWork;
        WaitPreviousGraphicsFallback = !token.IsValid() && !noGpuWork;
    }
};

// Keep dirty pages pinned until projection retires. Retry failed dispatches.
struct ProjectionBatch : FrameUse
{
    std::vector<PendingProjectionPage> Pages{};
};

// Readers pin every layer visible in their table until submission retires.
struct TableUse : FrameUse
{
    std::vector<uint32> Layers{};
};

struct FeedbackView
{
    RuntimeVirtualTextureFeedback Camera;
    RuntimeVirtualTextureDepthFeedback Depth;
    RuntimeVirtualTextureDepthFeedback::Stamp Stamp{};
    bool UseDepth = false;

    const auto& Pages() const { return UseDepth ? Depth.Pages : Camera.Pages(); }
};

struct VolumeRuntime
{
    uint64 WorldId = 0u;
    uint64 EntityKey = 0u;
    RuntimeVirtualTextureDesc Desc{};
    RuntimeVirtualTextureProjectionInputs Inputs{};
    std::array<GUID, kRuntimeVirtualTextureMaxLayers> LayerGuids{};
    GUID WeightGuid{};
    std::array<uint64, kRuntimeVirtualTextureMaxLayers> LayerRevisions{};
    uint64 WeightRevision = 0u;
    bool SourcesReady = false;
    bool Valid = false;
    bool GpuReady = false;
    bool GpuAttempted = false;
    std::unique_ptr<RuntimeVirtualTexturePageCache> Cache{};
    std::unique_ptr<RuntimeVirtualTextureGpuCache> Gpu{};
    uint32 TableVersion = 0u;
    uint64_t LastSyncedFrameIndex = std::numeric_limits<uint64_t>::max();
    const Rendering::RenderGraph::RGFrame* LastSyncedFrame = nullptr;
    RuntimeVirtualTextureGpuTableSlice SyncedSlice{};
    std::vector<std::shared_ptr<ProjectionBatch>> Batches{};
    std::vector<TableUse> Uses{};
    std::vector<std::unique_ptr<FeedbackView>> Views;

    size_t ViewCount = 0u;
    std::vector<RuntimeVirtualTexturePageKey> Demand;

    void ReleaseViews(Rendering::IDevice* device)
    {
        for (auto& view : Views)
            view->Depth.Ring.Destroy(device);
        Views.clear();
        ViewCount = 0u;
    }

    void CollectDemand()
    {
        Demand.clear();
        if (ViewCount == 1u)
        {
            Demand = Views.front()->Pages();
            return;
        }
        // Alternate views at each rank so a second camera can displace detail
        // from the first without duplicating their shared fallback.
        for (size_t rank = 0; rank < Desc.PhysicalPages; ++rank)
        {
            bool any = false;
            for (size_t i = 0; i < ViewCount; ++i)
            {
                const auto& pages = Views[i]->Pages();
                if (rank >= pages.size())
                    continue;
                any = true;
                if (std::find(Demand.begin(), Demand.end(), pages[rank]) == Demand.end())
                    Demand.push_back(pages[rank]);
                if (Demand.size() == Desc.PhysicalPages)
                    return;
            }
            if (!any)
                break;
        }
    }
};

bool SameDesc(const RuntimeVirtualTextureDesc& a, const RuntimeVirtualTextureDesc& b)
{
    return a.WorldMin.x == b.WorldMin.x && a.WorldMin.y == b.WorldMin.y && a.WorldMin.z == b.WorldMin.z &&
           a.WorldMax.x == b.WorldMax.x && a.WorldMax.y == b.WorldMax.y && a.WorldMax.z == b.WorldMax.z &&
           a.Projection == b.Projection && a.PageCountX == b.PageCountX && a.PageCountY == b.PageCountY &&
           a.MaxMipLevels == b.MaxMipLevels && a.PhysicalPages == b.PhysicalPages &&
           a.FramesInFlight == b.FramesInFlight && a.PageSize == b.PageSize && a.Gutter == b.Gutter;
}

bool SameLayerConfig(const RuntimeVirtualTextureLayerConfig& a, const RuntimeVirtualTextureLayerConfig& b)
{
    return a.Tiling == b.Tiling && a.Weight == b.Weight && a.WeightSource == b.WeightSource;
}

bool CompletionRetired(FrameUse& use, Rendering::IDevice& device)
{
    if (!use.Submitted)
        return false;
    if (use.NoGpuWork)
        return true;
    if (use.Token.IsValid())
        return device.QueryGpuSyncToken(use.Token) == Rendering::IDevice::GpuSyncStatus::Complete;
    if (use.WaitPreviousGraphicsFallback)
    {
        if (!use.FallbackArmed)
        {
            use.FallbackArmed = true;
            return false;
        }
        return device.IsPreviousFrameGraphicsComplete();
    }
    return false;
}

float DistanceSquaredToBounds(const Mathematics::Vector3& point, const Mathematics::Vector3& boundsMin,
                               const Mathematics::Vector3& boundsMax)
{
    const auto axisDistance = [](float value, float minimum, float maximum)
    {
        if (value < minimum)
            return minimum - value;
        if (value > maximum)
            return value - maximum;
        return 0.0f;
    };
    const float dx = axisDistance(point.x, boundsMin.x, boundsMax.x);
    const float dy = axisDistance(point.y, boundsMin.y, boundsMax.y);
    const float dz = axisDistance(point.z, boundsMin.z, boundsMax.z);
    return dx * dx + dy * dy + dz * dz;
}

} // namespace

struct RuntimeVirtualTextureFeature::Impl
{
    Rendering::IDevice* Device = nullptr;
    RuntimeVirtualTextureProjector Projector{};
    RuntimeVirtualTextureDepthPipeline DepthPipeline{};
    uint64 Sequence = 0u;
    bool ProjectorReady = false;
    bool ProjectorAttempted = false;
    std::mutex AuthoredMutex{};
    FlatMap<uint64_t, std::vector<RuntimeVirtualTextureVolumeSource>> Authored{};
    std::vector<VolumeRuntime> Volumes{};

    void Initialize(Rendering::IDevice* device)
    {
        if (!device || Device == device)
            return;
        if (Device)
            ReleaseResources(Device);
        Device = device;
        ProjectorAttempted = false;
        ProjectorReady = false;
        Volumes.clear();
    }

    void EnsureProjector()
    {
        if (ProjectorReady || ProjectorAttempted || !Device)
            return;
        ProjectorAttempted = true;
        ProjectorReady = Projector.Initialize(*Device);
    }

    void ReleaseResources(Rendering::IDevice* device)
    {
        DepthPipeline.Release(device);
        Projector.Release(device);
        ProjectorReady = false;
        ProjectorAttempted = false;
        for (VolumeRuntime& volume : Volumes)
        {
            volume.ReleaseViews(device);
            if (volume.Gpu)
            {
                if (device)
                    volume.Gpu->Release(device);
                else
                    volume.Gpu->ForgetHandlesForDeviceRebuild();
            }
            volume.GpuReady = false;
            volume.GpuAttempted = false;
            volume.Batches.clear();
            volume.Uses.clear();
            volume.LastSyncedFrameIndex = std::numeric_limits<uint64_t>::max();
            volume.LastSyncedFrame = nullptr;
            volume.SyncedSlice = {};
        }
        if (device)
            Volumes.clear();
    }

    void ReleaseVolumeGpu(VolumeRuntime& volume)
    {
        volume.ReleaseViews(Device);
        if (!volume.Gpu)
            return;
        if (Device)
            volume.Gpu->Release(Device);
        else
            volume.Gpu->ForgetHandlesForDeviceRebuild();
        volume.GpuReady = false;
        volume.GpuAttempted = false;
        volume.Batches.clear();
        volume.Uses.clear();
        volume.LastSyncedFrameIndex = std::numeric_limits<uint64_t>::max();
        volume.LastSyncedFrame = nullptr;
        volume.SyncedSlice = {};
    }

    void RecomputePins(VolumeRuntime& volume)
    {
        if (!volume.Cache)
            return;
        const uint32 physicalPages = volume.Cache->PhysicalPages();
        std::vector<uint8_t> pinned(physicalPages, 0u);
        const auto mark = [&](uint32 layer)
        {
            if (layer < physicalPages)
                pinned[layer] = 1u;
        };
        for (const auto& batch : volume.Batches)
            for (const PendingProjectionPage& page : batch->Pages)
                mark(page.Request.PhysicalLayer);
        for (const auto& use : volume.Uses)
            for (const uint32 layer : use.Layers)
                mark(layer);
        for (uint32 layer = 0u; layer < physicalPages; ++layer)
            volume.Cache->SetPagePinned(layer, pinned[layer] != 0u);
    }

    void MarkProjected(VolumeRuntime& volume, const ProjectionBatch& batch)
    {
        if (!volume.Cache)
            return;
        for (const PendingProjectionPage& page : batch.Pages)
        {
            if (page.Recorded)
                volume.Cache->MarkPageProjected(page.Request.PhysicalLayer, page.Request.Generation);
        }
    }

    void PollCompleted(bool streamRetired, const Rendering::RenderGraph::RGFrame* retiredFrame)
    {
        if (!Device)
            return;
        for (VolumeRuntime& volume : Volumes)
        {
            for (auto it = volume.Batches.begin(); it != volume.Batches.end();)
            {
                ProjectionBatch& batch = **it;
                bool complete = false;
                if (streamRetired && batch.Frame == retiredFrame)
                    complete = batch.Submitted;
                else if (!streamRetired && batch.Submitted)
                    complete = CompletionRetired(batch, *Device);
                if (complete)
                {
                    if (!batch.NoGpuWork)
                        MarkProjected(volume, batch);
                    it = volume.Batches.erase(it);
                }
                else if (streamRetired && batch.Frame == retiredFrame)
                    it = volume.Batches.erase(it);
                else
                    ++it;
            }
            std::erase_if(volume.Uses, [&](TableUse& use)
            {
                if (streamRetired && use.Frame == retiredFrame)
                    return true;
                return !streamRetired && CompletionRetired(use, *Device);
            });
            RecomputePins(volume);
        }
    }

    void Reconcile()
    {
        if (!Device)
            return;
        const uint32 framesInFlight = std::clamp<uint32>(Device->GetFramesInFlight(), 1u,
                                                         kRuntimeVirtualTextureMaxRingSlots);
        std::lock_guard lock(AuthoredMutex);
        std::vector<std::pair<uint64, uint64>> seen{};
        for (const auto& [worldId, sources] : Authored)
        {
            for (const RuntimeVirtualTextureVolumeSource& source : sources)
            {
                seen.emplace_back(source.WorldId, source.EntityKey);
                auto found = std::find_if(Volumes.begin(), Volumes.end(),
                    [&](const VolumeRuntime& volume)
                    { return volume.WorldId == source.WorldId && volume.EntityKey == source.EntityKey; });
                const bool created = found == Volumes.end();
                if (created)
                    found = Volumes.emplace(found);
                VolumeRuntime& volume = *found;

                RuntimeVirtualTextureDesc desired = source.Desc;
                desired.FramesInFlight = framesInFlight;
                const bool descChanged = created || !SameDesc(volume.Desc, desired);
                if (descChanged)
                {
                    ReleaseVolumeGpu(volume);
                    volume.Desc = desired;
                    volume.Cache.reset();
                    if (desired.IsValid())
                        volume.Cache = std::make_unique<RuntimeVirtualTexturePageCache>(desired);
                }

                bool bindingChanged = created || volume.WeightGuid != source.WeightGuid ||
                    volume.WeightRevision != source.WeightRevision ||
                    volume.Inputs.WeightMap != source.WeightMap;
                for (uint32 layer = 0u; layer < kRuntimeVirtualTextureMaxLayers; ++layer)
                {
                    bindingChanged = bindingChanged || volume.LayerGuids[layer] != source.LayerGuids[layer] ||
                        volume.LayerRevisions[layer] != source.LayerRevisions[layer] ||
                        volume.Inputs.Layers[layer] != source.Layers[layer] ||
                        !SameLayerConfig(volume.Inputs.LayerConfigs[layer], source.LayerConfigs[layer]);
                }
                if (!descChanged && bindingChanged && volume.Cache)
                    volume.Cache->InvalidateAll();

                volume.WorldId = source.WorldId;
                volume.EntityKey = source.EntityKey;
                volume.Inputs.Layers = source.Layers;
                volume.Inputs.WeightMap = source.WeightMap;
                volume.Inputs.LayerConfigs = source.LayerConfigs;
                volume.LayerGuids = source.LayerGuids;
                volume.LayerRevisions = source.LayerRevisions;
                volume.WeightGuid = source.WeightGuid;
                volume.WeightRevision = source.WeightRevision;
                volume.SourcesReady = source.SourcesReady && volume.Cache && volume.Cache->IsValid() &&
                    volume.Desc.IsValid();
                volume.Valid = false;

                if (volume.SourcesReady)
                    EnsureProjector();
                if (volume.SourcesReady && ProjectorReady && !volume.GpuReady && !volume.GpuAttempted)
                {
                    if (!volume.Gpu)
                        volume.Gpu = std::make_unique<RuntimeVirtualTextureGpuCache>();
                    volume.GpuAttempted = true;
                    volume.GpuReady = volume.Gpu->Initialize(*Device, volume.Desc);
                }
                volume.Valid = volume.SourcesReady && volume.GpuReady && volume.Cache &&
                    volume.Cache->IsValid() && ProjectorReady;
            }
        }

        std::erase_if(Volumes, [&](VolumeRuntime& volume)
        {
            const bool keep = std::any_of(seen.begin(), seen.end(), [&](const auto& key)
            { return key.first == volume.WorldId && key.second == volume.EntityKey; });
            if (!keep)
                ReleaseVolumeGpu(volume);
            return !keep;
        });
    }

    VolumeRuntime* SelectVolume(Rendering::ViewId viewId, RenderServices& services)
    {
        const Rendering::ViewDesc* view = services.Views().FindViewDesc(viewId);
        if (!view || !view->DrawsWorld() || Volumes.empty())
        {
            return nullptr;
        }
        const Rendering::CameraData camera = services.Views().ResolveCameraData(viewId);
        const Rendering::CameraRanges ranges = services.Views().ResolveCameraRanges(viewId);
        const Mathematics::Vector3 eye(camera.cameraPos.x, camera.cameraPos.y, camera.cameraPos.z);
        std::array<Mathematics::Vector4, 6> planes{};
        Rendering::ExtractFrustumPlanes(camera.viewProj, planes.data());
        VolumeRuntime* best = nullptr;
        float bestDistance = std::numeric_limits<float>::max();
        for (VolumeRuntime& volume : Volumes)
        {
            if (!volume.Valid || !volume.SourcesReady || !volume.GpuReady || !volume.Cache)
                continue;
            if (!view->DrawsWorldId(volume.WorldId) ||
                !Rendering::TestAabbFrustum(volume.Desc.WorldMin, volume.Desc.WorldMax, planes.data()))
                continue;
            const float distance = DistanceSquaredToBounds(eye, volume.Desc.WorldMin, volume.Desc.WorldMax);
            if (ranges.CullingRange > 0.0f && distance > ranges.CullingRange * ranges.CullingRange)
                continue;
            if (!best || distance < bestDistance ||
                (distance == bestDistance && (volume.EntityKey < best->EntityKey ||
                    (volume.EntityKey == best->EntityKey && volume.WorldId < best->WorldId))))
            {
                best = &volume;
                bestDistance = distance;
            }
        }
        return best;
    }

    bool Acquire(Rendering::RenderGraph::RGFrame& frame, Rendering::ViewId viewId,
                 RenderServices& services, RuntimeVirtualTextureViewBinding& out)
    {
        if (!Device)
            Initialize(services.GetDevice());
        if (!Device)
            return false;
        PollCompleted(false, nullptr);
        VolumeRuntime* selected = SelectVolume(viewId, services);
        if (!selected || !selected->Valid || !selected->GpuReady || !selected->Gpu || !selected->Cache)
            return false;
        RuntimeVirtualTextureGpuCache& gpu = *selected->Gpu;

        if (selected->LastSyncedFrameIndex != frame.FrameIndex() || selected->LastSyncedFrame != &frame)
        {
            RuntimeVirtualTextureGpuTableSlice slice{};
            uint32 version = ++selected->TableVersion;
            if (version == 0u)
                version = ++selected->TableVersion;
            if (!gpu.SyncPageTable(*Device, Device->GetFrameIndex(), *selected->Cache, version, slice) ||
                !slice.Buffer.IsValid() || slice.ByteSize == 0u)
                return false;
            auto& use = selected->Uses.emplace_back();
            use.Frame = &frame;
            const auto slots = selected->Cache->Slots();
            for (uint32 layer = 0u; layer < static_cast<uint32>(slots.size()); ++layer)
            {
                if (slots[layer].Published())
                    use.Layers.push_back(layer);
            }
            RecomputePins(*selected);
            selected->LastSyncedFrameIndex = frame.FrameIndex();
            selected->LastSyncedFrame = &frame;
            selected->SyncedSlice = slice;
        }

        const RuntimeVirtualTextureGpuTableSlice& slice = selected->SyncedSlice;
        const uint64 totalRingBytes = static_cast<uint64>(gpu.RingSlotWords()) * gpu.RingSlotCount() * sizeof(uint32);
        const Rendering::RenderGraph::RGTexture cacheTexture = frame.ImportExternalTexture(
            "RuntimeVirtualTexture.Cache", gpu.Texture(), Rendering::ResourceState::UnorderedAccess,
            Rendering::TextureFormat::RGBA8_UNORM, 1u, gpu.PhysicalPages());
        const Rendering::RenderGraph::RGBuffer tableBuffer = frame.ImportExternalBuffer(
            "RuntimeVirtualTexture.PageTable", slice.Buffer, totalRingBytes);
        if (!cacheTexture.IsValid() || !tableBuffer.IsValid())
            return false;
        frame.MarkOutput(cacheTexture, Rendering::RenderGraph::RGImageLayout::General);

        out = {};
        out.CacheTexture = cacheTexture;
        out.PageTable = tableBuffer;
        out.CacheHandle = gpu.Texture();
        out.CacheArrayView = gpu.ArrayView();
        out.Sampler = gpu.LinearClampSampler();
        out.TableBuffer = slice.Buffer;
        out.TableByteOffset = slice.ByteOffset;
        out.TableByteSize = slice.ByteSize;
        out.PhysicalLayers = gpu.PhysicalPages();
        out.WorldId = selected->WorldId;
        out.VolumeEntityKey = selected->EntityKey;
        out.Projection = static_cast<RuntimeVirtualTextureProjection>(selected->Desc.Projection);
        return out.IsValid();
    }

    void Declare(Rendering::RenderGraph::RGFrame& frame, RenderServices& services)
    {
        if (!Device)
            Initialize(services.GetDevice());
        if (!Device)
            return;
        PollCompleted(false, nullptr);
        Reconcile();
        ++Sequence;

        if (Volumes.empty())
            return;
        for (auto& volume : Volumes)
            volume.ViewCount = 0u;
        std::vector<VolumeRuntime*> active{};
        for (const Rendering::ViewDesc& view : services.Views().GetViews())
        {
            if (VolumeRuntime* selected = SelectVolume(view.id, services))
            {
                if (selected->ViewCount == 0u)
                    active.push_back(selected);
                if (selected->ViewCount == selected->Views.size())
                    selected->Views.push_back(std::make_unique<FeedbackView>());
                auto& feedback = *selected->Views[selected->ViewCount++];
                const auto camera = services.Views().ResolveCameraData(view.id);
                feedback.Stamp = {view.id, Sequence, camera.cameraPos,
                                  {camera.view[0][2], camera.view[1][2], camera.view[2][2]},
                                  {camera.view[0][1], camera.view[1][1], camera.view[2][1]},
                                  {camera.proj[0][0], camera.proj[1][1]}};
                feedback.UseDepth = feedback.Depth.Update(*Device, selected->Cache->Mapping(), feedback.Stamp);
                if (!feedback.UseDepth)
                    feedback.Camera.Update(selected->Cache->Mapping(), camera,
                                           services.Views().GetViewWorldViewportHeight(view.id),
                                           services.Views().ResolveCameraRanges(view.id).CullingRange);
            }
        }
        std::sort(active.begin(), active.end(), [](const VolumeRuntime* a, const VolumeRuntime* b)
        {
            if (a->WorldId != b->WorldId)
                return a->WorldId < b->WorldId;
            return a->EntityKey < b->EntityKey;
        });
        // Rotate the first claim on the shared dispatch budget between active volumes.
        if (active.size() > 1u)
            std::rotate(active.begin(), active.begin() + frame.FrameIndex() % active.size(), active.end());

        uint32 remaining = kProjectionPagesPerFrame;
        for (VolumeRuntime* selected : active)
        {
            VolumeRuntime& volume = *selected;
            volume.CollectDemand();
            std::vector<RuntimeVirtualTexturePageRequest> pages;
            pages.reserve(remaining);
            remaining -= volume.Cache->RequestPages(volume.Demand, static_cast<uint32>(frame.FrameIndex()),
                                                     remaining, pages);
            if (pages.empty())
                continue;

            RuntimeVirtualTextureGpuCache& gpu = *volume.Gpu;
            const Rendering::RenderGraph::RGTexture cacheTexture = frame.ImportExternalTexture(
                "RuntimeVirtualTexture.Cache", gpu.Texture(), Rendering::ResourceState::UnorderedAccess,
                Rendering::TextureFormat::RGBA8_UNORM, 1u, gpu.PhysicalPages());
            if (!cacheTexture.IsValid())
                continue;

            auto batch = std::make_shared<ProjectionBatch>();
            batch->Frame = &frame;
            batch->Pages.reserve(pages.size());
            for (const RuntimeVirtualTexturePageRequest& request : pages)
                batch->Pages.push_back(PendingProjectionPage{request, false});
            volume.Batches.push_back(batch);
            RecomputePins(volume);

            RuntimeVirtualTextureProjector* projector = &Projector;
            Rendering::IDevice* device = Device;
            RuntimeVirtualTextureGpuCache* cache = &gpu;
            const RuntimeVirtualTextureProjectionInputs inputs = volume.Inputs;
            const Rendering::RenderGraph::RGPass pass = frame.AddPass(
                "RuntimeVirtualTexture.Project", Rendering::PassPhase::kEarlySetup,
                [cacheTexture](Rendering::RenderGraph::RGPassBuilder& builder)
                {
                    builder.Write(cacheTexture, Rendering::RenderGraph::RGTextureWrite::Storage);
                    builder.PreventCulling();
                },
                [projector, device, cache, inputs, batch](Rendering::RenderGraph::RGContext& context)
                {
                    if (!context.Cmd || !projector || !device || !cache)
                        return;
                    for (PendingProjectionPage& page : batch->Pages)
                    {
                        if (projector->RecordProjection(*device, *context.Cmd, *cache, page.Request, inputs))
                            page.Recorded = true;
                    }
                });
            if (!pass.IsValid())
            {
                std::erase(volume.Batches, batch);
                RecomputePins(volume);
                continue;
            }
            frame.MarkOutput(cacheTexture, Rendering::RenderGraph::RGImageLayout::General);
        }
    }

    void OnSubmitted(Rendering::RenderGraph::RGFrame& frame,
                     const Rendering::IDevice::GpuSyncToken& token)
    {
        const bool noGpuWork = frame.Stats().SubmissionsMade == 0u;
        for (VolumeRuntime& volume : Volumes)
        {
            for (auto& view : volume.Views)
                view->Depth.Ring.OnFrameSubmitted(frame, token);
            for (const auto& batch : volume.Batches)
            {
                if (batch->Frame != &frame || batch->Submitted)
                    continue;
                batch->Submit(token, noGpuWork);
            }
            for (auto& use : volume.Uses)
            {
                if (use.Frame != &frame || use.Submitted)
                    continue;
                use.Submit(token, noGpuWork);
            }
        }
    }

    void OnAborted(Rendering::RenderGraph::RGFrame& frame)
    {
        for (VolumeRuntime& volume : Volumes)
        {
            for (auto& view : volume.Views)
                view->Depth.Ring.CancelUnsubmitted(frame);
            std::erase_if(volume.Batches, [&](const std::shared_ptr<ProjectionBatch>& batch)
            { return batch->Frame == &frame; });
            std::erase_if(volume.Uses, [&](const TableUse& use)
            { return use.Frame == &frame; });
            RecomputePins(volume);
        }
    }

    void OnRetired(Rendering::RenderGraph::RGFrame& frame)
    {
        frame.WaitForPendingWork();
        for (auto& volume : Volumes)
            for (auto& view : volume.Views)
                view->Depth.Ring.OnFrameStreamRetired(frame);
        PollCompleted(true, &frame);
    }

    void OnDeviceRebuilt(Rendering::IDevice* device)
    {
        DepthPipeline.Release(nullptr);
        Projector.Release(nullptr);
        ProjectorReady = false;
        ProjectorAttempted = false;
        Device = device;
        for (VolumeRuntime& volume : Volumes)
        {
            volume.ReleaseViews(nullptr);
            if (volume.Gpu)
                volume.Gpu->ForgetHandlesForDeviceRebuild();
            volume.GpuReady = false;
            volume.GpuAttempted = false;
            volume.Batches.clear();
            volume.Uses.clear();
            volume.LastSyncedFrameIndex = std::numeric_limits<uint64_t>::max();
            volume.LastSyncedFrame = nullptr;
            volume.SyncedSlice = {};
            if (volume.Cache)
            {
                volume.Cache->InvalidateAll();
                for (uint32 layer = 0u; layer < volume.Cache->PhysicalPages(); ++layer)
                    volume.Cache->SetPagePinned(layer, false);
            }
        }
    }
};

RuntimeVirtualTextureFeature::RuntimeVirtualTextureFeature() : m_Impl(std::make_unique<Impl>()) {}

RuntimeVirtualTextureFeature::~RuntimeVirtualTextureFeature()
{
    if (m_Impl->Device)
        m_Impl->ReleaseResources(m_Impl->Device);
    m_Impl->Device = nullptr;
}

void RuntimeVirtualTextureFeature::Initialize(Rendering::IDevice* device)
{
    m_Impl->Initialize(device);
}

void RuntimeVirtualTextureFeature::ExtractVolumes(ECS::World& world, TextureService& textures, uint64_t worldId)
{
    std::vector<RuntimeVirtualTextureVolumeSource> sources{};
    RuntimeVirtualTextureVolumeResolver::Extract(world, textures, worldId, sources);
    std::lock_guard lock(m_Impl->AuthoredMutex);
    if (sources.empty())
        m_Impl->Authored.Erase(worldId);
    else
        m_Impl->Authored.InsertOrAssign(worldId, std::move(sources));
}

bool RuntimeVirtualTextureFeature::AcquireViewResources(Rendering::RenderGraph::RGFrame& frame,
                                                        Rendering::ViewId viewId,
                                                        RenderServices& services,
                                                        RuntimeVirtualTextureViewBinding& out)
{
    return m_Impl->Acquire(frame, viewId, services, out);
}

void RuntimeVirtualTextureFeature::RecordDepthFeedback(Rendering::RenderGraph::RGFrame& frame,
                                                        Rendering::ViewId viewId, RenderServices& services,
                                                        Rendering::RenderGraph::RGTexture depth)
{
    for (auto& volume : m_Impl->Volumes)
    {
        for (size_t i = 0; i < volume.ViewCount; ++i)
        {
            auto& view = *volume.Views[i];
            if (view.Stamp.View != viewId)
                continue;
            const bool refresh = !view.UseDepth || view.Depth.NeedsRefresh(volume.Cache->Mapping(), view.Stamp);
            static const bool trace = Platform::EnvironmentSwitchEnabled("GE_FRAME_TRACE", false);
            if (trace)
                Logger::Log::Debug("[FrameTrace] RVT view={} depth={} refresh={} pages={}",
                                   viewId, view.UseDepth, refresh, view.Pages().size());
            if (!refresh)
                return;
            m_Impl->DepthPipeline.Record(*m_Impl->Device, frame, depth, services.Views().ResolveCameraData(viewId),
                                         volume.Cache->Mapping(), view.Depth, view.Stamp);
            return;
        }
    }
}

void RuntimeVirtualTextureFeature::DeclareFrameStage(Rendering::RenderGraph::RGFrame& frame, RenderServices& services)
{
    m_Impl->Declare(frame, services);
}

void RuntimeVirtualTextureFeature::OnFrameSubmittedRG(Rendering::RenderGraph::RGFrame& frame,
                                                       const Rendering::IDevice::GpuSyncToken& token)
{
    m_Impl->OnSubmitted(frame, token);
}

void RuntimeVirtualTextureFeature::OnFrameAbortedRG(Rendering::RenderGraph::RGFrame& frame)
{
    m_Impl->OnAborted(frame);
}

void RuntimeVirtualTextureFeature::OnFrameStreamRetiredRG(Rendering::RenderGraph::RGFrame& frame)
{
    m_Impl->OnRetired(frame);
}

void RuntimeVirtualTextureFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    m_Impl->OnDeviceRebuilt(device);
}

} // namespace GameEngine::Engine::Renderer
