#include "Engine/Rendering/VirtualShadows/VirtualShadowRenderFeature.h"

#include "Engine/Rendering/ClusterLOD/ClusterLODFeature.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShade.h"
#include "Engine/Rendering/DepthDrawRecorder.h"
#include "Engine/Rendering/FeatureDeclareContext.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkinPaletteAtlas.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowFeedback.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowPageCache.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowSoftwareRaster.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowSunMask.h"
#include "Logger/Logger.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Passes/NextGenRenderOptions.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;
struct VirtualShadowRenderFeature::MinMaxState
{
    Rendering::ComputePipelineId Pipeline;
    Rendering::DescriptorSetLayoutDesc Layout;
    Rendering::ShaderMeta Meta;
    Rendering::SamplerHandle Sampler;
    bool LoggedFailure = false;
};

struct VirtualShadowRenderFeature::PreparedPage
{
    VirtualShadowPageWork Work;
    uint32_t TableIndex = 0;
    PreparedDepthOnlyPass* Prepared = nullptr;
    DepthProducerState Producer;
    uint32_t ViewportX = 0;
    uint32_t ViewportY = 0;
    bool Render = false;
    bool Recorded = false;
};

namespace
{

std::optional<Rendering::CameraData> PageCamera(const VirtualShadowFeedbackProjection& projection,
    const VirtualShadowPage& page, const Rendering::CameraData& camera)
{
    Rendering::CameraData result = camera;
    if (projection.DirectionalGrid)
    {
        const Mathematics::Vector3Int sector{camera.renderOriginSector[0], camera.renderOriginSector[1],
            camera.renderOriginSector[2]};
        result.viewProj = VirtualShadowDirectionalPageMatrix(*projection.DirectionalGrid, page,
                                                            Mathematics::Vector3Int{});
        result.viewProjRel = VirtualShadowDirectionalPageMatrix(*projection.DirectionalGrid, page, sector);
        return result;
    }
    const uint32_t side = projection.PagesPerAxis >> page.Mip;
    const auto x = static_cast<uint32_t>(page.X - projection.BasePage.X);
    const auto y = static_cast<uint32_t>(page.Y - projection.BasePage.Y);
    const auto projected = CropVirtualShadowProjection(camera.proj, side, x, y);
    const auto world = CropVirtualShadowProjection(camera.viewProj, side, x, y);
    const auto relative = CropVirtualShadowProjection(camera.viewProjRel, side, x, y);
    if (!projected || !world || !relative)
        return std::nullopt;
    result.proj = *projected;
    result.viewProj = *world;
    result.viewProjRel = *relative;
    return result;
}

DepthPassType PagePassType(VirtualShadowLight family)
{
    switch (family)
    {
    case VirtualShadowLight::Directional: return DepthPassType::ShadowCascade;
    case VirtualShadowLight::Spot: return DepthPassType::SpotShadow;
    case VirtualShadowLight::Point: return DepthPassType::PointShadow;
    }
    return DepthPassType::Count;
}
} // namespace

bool VirtualShadowRenderFeature::PreparePageTable(RenderGraph::RGPrepareContext& context,
    const RasterPlan& plan, Rendering::ViewId view, std::span<PreparedPage> pages,
    std::span<uint32_t> words, RenderServices& services)
{
    std::fill(words.begin(), words.end(), kUnmappedShadowPage);
    for (auto& page : pages)
    {
        page.Recorded = false;
        page.Producer = {};
    }
    auto depth = context;
    if (!depth.IsFor(plan.For) || !depth.UseDepthTarget(plan.Atlas, 1u))
        return false;
    const auto inputs = services.MakeDepthDrawServices();
    // A cached page does not draw. Its producer is the same for every cached page of its pass type,
    // so one preparation of each pass type serves them all.
    std::array<std::optional<DepthProducerState>, kVirtualShadowLightFamilies> cachedProducers;
    for (auto& page : pages)
    {
        if (page.Render && !IsCurrentPage(view, plan, page.Work))
            return false;
        auto& shared = cachedProducers[static_cast<size_t>(page.Work.Page.Family)];
        if (!page.Render && shared)
        {
            page.Producer = *shared;
        }
        else
        {
            assert(page.Prepared && "a rendered page and the first cached page of each family have a prepared pass");
            if (!PrepareDepthOnlyPass(depth, *page.Prepared, inputs))
                return false;
            page.Producer = GetPreparedDepthProducerState(*page.Prepared, CascadeCasters::All);
            if (!page.Render)
                shared = page.Producer;
        }
        if (!page.Render && ValidatePage(view, plan, page.Work, page.Producer))
            words[page.TableIndex] = page.Work.Tile;
    }
    // A refreshed tile already holds its page, and its depth pass records when the preparation succeeds.
    // The lighting reads the atlas after that pass, so the page does not fall to a coarser level while it draws.
    for (const auto& page : pages)
    {
        if (page.Render && page.Work.Refresh && page.Producer.Complete)
            words[page.TableIndex] = page.Work.Tile;
    }
    return true;
}

namespace
{
constexpr const char* kMinMaxShader = "Shaders/virtual_shadow_tile_minmax.shaderpkg";
constexpr uint32_t kMinMaxCellsPerAxis = kVirtualShadowPageTexels / 16u;
} // namespace

bool VirtualShadowRenderFeature::EnsureMinMaxPipeline()
{
    if (!m_Device)
        return false;
    if (!m_MinMax)
        m_MinMax = std::make_shared<MinMaxState>();
    if (!m_MinMax->Pipeline.IsValid())
    {
        Rendering::ShaderPackage package{};
        std::string error;
        if (!Rendering::LoadShaderPkg(kMinMaxShader, m_Device->PreferredShaderSource(), package, &error))
        {
            if (!m_MinMax->LoggedFailure)
                Logger::Log::Warning("VirtualShadowDepthMinMax: {}", error);
            m_MinMax->LoggedFailure = true;
            return false;
        }
        auto stage = package.stageBytes.find("cs");
        if (stage == package.stageBytes.end() || stage->second.empty())
            return false;
        m_MinMax->Meta = std::move(package.meta);
        Rendering::ComputePipelineDesc desc{};
        desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(stage->second));
        desc.DebugName = "VirtualShadowDepthMinMax";
        if (!Rendering::MaterialHelper::ApplyShaderMetaToComputeDesc(
                *m_Device, m_MinMax->Meta, desc, Rendering::MaterialBuilder::MergeMode::Auto, {false, 0},
                [this](uint32_t set, Rendering::DescriptorSetLayoutDesc& layout)
                {
                    if (set == 0)
                        m_MinMax->Layout = layout;
                },
                &error))
        {
            if (!m_MinMax->LoggedFailure)
                Logger::Log::Error("VirtualShadowDepthMinMax: {}", error);
            m_MinMax->LoggedFailure = true;
            return false;
        }
        m_MinMax->Pipeline = m_Device->InternComputePipeline(std::move(desc));
    }
    if (!m_MinMax->Pipeline.IsValid())
        return false;
    if (!m_MinMax->Sampler.IsValid())
        m_MinMax->Sampler = m_Device->CreateSampler(Rendering::SamplerDesc::PointClamp("VirtualShadowDepthMinMax"));
    return m_MinMax->Sampler.IsValid();
}

void VirtualShadowRenderFeature::RequestPipelinesAhead()
{
    if (!m_Device || !IsEnabled())
        return;
    if (EnsureMinMaxPipeline() && m_MinMax && m_MinMax->Pipeline.IsValid())
        m_Device->RequestComputePipeline(m_MinMax->Pipeline);
    constexpr uint32_t kMaskUsage =
        static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess) |
        static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource);
    if (m_Device->IsTextureFormatSupported(Rendering::TextureFormat::R32_UINT, kMaskUsage))
    {
        if (!m_SunMask)
            m_SunMask = std::make_unique<VirtualShadowSunMask>(m_Device);
        m_SunMask->RequestPipelineAhead();
    }
    if (m_SoftwareRaster && m_SoftwareRaster->IsInitialized())
        m_SoftwareRaster->RequestPipelinesAhead();
}

void VirtualShadowRenderFeature::ResetMinMax(bool destroyDeviceResources)
{
    if (destroyDeviceResources && m_Device && m_MinMax && m_MinMax->Sampler.IsValid())
        m_Device->DestroySampler(m_MinMax->Sampler);
    m_MinMax.reset();
}

RenderGraph::RGBuffer VirtualShadowRenderFeature::DeclarePages(RenderGraph::RGFrame& frame,
    RenderServices& services, const FeatureDeclareContext& context, const RasterPlan& plan,
    const VirtualShadowFeedbackLayout& layout, std::span<const Rendering::CameraData> cameras)
{
    if (!plan.For.IsFor(frame) || !context.For.IsFor(frame) || context.WorldAlreadyDeclared ||
        !plan.Atlas.IsValid() || !context.DrawStreamOrdering.IsValid() ||
        (context.HasPendingSkinnedInstances && !context.SkinPaletteAtlas.IsValid()) ||
        cameras.empty() || cameras.size() != layout.Projections.size() ||
        !MatchesLayout(context.View, plan, layout) || layout.WordCount == 0)
        return {};

    const size_t entryCount = static_cast<size_t>(layout.WordCount) * 32;
    const size_t bytes = entryCount * sizeof(uint32_t);
    const auto staging = frame.AllocUpload(bytes);
    if (!staging.Valid())
        return {};
    auto* words = static_cast<uint32_t*>(staging.Ptr);
    std::fill_n(words, entryCount, kUnmappedShadowPage);

    struct PageCandidate
    {
        const VirtualShadowPageWork* Work = nullptr;
        uint32_t Bit = 0;
        size_t Projection = 0;
        DepthPassType PassType = DepthPassType::Count;
        Rendering::CameraData Camera;
    };
    std::vector<PageCandidate> candidates;
    candidates.reserve(plan.Work.size());
    std::vector<RenderServices::LateShadowSlice> slices;
    slices.reserve(kVirtualShadowPageRenderBudget);
    for (const auto& work : plan.Work)
    {
        if (work.Tile == kUnmappedShadowPage || (work.NeedsRender && slices.size() == kVirtualShadowPageRenderBudget))
            continue;
        size_t index = 0;
        std::optional<uint32_t> bit;
        for (; index < layout.Projections.size(); ++index)
        {
            bit = FindVirtualShadowFeedbackBit(layout.Projections[index], work.Page);
            if (bit)
                break;
        }
        if (!bit || *bit >= entryCount)
            continue;
        const auto passType = PagePassType(work.Page.Family);
        if (passType == DepthPassType::Count || HasProducerDepthCommands(services.Views(), context.View, passType))
            continue;
        const auto pageCamera = PageCamera(layout.Projections[index], work.Page, cameras[index]);
        if (!pageCamera)
            continue;
        if (work.NeedsRender)
        {
            const uint8_t pageLod = work.Page.Family == VirtualShadowLight::Directional
                ? static_cast<uint8_t>(std::min<uint32_t>(work.Page.Projection, 3u))
                : static_cast<uint8_t>(std::min<uint32_t>(work.Page.Mip, 3u));
            slices.push_back({static_cast<uint8_t>(kVirtualShadowPageCullingIndexBase + slices.size()),
                              VirtualShadowPageCasterPlanes(pageCamera->viewProjRel, work.Page.Family),
                              pageLod});
        }
        candidates.push_back({&work, *bit, index, passType, *pageCamera});
    }

    // A rendered page draws only the casters that its own slice culls in. Without the slices
    // the pages stay dirty and render in a later frame.
    const auto& sector = cameras.front().renderOriginSector;
    const auto pageOrdering = slices.empty() ? RenderGraph::RGBuffer{} :
        services.ScheduleLateShadowSlices(frame, context.View, Mathematics::Vector3Int{sector[0], sector[1], sector[2]},
                                          slices);

    const size_t dirtyCount = pageOrdering.IsValid()
        ? static_cast<size_t>(std::ranges::count_if(candidates, [](const PageCandidate& candidate) {
              return candidate.Work->NeedsRender;
          }))
        : 0u;
    constexpr uint32_t kBatchColumns = 8u;
    uint32_t batchCols = 1u;
    RenderGraph::RGTexture scratch{};
    if (dirtyCount >= 2u)
    {
        batchCols = std::min(static_cast<uint32_t>(dirtyCount), kBatchColumns);
        const uint32_t batchRows = (static_cast<uint32_t>(dirtyCount) + batchCols - 1u) / batchCols;
        Rendering::TextureDesc scratchDesc{};
        scratchDesc.width = batchCols * kVirtualShadowPageTexels;
        scratchDesc.height = batchRows * kVirtualShadowPageTexels;
        scratchDesc.arrayLayers = 1u;
        scratchDesc.depth = 1u;
        scratchDesc.mipLevels = 1u;
        scratchDesc.sampleCount = 1u;
        scratchDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        scratchDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
                                                  Rendering::TextureUsage::TransferSrc);
        const std::string scratchName = "VirtualShadowDepthScratch.View" + std::to_string(context.View);
        scratchDesc.debugName = scratchName.c_str();
        scratch = frame.CreateTexture(scratchName.c_str(), scratchDesc);
    }
    const bool batched = dirtyCount >= 2u && scratch.IsValid();

    auto* pages = frame.AllocatePassData<std::vector<PreparedPage>>();
    pages->reserve(candidates.size());
    uint32_t slice = 0;
    uint32_t dirtySlot = 0;
    // A cached page does not draw: PreparePageTable gives it the producer of the first cached page of its family.
    // So only rendered pages and that first cached page need a prepared pass.
    std::array<bool, kVirtualShadowLightFamilies> cachedFamilyPrepared{};
    for (const auto& candidate : candidates)
    {
        const auto& work = *candidate.Work;
        const uint8_t casterSlice = work.NeedsRender
            ? static_cast<uint8_t>(kVirtualShadowPageCullingIndexBase + slice++) : kVirtualShadowCasterCullingIndex;
        if (work.NeedsRender && !pageOrdering.IsValid())
            continue;
        if (!work.NeedsRender)
        {
            auto& familyPrepared = cachedFamilyPrepared[static_cast<size_t>(work.Page.Family)];
            if (familyPrepared)
            {
                pages->push_back({work, candidate.Bit, nullptr, {}, 0u, 0u, false, false});
                continue;
            }
            familyPrepared = true;
        }
        const auto camera = frame.AllocUpload<Rendering::CameraData>();
        if (!camera.Valid())
            return {};
        *camera.Ptr = candidate.Camera;

        uint32_t viewportX = 0u;
        uint32_t viewportY = 0u;
        if (batched && work.NeedsRender)
        {
            viewportX = (dirtySlot % batchCols) * kVirtualShadowPageTexels;
            viewportY = (dirtySlot / batchCols) * kVirtualShadowPageTexels;
            ++dirtySlot;
        }

        DepthOnlyPassParamsRG parameters{};
        parameters.ViewId = context.View;
        parameters.PassType = candidate.PassType;
        parameters.CascadeIndex = static_cast<uint32_t>(candidate.Projection);
        parameters.VirtualPageTile = work.Tile;
        parameters.VirtualCasterSlice = casterSlice;
        parameters.VirtualFrame = context.For;
        parameters.VirtualCasterOrdering = work.NeedsRender ? pageOrdering : context.DrawStreamOrdering;
        parameters.Casters = CascadeCasters::All;
        parameters.Phase = Rendering::GPUDrawStreamBuilder::SlicePhase::A;
        parameters.DepthBiasEnable = true;
        parameters.DepthClampEnable = work.Page.Family == VirtualShadowLight::Directional;
        parameters.RasterizationSamples = 1;
        parameters.ViewportX = viewportX;
        parameters.ViewportY = viewportY;
        parameters.ViewportWidth = parameters.ViewportHeight = kVirtualShadowPageTexels;
        parameters.Resources = services.BuildShadowPassResources(context.Seam, frame, context.View,
                                                                  camera.Buffer, camera.Offset);
        auto* prepared = AllocatePreparedDepthOnlyPass(frame, std::move(parameters));
        pages->push_back({work, candidate.Bit, prepared, {}, viewportX, viewportY, work.NeedsRender, false});
    }

    Rendering::BufferDesc descriptor{};
    descriptor.size = bytes;
    descriptor.stride = sizeof(uint32_t);
    descriptor.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferDst);
    descriptor.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
    const std::string name = "VirtualShadowPageTable.View" + std::to_string(context.View);
    descriptor.debugName = name.c_str();
    // A lighting pass binds the table when it is declared, so the table needs a physical buffer then.
    // The upload pass writes all rows in each frame, so the old content is not read.
    const auto table = frame.ImportPersistentBuffer(name.c_str(), descriptor);
    if (!table.IsValid())
        return {};
    frame.MarkOutput(table);

    auto* servicesPointer = &services;
    const auto view = context.View;
    const auto ordering = context.DrawStreamOrdering;
    const auto skin = context.SkinPaletteAtlas;
    auto* ready = frame.AllocatePassData<bool>(false);
    const std::string uploadName = "UploadVirtualShadowPageTable.View" + std::to_string(view);
    frame.AddPass(uploadName.c_str(), Rendering::PassPhase::kEarlySetup,
        [this, pages, words, entryCount, table, plan, view, ordering, skin, servicesPointer, ready]
        (RenderGraph::RGPassBuilder& builder)
        {
            builder.Read(ordering, RenderGraph::RGBufferRead::Indirect);
            builder.Read(plan.Atlas);
            if (skin.IsValid())
                builder.Read(skin);
            builder.Write(table, RenderGraph::RGBufferWrite::CopyDst);
            builder.Prepare([this, pages, words, entryCount, plan, view, servicesPointer, ready]
            (RenderGraph::RGPrepareContext& preparation)
            {
                *ready = false;
                *ready = PreparePageTable(preparation, plan, view, *pages,
                                         std::span<uint32_t>(words, entryCount), *servicesPointer);
                return *ready;
            });
        },
        [table, staging, bytes](RenderGraph::RGContext& recording)
        {
            const auto destination = recording.GetBuffer(table);
            if (recording.Cmd && destination.IsValid())
                recording.Cmd->CopyBuffer(staging.Buffer, destination, bytes, staging.Offset, 0);
        });

    std::vector<uint32_t> dirtyTiles;
    dirtyTiles.reserve(pages->size());
    auto* dirtyPages = frame.AllocatePassData<std::vector<PreparedPage*>>();
    dirtyPages->reserve(pages->size());
    for (auto& page : *pages)
    {
        if (!page.Render)
            continue;
        dirtyTiles.push_back(page.Work.Tile);
        dirtyPages->push_back(&page);
    }

    if (batched && dirtyPages->size() >= 2u)
    {
        const std::string batchName = "VirtualShadowDepth.View" + std::to_string(view) + ".Batch";
        frame.AddPass(batchName.c_str(), Rendering::PassPhase::kEarlySetup,
            [scratch, pageOrdering, skin](RenderGraph::RGPassBuilder& builder)
            {
                builder.Read(pageOrdering, RenderGraph::RGBufferRead::Indirect);
                if (skin.IsValid())
                    builder.Read(skin);
                builder.RecordInSecondary();
                RenderGraph::RGAttachmentOps operations{};
                operations.Load = RenderGraph::RGLoadOp::Clear;
                operations.Store = RenderGraph::RGStoreOp::Store;
                operations.Clear.Depth = Rendering::ReverseZ::kClearFar;
                builder.AttachDepth(scratch, operations, RenderGraph::RGDepthAccess::ReadWrite);
            },
            [dirtyPages, ready](RenderGraph::RGContext& recording)
            {
                if (!*ready || !recording.Cmd)
                    return;
                for (PreparedPage* packet : *dirtyPages)
                {
                    if (!packet->Producer.Complete)
                        continue;
                    RecordPreparedDepthOnlyPass(recording, *packet->Prepared);
                    packet->Recorded = true;
                }
            });

        auto* copied = frame.AllocatePassData<bool>(false);
        const std::string copyName = "VirtualShadowDepth.View" + std::to_string(view) + ".CopyToAtlas";
        frame.AddPass(copyName.c_str(), Rendering::PassPhase::kEarlySetup,
            [this, scratch, plan, dirtyPages, view, ready, copied](RenderGraph::RGPassBuilder& builder)
            {
                builder.Read(scratch, RenderGraph::RGTextureRead::CopySrc);
                for (const PreparedPage* packet : *dirtyPages)
                {
                    builder.Write(plan.Atlas, RenderGraph::RGTextureWrite::CopyDst,
                        RenderGraph::RGRange{.BaseLayer = packet->Work.Tile, .LayerCount = 1});
                }
                builder.OnSubmitted([this, dirtyPages, plan, view, ready, copied]
                {
                    for (const PreparedPage* packet : *dirtyPages)
                        CertifyPage(view, plan, packet->Work, packet->Producer,
                                    packet->Recorded && *copied && *ready);
                });
            },
            [scratch, plan, dirtyPages, ready, copied](RenderGraph::RGContext& recording)
            {
                if (!*ready || !recording.Cmd)
                    return;
                const auto src = recording.GetTexture(scratch);
                const auto dst = recording.GetTexture(plan.Atlas);
                if (!src.IsValid() || !dst.IsValid())
                    return;
                std::vector<Rendering::TextureRegionCopy> regions;
                regions.reserve(dirtyPages->size());
                for (const PreparedPage* packet : *dirtyPages)
                {
                    if (!packet->Recorded)
                        continue;
                    regions.push_back({0u, packet->ViewportX, packet->ViewportY, packet->Work.Tile, 0u, 0u,
                                       kVirtualShadowPageTexels, kVirtualShadowPageTexels});
                }
                *copied = !regions.empty() && recording.Cmd->CopyTextureRegions(src, dst, regions);
            });
    }
    else
    {
        for (PreparedPage* packet : *dirtyPages)
        {
            const std::string passName = "VirtualShadowDepth.View" + std::to_string(view) +
                                         ".Tile" + std::to_string(packet->Work.Tile);
            frame.AddPass(passName.c_str(), Rendering::PassPhase::kEarlySetup,
                [this, packet, plan, view, pageOrdering, skin, ready](RenderGraph::RGPassBuilder& builder)
                {
                    builder.Read(pageOrdering, RenderGraph::RGBufferRead::Indirect);
                    if (skin.IsValid())
                        builder.Read(skin);
                    builder.RecordInSecondary();
                    RenderGraph::RGAttachmentOps operations{};
                    operations.Load = RenderGraph::RGLoadOp::Clear;
                    operations.Store = RenderGraph::RGStoreOp::Store;
                    operations.Clear.Depth = Rendering::ReverseZ::kClearFar;
                    builder.AttachDepth(plan.Atlas, operations, RenderGraph::RGDepthAccess::ReadWrite,
                        RenderGraph::RGRange{.BaseLayer = packet->Work.Tile, .LayerCount = 1});
                    builder.OnSubmitted([this, packet, plan, view, ready]
                    {
                        CertifyPage(view, plan, packet->Work, packet->Producer, packet->Recorded && *ready);
                    });
                },
                [packet, ready](RenderGraph::RGContext& recording)
                {
                    if (!*ready || !recording.Cmd || !packet->Producer.Complete)
                        return;
                    RecordPreparedDepthOnlyPass(recording, *packet->Prepared);
                    packet->Recorded = true;
                });
        }
    }
    // Rasterize opaque ClusterLOD meshlets directly into dirty VSM tiles before MinMax builds.
    if (!dirtyPages->empty())
    {
        const auto* clod = services.GetFeature<ClusterLODFeature>();
        const bool clodActive = clod &&
            (clod->IsGpuSoftwareRasterEnabled() ||
             Rendering::Passes::GetClusterLodMode() != Rendering::Passes::ClusterLodMode::Off);
        const std::shared_ptr<const ClusterLODFeature::GpuSceneSnapshot> snap =
            clodActive ? clod->GetCachedGpuSceneSnapshot(layout.World) : nullptr;
        if (snap && snap->Valid())
        {
            constexpr uint32_t kMaxVsmClodWorkItems = 65536u;
            std::vector<VsmSwPageViewGPU> pageViews;
            std::vector<VsmSwPageSlotTarget> pageSlots;
            std::vector<std::array<Mathematics::Vector4, 6>> pagePlanes;
            pageViews.reserve(dirtyPages->size());
            pageSlots.reserve(dirtyPages->size());
            pagePlanes.reserve(dirtyPages->size());

            for (const PreparedPage* packet : *dirtyPages)
            {
                const auto candIt = std::find_if(candidates.begin(), candidates.end(),
                    [packet](const PageCandidate& cand) { return cand.Work->Tile == packet->Work.Tile; });
                if (candIt == candidates.end())
                    continue;
                const uint32_t pageSlot = static_cast<uint32_t>(pageViews.size());
                const bool isDirectional = packet->Work.Page.Family == VirtualShadowLight::Directional;
                pageViews.push_back(MakeVsmSwPageView(
                    candIt->Camera.viewProjRel, packet->Work.Tile, pageSlot, isDirectional, 0.0f, 0.0f));
                pageSlots.push_back({packet->Work.Tile, pageSlot});
                pagePlanes.push_back(VirtualShadowPageCasterPlanes(candIt->Camera.viewProjRel, packet->Work.Page.Family));
            }

            if (!pageViews.empty())
            {
                const double originX = static_cast<double>(sector[0]) * Mathematics::kWorldSectorSize;
                const double originY = static_cast<double>(sector[1]) * Mathematics::kWorldSectorSize;
                const double originZ = static_cast<double>(sector[2]) * Mathematics::kWorldSectorSize;

                std::vector<ClusterLODInstanceGPU> rebasedInst = snap->Instances;
                for (size_t ii = 0u; ii < rebasedInst.size(); ++ii)
                {
                    if (ii < snap->InstanceWorldPositions.size())
                    {
                        const auto& wp = snap->InstanceWorldPositions[ii];
                        rebasedInst[ii].modelMatrix[12] = static_cast<float>(wp.X - originX);
                        rebasedInst[ii].modelMatrix[13] = static_cast<float>(wp.Y - originY);
                        rebasedInst[ii].modelMatrix[14] = static_cast<float>(wp.Z - originZ);
                    }
                }

                // Collect opaque, alpha-masked, and deformed shadow-casting clusters from each instance's DAG.
                const uint32_t staticClusterCount = static_cast<uint32_t>(snap->Clusters.size());
                const uint32_t staticVertexCount = static_cast<uint32_t>(snap->Vertices.size());
                const uint32_t staticNodeCount = static_cast<uint32_t>(snap->Nodes.size());
                std::vector<VsmSwWorkItemGPU> workItems;
                std::vector<uint32_t> nodeStack;
                for (uint32_t ii = 0u; ii < static_cast<uint32_t>(rebasedInst.size()) &&
                                       workItems.size() < kMaxVsmClodWorkItems; ++ii)
                {
                    const auto& inst = rebasedInst[ii];
                    const uint32_t instFlags = static_cast<uint32_t>(std::max(inst.boundsScaleFlags[1], 0.0f) + 0.5f);
                    if ((instFlags & (kClusterLODInstFlagNoShadowCast | kClusterLODInstFlagTranslucent)) != 0u)
                        continue;
                    const bool isSkinned = (instFlags & kClusterLODInstFlagSkinned) != 0u;
                    bool isAlphaMasked = false;
                    const uint32_t matIdx = ii < snap->InstanceMaterialIndices.size() ? snap->InstanceMaterialIndices[ii] : 0u;
                    if (matIdx < snap->Materials.size())
                    {
                        const uint32_t matFlags = snap->Materials[matIdx].TextureIndices[3] >> 8u;
                        if ((matFlags & kClusterLODMatFlagTranslucent) != 0u)
                            continue;
                        isAlphaMasked = (matFlags & kClusterLODMatFlagAlphaMask) != 0u;
                    }
                    uint32_t rootNode = 0u;
                    std::memcpy(&rootNode, &inst.boundsScaleFlags[2], sizeof(uint32_t));
                    const ClusterLODSkinDispatchGPU* skinDispatch = nullptr;
                    if (isSkinned)
                    {
                        for (const auto& sd : snap->SkinnedDispatches)
                        {
                            if (rootNode >= sd.dstNodeOffset && rootNode < sd.dstNodeOffset + sd.nodeCount)
                            {
                                skinDispatch = &sd;
                                rootNode = sd.srcNodeOffset + (rootNode - sd.dstNodeOffset);
                                break;
                            }
                        }
                        if (!skinDispatch)
                            continue;
                    }
                    if (rootNode >= snap->Nodes.size())
                        continue;
                    const uint32_t workFlags =
                        PackVsmSwWorkItemFlags((instFlags & kClusterLODInstFlagTwoSided) != 0u, isAlphaMasked, matIdx);
                    const float instScale = std::max(inst.boundsScaleFlags[0], 1.0e-5f);

                    nodeStack.clear();
                    nodeStack.push_back(rootNode);
                    while (!nodeStack.empty() && workItems.size() < kMaxVsmClodWorkItems)
                    {
                        const uint32_t nodeIdx = nodeStack.back();
                        nodeStack.pop_back();
                        if (nodeIdx >= snap->Nodes.size())
                            continue;
                        const ClusterLODNodeGPU& node = snap->Nodes[nodeIdx];
                        const uint32_t nodeFlags = node.childAndPage[3];
                        const bool isLeaf = (nodeFlags & kClusterLODNodeFlagLeaf) != 0u;
                        const bool isInstalled = (nodeFlags & kClusterLODNodeFlagInstalled) != 0u;
                        const uint32_t firstChild = node.childAndPage[0];
                        const uint32_t childCount = node.childAndPage[1];
                        if (!isLeaf && isInstalled && firstChild != 0u && childCount > 0u &&
                            firstChild + childCount <= snap->Nodes.size())
                        {
                            for (uint32_t ci = 0u; ci < childCount; ++ci)
                                nodeStack.push_back(firstChild + ci);
                            continue;
                        }
                        const uint32_t clusterStart = node.childAndPage[2];
                        const uint32_t clusterCount = nodeFlags & kClusterLODNodeClusterCountMask;
                        if (clusterStart + clusterCount > snap->Clusters.size())
                            continue;
                        for (uint32_t ci = 0u; ci < clusterCount && workItems.size() < kMaxVsmClodWorkItems; ++ci)
                        {
                            const uint32_t srcClusterIdx = clusterStart + ci;
                            const ClusterLODClusterGPU& cl = snap->Clusters[srcClusterIdx];
                            const float lx = cl.boundSphere[0], ly = cl.boundSphere[1], lz = cl.boundSphere[2];
                            const float wx = inst.modelMatrix[0] * lx + inst.modelMatrix[4] * ly +
                                             inst.modelMatrix[8] * lz + inst.modelMatrix[12];
                            const float wy = inst.modelMatrix[1] * lx + inst.modelMatrix[5] * ly +
                                             inst.modelMatrix[9] * lz + inst.modelMatrix[13];
                            const float wz = inst.modelMatrix[2] * lx + inst.modelMatrix[6] * ly +
                                             inst.modelMatrix[10] * lz + inst.modelMatrix[14];
                            // Slightly pad deformed bounds for conservative shadow frustum culling before GPU refit.
                            const float boundPad = skinDispatch ? 2.0f : 1.0f;
                            const float radius = std::max(cl.boundSphere[3] * instScale * boundPad, 1.0e-3f);
                            const uint32_t workClusterIdx = skinDispatch
                                ? (staticClusterCount + skinDispatch->dstClusterOffset +
                                   (srcClusterIdx - skinDispatch->srcClusterOffset))
                                : srcClusterIdx;
                            for (uint32_t ps = 0u; ps < static_cast<uint32_t>(pagePlanes.size()) &&
                                                   workItems.size() < kMaxVsmClodWorkItems; ++ps)
                            {
                                bool inside = true;
                                for (const Mathematics::Vector4& plane : pagePlanes[ps])
                                {
                                    if (plane.x * wx + plane.y * wy + plane.z * wz + plane.w < -radius)
                                    {
                                        inside = false;
                                        break;
                                    }
                                }
                                if (!inside)
                                    continue;
                                const float clipW = pageViews[ps].viewProjRel[0][3] * wx +
                                                    pageViews[ps].viewProjRel[1][3] * wy +
                                                    pageViews[ps].viewProjRel[2][3] * wz +
                                                    pageViews[ps].viewProjRel[3][3];
                                const float projScale = std::max(std::abs(pageViews[ps].viewProjRel[0][0]),
                                                                 std::abs(pageViews[ps].viewProjRel[1][1]));
                                const float diamTexels = (std::abs(clipW) > 1.0e-4f)
                                    ? (radius * projScale / std::abs(clipW)) * static_cast<float>(kVirtualShadowPageTexels)
                                    : kVsmSwDefaultMaxMeshletDiameterTexels;
                                if (!ClassifyClusterLODForVsmSoftwareRaster(
                                        std::max(diamTexels, 0.5f), true,
                                        kVsmSwDefaultMaxTriangleSpanTexels))
                                    continue;
                                workItems.push_back(VsmSwWorkItemGPU{ii, workClusterIdx, ps, workFlags});
                            }
                        }
                    }
                }

                if (!workItems.empty())
                {
                    auto makeBuf = [&](const char* name, uint64_t bytes)
                    {
                        Rendering::BufferDesc bd{};
                        bd.size = std::max<uint64_t>(bytes, 16ull);
                        bd.stride = sizeof(uint32_t);
                        bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                                         Rendering::BufferUsage::TransferDst);
                        bd.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
                        bd.debugName = name;
                        return frame.CreateBuffer(name, bd);
                    };
                    const bool hasDeformed = !snap->SkinnedDispatches.empty() &&
                                             snap->DeformedVertexCount > 0u && snap->DeformedClusterCount > 0u &&
                                             EnsureClusterLodSoftwareRasterizer() != nullptr;
                    const uint64_t pvBytes = pageViews.size() * sizeof(VsmSwPageViewGPU);
                    const uint64_t instBytes = rebasedInst.size() * sizeof(ClusterLODInstanceGPU);
                    const uint64_t staticClusBytes = snap->Clusters.size() * sizeof(ClusterLODClusterGPU);
                    const uint64_t staticVertBytes = snap->Vertices.size() * sizeof(ClusterLODVertexGPU);
                    const uint64_t clusBytes = staticClusBytes +
                        (hasDeformed ? static_cast<uint64_t>(snap->DeformedClusterCount) * sizeof(ClusterLODClusterGPU) : 0ull);
                    const uint64_t vertBytes = staticVertBytes +
                        (hasDeformed ? static_cast<uint64_t>(snap->DeformedVertexCount) * sizeof(ClusterLODVertexGPU) : 0ull);
                    const uint64_t idxBytes = snap->Indices.size() * sizeof(uint32_t);
                    const uint64_t matCount = std::max<uint64_t>(1ull, snap->Materials.size());
                    const uint64_t matBytes = matCount * sizeof(ClusterLODVisMaterialGPU);
                    const uint64_t wiBytes = workItems.size() * sizeof(VsmSwWorkItemGPU);
                    const uint64_t scratchBytes = static_cast<uint64_t>(pageViews.size()) *
                        kVirtualShadowPageTexels * kVirtualShadowPageTexels * sizeof(uint32_t);

                    const VsmSwDispatchStateGPU dispatchState{
                        static_cast<uint32_t>(workItems.size()),
                        static_cast<uint32_t>(workItems.size()),
                        static_cast<uint32_t>(pageViews.size()),
                        0u};

                    const auto pvUp = frame.AllocUpload(pvBytes, 16u);
                    const auto instUp = frame.AllocUpload(instBytes, 16u);
                    const auto clusUp = frame.AllocUpload(staticClusBytes, 16u);
                    const auto vertUp = frame.AllocUpload(staticVertBytes, 16u);
                    const auto idxUp = frame.AllocUpload(idxBytes, 16u);
                    const auto matUp = frame.AllocUpload(matBytes, 16u);
                    const auto wiUp = frame.AllocUpload(wiBytes, 16u);
                    const auto stUp = frame.AllocUpload(sizeof(dispatchState), 16u);
                    if (pvUp.Valid() && instUp.Valid() && clusUp.Valid() && vertUp.Valid() &&
                        idxUp.Valid() && matUp.Valid() && wiUp.Valid() && stUp.Valid())
                    {
                        std::memcpy(pvUp.Ptr, pageViews.data(), pvBytes);
                        std::memcpy(instUp.Ptr, rebasedInst.data(), instBytes);
                        std::memcpy(clusUp.Ptr, snap->Clusters.data(), staticClusBytes);
                        std::memcpy(vertUp.Ptr, snap->Vertices.data(), staticVertBytes);
                        std::memcpy(idxUp.Ptr, snap->Indices.data(), idxBytes);
                        if (!snap->Materials.empty())
                            std::memcpy(matUp.Ptr, snap->Materials.data(), snap->Materials.size() * sizeof(ClusterLODVisMaterialGPU));
                        else
                            std::memset(matUp.Ptr, 0, matBytes);
                        std::memcpy(wiUp.Ptr, workItems.data(), wiBytes);
                        std::memcpy(stUp.Ptr, &dispatchState, sizeof(dispatchState));

                        const auto pvBuf = makeBuf("CLOD.VsmSwPageViews", pvBytes);
                        const auto instBuf = makeBuf("CLOD.VsmSwInstances", instBytes);
                        const auto clusBuf = makeBuf("CLOD.VsmSwClusters", clusBytes);
                        const auto vertBuf = makeBuf("CLOD.VsmSwVertices", vertBytes);
                        const auto idxBuf = makeBuf("CLOD.VsmSwIndices", idxBytes);
                        const auto matBuf = makeBuf("CLOD.VsmSwMaterials", matBytes);
                        const auto wiBuf = makeBuf("CLOD.VsmSwWorkItems", wiBytes);
                        const auto stBuf = makeBuf("CLOD.VsmSwDispatchState", sizeof(dispatchState));
                        const auto scratchBuf = makeBuf("CLOD.VsmSwDepthScratch", scratchBytes);

                        const std::string prepName = "CLOD.VsmSwPrep.View" + std::to_string(view);
                        frame.AddPass(prepName.c_str(), Rendering::PassPhase::kEarlySetup,
                            [=](RenderGraph::RGPassBuilder& b)
                            {
                                b.Write(pvBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(instBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(clusBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(vertBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(idxBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(matBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(wiBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(stBuf, RenderGraph::RGBufferWrite::CopyDst);
                                b.Write(scratchBuf, RenderGraph::RGBufferWrite::CopyDst);
                            },
                            [=](RenderGraph::RGContext& ctx)
                            {
                                if (!ctx.Cmd)
                                    return;
                                ctx.Cmd->CopyBuffer(pvUp.Buffer, ctx.GetBuffer(pvBuf), pvBytes, pvUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(instUp.Buffer, ctx.GetBuffer(instBuf), instBytes, instUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(clusUp.Buffer, ctx.GetBuffer(clusBuf), staticClusBytes, clusUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(vertUp.Buffer, ctx.GetBuffer(vertBuf), staticVertBytes, vertUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(idxUp.Buffer, ctx.GetBuffer(idxBuf), idxBytes, idxUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(matUp.Buffer, ctx.GetBuffer(matBuf), matBytes, matUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(wiUp.Buffer, ctx.GetBuffer(wiBuf), wiBytes, wiUp.Offset, 0u);
                                ctx.Cmd->CopyBuffer(stUp.Buffer, ctx.GetBuffer(stBuf), sizeof(dispatchState), stUp.Offset, 0u);
                                ctx.Cmd->FillBuffer(ctx.GetBuffer(scratchBuf), 0u, scratchBytes, 0u);
                            });

                        if (hasDeformed)
                        {
                            ClusterLODSoftwareRasterizer* clodRaster = EnsureClusterLodSoftwareRasterizer();
                            std::vector<ClusterLODSkinDispatchGPU> shiftedDispatches = snap->SkinnedDispatches;
                            for (auto& d : shiftedDispatches)
                            {
                                d.dstVertexOffset += staticVertexCount;
                                d.dstClusterOffset += staticClusterCount;
                                d.dstNodeOffset += staticNodeCount;
                            }
                            const uint64_t skinBytes = std::max<uint64_t>(
                                sizeof(ClusterLODVertexSkinGPU), snap->VertexSkins.size() * sizeof(ClusterLODVertexSkinGPU));
                            const uint64_t mhBytes = std::max<uint64_t>(
                                sizeof(ClusterLODMorphHeaderGPU), snap->MorphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU));
                            const uint64_t mdBytes = std::max<uint64_t>(
                                sizeof(ClusterLODMorphDeltaGPU), snap->MorphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU));
                            const uint64_t mwBytes = std::max<uint64_t>(
                                16ull, snap->MorphWeights.size() * sizeof(float));
                            const uint64_t sdBytes = shiftedDispatches.size() * sizeof(ClusterLODSkinDispatchGPU);
                            const uint64_t nodeBytes =
                                static_cast<uint64_t>(staticNodeCount + snap->DeformedNodeCount) * sizeof(ClusterLODNodeGPU);

                            const auto skinUp = frame.AllocUpload(skinBytes, 16u);
                            const auto mhUp = frame.AllocUpload(mhBytes, 16u);
                            const auto mdUp = frame.AllocUpload(mdBytes, 16u);
                            const auto mwUp = frame.AllocUpload(mwBytes, 16u);
                            const auto sdUp = frame.AllocUpload(sdBytes, 16u);
                            const auto nodeUp = frame.AllocUpload(static_cast<uint64_t>(staticNodeCount) * sizeof(ClusterLODNodeGPU), 16u);

                            if (skinUp.Valid() && mhUp.Valid() && mdUp.Valid() && mwUp.Valid() && sdUp.Valid() && nodeUp.Valid())
                            {
                                std::memset(skinUp.Ptr, 0, skinBytes);
                                if (!snap->VertexSkins.empty())
                                    std::memcpy(skinUp.Ptr, snap->VertexSkins.data(), snap->VertexSkins.size() * sizeof(ClusterLODVertexSkinGPU));
                                std::memset(mhUp.Ptr, 0, mhBytes);
                                if (!snap->MorphHeaders.empty())
                                    std::memcpy(mhUp.Ptr, snap->MorphHeaders.data(), snap->MorphHeaders.size() * sizeof(ClusterLODMorphHeaderGPU));
                                std::memset(mdUp.Ptr, 0, mdBytes);
                                if (!snap->MorphDeltas.empty())
                                    std::memcpy(mdUp.Ptr, snap->MorphDeltas.data(), snap->MorphDeltas.size() * sizeof(ClusterLODMorphDeltaGPU));
                                std::memset(mwUp.Ptr, 0, mwBytes);
                                if (!snap->MorphWeights.empty())
                                    std::memcpy(mwUp.Ptr, snap->MorphWeights.data(), snap->MorphWeights.size() * sizeof(float));
                                std::memcpy(sdUp.Ptr, shiftedDispatches.data(), sdBytes);
                                std::memcpy(nodeUp.Ptr, snap->Nodes.data(), static_cast<uint64_t>(staticNodeCount) * sizeof(ClusterLODNodeGPU));

                                const auto skinBuf = makeBuf("CLOD.VsmSkins", skinBytes);
                                const auto mhBuf = makeBuf("CLOD.VsmMorphHeaders", mhBytes);
                                const auto mdBuf = makeBuf("CLOD.VsmMorphDeltas", mdBytes);
                                const auto mwBuf = makeBuf("CLOD.VsmMorphWeights", mwBytes);
                                const auto sdBuf = makeBuf("CLOD.VsmSkinDispatches", sdBytes);
                                const auto nodeBuf = makeBuf("CLOD.VsmNodes", nodeBytes);

                                RenderGraph::RGBuffer palBuf{};
                                uint64_t palBytes = 48ull;
                                RenderGraph::RGUploadRing::Alloc idPalUp{};
                                if (services.FrameRG().For.Frame == &frame && services.FrameRG().SkinPaletteAtlas.IsValid())
                                {
                                    palBuf = services.FrameRG().SkinPaletteAtlas;
                                    palBytes = std::max<uint64_t>(services.GetSkinPaletteAtlas().GetBufferBytes(), 48ull);
                                }
                                else if (const Rendering::BufferHandle extPal = services.GetSkinPaletteAtlas().GetBuffer(); extPal.IsValid())
                                {
                                    palBuf = frame.ImportExternalBuffer("CLOD.VsmSkinPalette", extPal);
                                    palBytes = std::max<uint64_t>(services.GetSkinPaletteAtlas().GetBufferBytes(), 48ull);
                                }
                                if (!palBuf.IsValid())
                                {
                                    palBuf = makeBuf("CLOD.VsmIdentityPalette", 48ull);
                                    idPalUp = frame.AllocUpload(48ull, 16u);
                                    if (idPalUp.Valid())
                                    {
                                        const float id3x4[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
                                        std::memcpy(idPalUp.Ptr, id3x4, sizeof(id3x4));
                                    }
                                }

                                const std::string deformPrepName = "CLOD.VsmDeformPrep.View" + std::to_string(view);
                                frame.AddPass(deformPrepName.c_str(), Rendering::PassPhase::kEarlySetup,
                                    [=](RenderGraph::RGPassBuilder& b)
                                    {
                                        b.Write(skinBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        b.Write(mhBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        b.Write(mdBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        b.Write(mwBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        b.Write(sdBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        b.Write(nodeBuf, RenderGraph::RGBufferWrite::CopyDst);
                                        if (idPalUp.Valid())
                                            b.Write(palBuf, RenderGraph::RGBufferWrite::CopyDst);
                                    },
                                    [=](RenderGraph::RGContext& ctx)
                                    {
                                        if (!ctx.Cmd)
                                            return;
                                        ctx.Cmd->CopyBuffer(skinUp.Buffer, ctx.GetBuffer(skinBuf), skinBytes, skinUp.Offset, 0u);
                                        ctx.Cmd->CopyBuffer(mhUp.Buffer, ctx.GetBuffer(mhBuf), mhBytes, mhUp.Offset, 0u);
                                        ctx.Cmd->CopyBuffer(mdUp.Buffer, ctx.GetBuffer(mdBuf), mdBytes, mdUp.Offset, 0u);
                                        ctx.Cmd->CopyBuffer(mwUp.Buffer, ctx.GetBuffer(mwBuf), mwBytes, mwUp.Offset, 0u);
                                        ctx.Cmd->CopyBuffer(sdUp.Buffer, ctx.GetBuffer(sdBuf), sdBytes, sdUp.Offset, 0u);
                                        ctx.Cmd->CopyBuffer(nodeUp.Buffer, ctx.GetBuffer(nodeBuf),
                                                            static_cast<uint64_t>(staticNodeCount) * sizeof(ClusterLODNodeGPU),
                                                            nodeUp.Offset, 0u);
                                        if (idPalUp.Valid())
                                            ctx.Cmd->CopyBuffer(idPalUp.Buffer, ctx.GetBuffer(palBuf), 48ull, idPalUp.Offset, 0u);
                                    });

                                auto makeVsmSkinInputs = [=](RenderGraph::RGContext& ctx)
                                {
                                    ClusterLODSkinInputs sin{};
                                    sin.RestVerticesBuffer = ctx.GetBuffer(vertBuf);
                                    sin.RestVerticesSize = vertBytes;
                                    sin.VertexSkinsBuffer = ctx.GetBuffer(skinBuf);
                                    sin.VertexSkinsSize = skinBytes;
                                    sin.BonePaletteAtlasBuffer = ctx.GetBuffer(palBuf);
                                    sin.BonePaletteAtlasSize = palBytes;
                                    sin.SkinDispatchesBuffer = ctx.GetBuffer(sdBuf);
                                    sin.SkinDispatchesSize = sdBytes;
                                    sin.DeformedVerticesBuffer = ctx.GetBuffer(vertBuf);
                                    sin.DeformedVerticesSize = vertBytes;
                                    sin.ClustersBuffer = ctx.GetBuffer(clusBuf);
                                    sin.ClustersSize = clusBytes;
                                    sin.MorphHeadersBuffer = ctx.GetBuffer(mhBuf);
                                    sin.MorphHeadersSize = mhBytes;
                                    sin.MorphDeltasBuffer = ctx.GetBuffer(mdBuf);
                                    sin.MorphDeltasSize = mdBytes;
                                    sin.MorphWeightsBuffer = ctx.GetBuffer(mwBuf);
                                    sin.MorphWeightsSize = mwBytes;
                                    sin.StaticClustersBuffer = ctx.GetBuffer(clusBuf);
                                    sin.StaticClustersSize = clusBytes;
                                    sin.StaticNodesBuffer = ctx.GetBuffer(nodeBuf);
                                    sin.StaticNodesSize = nodeBytes;
                                    sin.DeformedNodesBuffer = ctx.GetBuffer(nodeBuf);
                                    sin.DeformedNodesSize = nodeBytes;
                                    return sin;
                                };

                                const std::string deformPassName = "CLOD.VsmDeform.View" + std::to_string(view);
                                frame.AddComputePass(deformPassName.c_str(), Rendering::PassPhase::kEarlySetup,
                                    [=](RenderGraph::RGPassBuilder& b)
                                    {
                                        b.UsePipeline(clodRaster->GetSkinPipelineId());
                                        b.Read(skinBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Read(mhBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Read(mdBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Read(mwBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Read(sdBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Read(palBuf, RenderGraph::RGBufferRead::Storage);
                                        b.Write(nodeBuf, RenderGraph::RGBufferWrite::Storage);
                                        b.Write(clusBuf, RenderGraph::RGBufferWrite::Storage);
                                        b.Write(vertBuf, RenderGraph::RGBufferWrite::Storage);
                                    },
                                    [clodRaster, makeVsmSkinInputs, shiftedDispatches](RenderGraph::RGContext& ctx)
                                    {
                                        if (!ctx.Cmd)
                                            return;
                                        const ClusterLODSkinInputs sin = makeVsmSkinInputs(ctx);
                                        for (uint32_t di = 0u; di < static_cast<uint32_t>(shiftedDispatches.size()); ++di)
                                        {
                                            const uint32_t elemCount = std::max(shiftedDispatches[di].clusterCount,
                                                                                shiftedDispatches[di].nodeCount);
                                            clodRaster->RecordPrepareDeformedSlices(*ctx.Cmd, sin, di, elemCount);
                                        }
                                        ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                                            sin.ClustersBuffer, Rendering::ResourceState::UnorderedAccess,
                                            Rendering::ResourceState::UnorderedAccess));
                                        for (uint32_t di = 0u; di < static_cast<uint32_t>(shiftedDispatches.size()); ++di)
                                        {
                                            clodRaster->RecordSkinVertices(*ctx.Cmd, sin, di,
                                                                           shiftedDispatches[di].vertexCount);
                                        }
                                        ctx.Cmd->Barrier(Rendering::ResourceBarrier::CreateBufferBarrier(
                                            sin.DeformedVerticesBuffer, Rendering::ResourceState::UnorderedAccess,
                                            Rendering::ResourceState::UnorderedAccess));
                                        for (uint32_t di = 0u; di < static_cast<uint32_t>(shiftedDispatches.size()); ++di)
                                        {
                                            clodRaster->RecordRefitSkinnedClusterBounds(*ctx.Cmd, sin, di,
                                                                                        shiftedDispatches[di].clusterCount);
                                        }
                                    });
                            }
                        }

                        VsmSwRenderGraphInputs swInputs{};
                        swInputs.pageViews = pvBuf;
                        swInputs.instances = instBuf;
                        swInputs.clusters = clusBuf;
                        swInputs.vertices = vertBuf;
                        swInputs.indices = idxBuf;
                        swInputs.workItems = wiBuf;
                        swInputs.dispatchState = stBuf;
                        swInputs.depthScratch = scratchBuf;
                        swInputs.materials = matBuf;
                        swInputs.materialCount = static_cast<uint32_t>(matCount);
                        swInputs.bindlessSet = services.Textures().IsBindlessEnabled()
                            ? services.Textures().BindlessTextureSet()
                            : Rendering::DescriptorSetHandle{};
                        swInputs.workItemCount = static_cast<uint32_t>(workItems.size());
                        swInputs.pageTexels = kVirtualShadowPageTexels;
                        swInputs.pageSlots = pageSlots;
                        DeclareSoftwareRasterPages(frame, context.View, plan, swInputs);
                    }
                }
            }
        }
    }

    if (!dirtyTiles.empty() && plan.MinMaxAtlas.IsValid() && EnsureMinMaxPipeline())
    {
        const size_t dirtyBytes = dirtyTiles.size() * sizeof(uint32_t);
        const auto dirtyUpload = frame.AllocUpload(dirtyBytes);
        if (dirtyUpload.Valid())
        {
            std::memcpy(dirtyUpload.Ptr, dirtyTiles.data(), dirtyBytes);
            const std::string minMaxPassName = "VirtualShadowDepthMinMax.View" + std::to_string(view);
            const uint32_t tileCount = static_cast<uint32_t>(dirtyTiles.size());
            frame.AddComputePass(minMaxPassName.c_str(), Rendering::PassPhase::kEarlySetup,
                [this, plan](RenderGraph::RGPassBuilder& builder)
                {
                    builder.UsePipeline(m_MinMax->Pipeline);
                    builder.Read(plan.Atlas, RenderGraph::RGTextureRead::Sampled);
                    builder.Write(plan.MinMaxAtlas, RenderGraph::RGTextureWrite::Storage);
                },
                [this, plan, dirtyUpload, dirtyBytes, tileCount, ready](RenderGraph::RGContext& recording)
                {
                    auto* device = recording.GetDevice();
                    auto* command = recording.Cmd;
                    if (!*ready || !device || !command)
                        return;
                    const auto pipeline = recording.GetOrCreatePipelineVariant(m_MinMax->Pipeline);
                    const auto atlas = recording.GetTexture(plan.Atlas);
                    const auto minMaxAtlas = recording.GetTexture(plan.MinMaxAtlas);
                    if (!pipeline.IsValid() || !atlas.IsValid() || !minMaxAtlas.IsValid())
                        return;
                    Rendering::DescriptorSetDesc setDesc{};
                    setDesc.layout = m_MinMax->Layout;
                    setDesc.transient = true;
                    setDesc.debugName = "VirtualShadowDepthMinMax.Set0";
                    const auto set = device->CreateDescriptorSet(setDesc);
                    if (!set.IsValid())
                        return;
                    Rendering::NamedDescriptorWriter writer(device, set, m_MinMax->Meta, 0);
                    if (!writer.TryAddCombinedImageSampler("uAtlas", atlas, m_MinMax->Sampler) ||
                        !writer.TryAddStorageBuffer("DirtyTiles", dirtyUpload.Buffer, dirtyUpload.Offset,
                                                    dirtyBytes))
                        return;
                    writer.Flush();
                    Pipeline::Nodes::Detail::BindStorageImageByName(device, set, m_MinMax->Meta, "uMinMax",
                                                                    minMaxAtlas);
                    command->SetMarker("VirtualShadowDepthMinMax");
                    command->SetPipeline(pipeline);
                    command->BindDescriptorSet(0, set, pipeline);
                    command->Dispatch(kMinMaxCellsPerAxis, kMinMaxCellsPerAxis, tileCount);
                });
        }
    }
    return table;
}

bool VirtualShadowRenderFeature::DeclareSoftwareRasterPages(RenderGraph::RGFrame& frame, Rendering::ViewId view,
    const RasterPlan& plan, const VsmSwRenderGraphInputs& inputs)
{
    if (!plan.For.IsFor(frame) || !plan.Atlas.IsValid() || inputs.workItemCount == 0u || inputs.pageSlots.empty() ||
        !inputs.pageViews.IsValid() || !inputs.instances.IsValid() || !inputs.clusters.IsValid() ||
        !inputs.vertices.IsValid() || !inputs.indices.IsValid() || !inputs.workItems.IsValid() ||
        !inputs.dispatchState.IsValid() || !inputs.depthScratch.IsValid())
        return false;

    auto* rasterizer = EnsureSoftwareRasterizer();
    if (!rasterizer)
        return false;

    const uint32_t pageTexels = inputs.pageTexels > 0u ? inputs.pageTexels : kVirtualShadowPageTexels;
    const std::string rasterPassName = "VirtualShadowSwRaster.View" + std::to_string(view);
    const std::string viewPrefix = "VirtualShadowSwMerge.View" + std::to_string(view) + ".Tile";

    const bool useBindless = inputs.bindlessSet.IsValid() && rasterizer->SupportsBindless();
    frame.AddComputePass(rasterPassName.c_str(), Rendering::PassPhase::kEarlySetup,
        [rasterizer, inputs, useBindless](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(useBindless ? rasterizer->RasterBindlessPipelineId()
                                            : rasterizer->RasterPipelineId());
            builder.Read(inputs.pageViews, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.instances, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.clusters, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.vertices, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.indices, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.workItems, RenderGraph::RGBufferRead::Storage);
            builder.Read(inputs.dispatchState, RenderGraph::RGBufferRead::Storage);
            if (inputs.materials.IsValid())
                builder.Read(inputs.materials, RenderGraph::RGBufferRead::Storage);
            if (inputs.voxelBricks.IsValid())
                builder.Read(inputs.voxelBricks, RenderGraph::RGBufferRead::Storage);
            builder.Write(inputs.depthScratch, RenderGraph::RGBufferWrite::Storage);
        },
        [rasterizer, inputs, pageTexels](RenderGraph::RGContext& recording)
        {
            if (!recording.Cmd)
                return;
            VsmSwRasterBindings bindings{};
            bindings.pageViews = {recording.GetBuffer(inputs.pageViews), 0u, 0u};
            bindings.instances = {recording.GetBuffer(inputs.instances), 0u, 0u};
            bindings.clusters = {recording.GetBuffer(inputs.clusters), 0u, 0u};
            bindings.vertices = {recording.GetBuffer(inputs.vertices), 0u, 0u};
            bindings.indices = {recording.GetBuffer(inputs.indices), 0u, 0u};
            bindings.workItems = {recording.GetBuffer(inputs.workItems), 0u, 0u};
            bindings.dispatchState = {recording.GetBuffer(inputs.dispatchState), 0u, 0u};
            bindings.depthScratch = {recording.GetBuffer(inputs.depthScratch), 0u, 0u};
            if (inputs.materials.IsValid())
                bindings.materials = {recording.GetBuffer(inputs.materials), 0u, 0u};
            bindings.materialCount = std::max(1u, inputs.materialCount);
            if (inputs.voxelBricks.IsValid())
            {
                bindings.voxelBricks = {recording.GetBuffer(inputs.voxelBricks), 0u, 0u};
                bindings.voxelBrickCount = inputs.voxelBrickCount;
            }
            bindings.bindlessSet = inputs.bindlessSet;
            rasterizer->RecordRasterize(*recording.Cmd, bindings, inputs.workItemCount, pageTexels);
        });

    for (const VsmSwPageSlotTarget& target : inputs.pageSlots)
    {
        const std::string mergeName = viewPrefix + std::to_string(target.physicalTile);
        frame.AddPass(mergeName.c_str(), Rendering::PassPhase::kEarlySetup,
            [rasterizer, plan, inputs, target](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(rasterizer->MergePipelineId());
                builder.Read(inputs.depthScratch, RenderGraph::RGBufferRead::Storage);
                RenderGraph::RGAttachmentOps depthOps{};
                depthOps.Load = RenderGraph::RGLoadOp::Load;
                depthOps.Store = RenderGraph::RGStoreOp::Store;
                builder.AttachDepth(plan.Atlas, depthOps, RenderGraph::RGDepthAccess::ReadWrite,
                    RenderGraph::RGRange{.BaseLayer = target.physicalTile, .LayerCount = 1u});
            },
            [rasterizer, inputs, target, pageTexels](RenderGraph::RGContext& recording)
            {
                if (!recording.Cmd)
                    return;
                const VsmSwMergeBindings bindings{
                    .depthScratch = {recording.GetBuffer(inputs.depthScratch), 0u, 0u},
                };
                rasterizer->RecordMerge(*recording.Cmd, bindings, target.pageSlot, pageTexels);
            });
    }
    return true;
}
} // namespace GameEngine::Engine::Renderer
