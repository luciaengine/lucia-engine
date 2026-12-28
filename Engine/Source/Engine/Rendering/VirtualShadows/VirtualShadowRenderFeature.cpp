#include "Engine/Rendering/ClusterLOD/ClusterLODSoftwareRaster.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowRenderFeature.h"

#include "Engine/Rendering/DepthProducerState.h"
#include "Engine/Rendering/PointShadowAtlasPlanner.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Engine/Rendering/ShadowFrameInfo.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowFeedback.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowSoftwareRaster.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowSunMask.h"
#include "Logger/Logger.h"
#include "Rendering/Camera/CameraDerivation.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/RenderGraph/RGReadbackRing.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace RenderGraph = Rendering::RenderGraph;

namespace
{
bool SameDeformationBounds(const std::optional<ShadowCasterChangeSphere>& a,
                           const std::optional<ShadowCasterChangeSphere>& b)
{
    if (a.has_value() != b.has_value())
        return false;
    if (!a)
        return true;
    return a->Center.X == b->Center.X && a->Center.Y == b->Center.Y && a->Center.Z == b->Center.Z &&
           a->Radius == b->Radius;
}
} // namespace

struct VirtualShadowRenderFeature::ViewState
{
    static constexpr uint32_t kMaxPages =
        kVirtualShadowClipLevels * kVirtualLocalShadowPagesPerAxis * kVirtualLocalShadowPagesPerAxis +
        (kVirtualShadowMaxSpotProjections + kMaxPointShadowSlots * kPointShadowFaceCount) *
        ((4 * kVirtualLocalShadowPagesPerAxis * kVirtualLocalShadowPagesPerAxis - 1) / 3);
    static constexpr uint32_t kMaxWords = (kMaxPages + 31) / 32;

    struct Use
    {
        const RenderGraph::RGFrame* Frame = nullptr;
        uint64_t FrameIndex = 0;
        uint64_t Sequence = 0;
        Rendering::IDevice::GpuSyncToken Completion;
    };

    struct Certificate
    {
        VirtualShadowPageWork Work;
        DepthProducerState Producer;
    };

    struct FeedbackSnapshot
    {
        VirtualShadowFeedbackLayout Layout;
        uint64_t Sequence = 0;
    };

    ViewState(uint64_t generation, uint32_t physicalPages)
        : Generation(generation), PhysicalPages(physicalPages), Cache(physicalPages), Certificates(physicalPages)
    {
    }

    uint64_t TrackUse(const RenderGraph::RGFrame& frame)
    {
        CancelStaleIncarnations(frame);
        for (const auto& use : Uses)
            if (use.Frame == &frame && use.FrameIndex == frame.FrameIndex())
                return use.Sequence;
        Uses.push_back({&frame, frame.FrameIndex(), ++Sequence, {}});
        return Sequence;
    }

    void RemoveCompletedUses(Rendering::IDevice& device)
    {
        std::erase_if(Uses, [&device](const Use& use)
        {
            return !use.Frame && device.QueryGpuSyncToken(use.Completion) ==
                                    Rendering::IDevice::GpuSyncStatus::Complete;
        });
    }

    void CancelUnsubmitted(const RenderGraph::RGFrame& frame, bool allIncarnations)
    {
        std::erase_if(Uses, [&frame, allIncarnations](const Use& use)
        {
            return use.Frame == &frame &&
                   (allIncarnations || use.FrameIndex == frame.FrameIndex());
        });
    }

    void Stamp(const RenderGraph::RGFrame& frame, const Rendering::IDevice::GpuSyncToken& token)
    {
        Feedback.OnFrameSubmitted(frame, token);
        CancelStaleIncarnations(frame);
        for (auto& use : Uses)
        {
            if (use.Frame != &frame || use.FrameIndex != frame.FrameIndex())
                continue;
            use.Frame = nullptr;
            use.Completion = token;
        }
    }

    void CancelStaleIncarnations(const RenderGraph::RGFrame& frame)
    {
        std::erase_if(Uses, [&frame](const Use& use)
        {
            return use.Frame == &frame && use.FrameIndex != frame.FrameIndex();
        });
    }

    uint64_t CompletedSequence() const
    {
        uint64_t completed = Sequence;
        for (const auto& use : Uses)
            completed = std::min(completed, use.Sequence - 1);
        return completed;
    }

    bool HasUnsubmittedUse(const RenderGraph::RGFrameStamp& frame) const
    {
        return frame.Frame && std::ranges::any_of(Uses, [&frame](const Use& use)
        {
            return use.Frame == frame.Frame && use.FrameIndex == frame.FrameIndex;
        });
    }

    uint64_t Generation;
    uint32_t PhysicalPages;
    uint64_t AtlasGeneration = 0;
    uint64_t Sequence = 0;
    uint64_t CasterVersion = 0;
    uint64_t GeometryRevision = 0;
    uint64_t CapturedSequence = 0;
    bool DirectionalPagesResident = false;
    Rendering::TextureHandle PhysicalAtlas{};
    Rendering::TextureHandle PhysicalMinMaxAtlas{};
    RenderGraph::RGReadbackRing<FeedbackSnapshot> Feedback;
    VirtualShadowPageCache Cache;
    VirtualShadowFeedbackLayout Previous;
    VirtualShadowFeedbackLayout Captured;
    std::vector<uint32_t> Words;
    std::vector<Use> Uses;
    std::vector<std::optional<Certificate>> Certificates;
    std::optional<ShadowCasterChangeSphere> DeformationBounds;
    const RenderGraph::RGFrame* PlanFrame = nullptr;
    uint64_t PlanFrameIndex = 0;
    RasterPlan Plan;
    RenderGraph::RGFrameStamp SunMaskFor;
    RenderGraph::RGTexture SunMaskTex;
};

VirtualShadowRenderFeature::VirtualShadowRenderFeature() = default;

VirtualShadowRenderFeature::~VirtualShadowRenderFeature()
{
    ResetMinMax(true);
    if (m_SoftwareRaster)
        m_SoftwareRaster->Shutdown();
    for (auto& [view, state] : m_Views)
        state->Feedback.Destroy(m_Device);
    for (auto& state : m_RetiredViews)
        state->Feedback.Destroy(m_Device);
}

void VirtualShadowRenderFeature::Initialize(Rendering::IDevice* device)
{
    if (!m_Device)
        m_Device = device;
}

bool VirtualShadowRenderFeature::Configure(const VirtualShadowOptions& options)
{
    if (!options.IsValid())
        return false;
    if (options == m_Options)
        return true;
    const bool resized = options.PhysicalPages != m_Options.PhysicalPages;
    m_Options = options;
    for (auto& [view, state] : m_Views)
    {
        state->Cache.InvalidateAll();
        state->DirectionalPagesResident = false;
        // A new pool size needs a new view state. Recorded work of the old one still gets frame hooks.
        if (resized)
            m_RetiredViews.push_back(std::move(state));
    }
    if (resized)
        m_Views.Clear();
    return true;
}

uint32_t VirtualShadowRenderFeature::PhysicalPages()
{
    const uint32_t limit = m_Device ? m_Device->GetCapabilities().maxTextureArrayLayers : m_Options.PhysicalPages;
    const uint32_t pages = std::min(m_Options.PhysicalPages, limit);
    if (pages < m_Options.PhysicalPages && m_LoggedPoolLimit != pages)
    {
        m_LoggedPoolLimit = pages;
        Logger::Log::Warning("Virtual shadows: the render pipeline asks for {} physical pages, but the GPU allows "
                             "{} array layers, so each view's pool holds {} pages. Lower virtualPhysicalPages to "
                             "{} or less to remove this warning.", m_Options.PhysicalPages, limit, pages, pages);
    }
    return pages;
}

bool VirtualShadowRenderFeature::IsEnabled() const
{
    return m_Options.Enabled || VirtualShadowFeedbackEnabled();
}

bool VirtualShadowRenderFeature::DirectionalPagesResident(
    Rendering::ViewId view, uint64_t worldId, uint32_t renderLayerMask) const
{
    const auto found = m_Views.Find(view);
    if (!found || !*found)
        return false;
    const ViewState& state = **found;
    return state.DirectionalPagesResident && state.Previous.World == worldId &&
           state.Previous.RenderLayerMask == renderLayerMask;
}

void VirtualShadowRenderFeature::OnScheduleCulling(const FeatureCullingContext& context)
{
    if (!IsEnabled() || !context.Services || !context.CullingPipeline ||
        !context.Views || !context.Cameras || context.Services->GetProfile().IsCompat())
        return;
    for (const auto& view : *context.Views)
    {
        if (view.cameraId == 0 || view.ActiveRenderLayerMask() == Rendering::RenderLayerMask::None() ||
            (view.purpose != Rendering::ViewPurpose::Game && view.purpose != Rendering::ViewPurpose::EditorScene) ||
            !context.Services->HasShadowCasters(view.id))
            continue;
        const auto camera = std::ranges::find(*context.Cameras, view.cameraId, &Rendering::CameraInfo::id);
        if (camera == context.Cameras->end())
            continue;
        const auto derived = Rendering::DeriveCameraData(camera->data, camera->ranges);
        Rendering::CascadeCullingGroup group{};
        group.viewId = view.id;
        group.renderLayerMask = view.ActiveRenderLayerMask();
        group.cascadeCount = 1;
        group.cascadeIndexBase = kVirtualShadowCasterCullingIndex;
        group.shadowCasterDispatch = true;
        group.dropEditorHidden = view.purpose == Rendering::ViewPurpose::EditorScene;
        group.originSector = Mathematics::Vector3Int{camera->data.renderOriginSector[0],
            camera->data.renderOriginSector[1], camera->data.renderOriginSector[2]};
        group.cameraForward = derived.Forward;
        group.nearPlane = derived.NearPlane;
        group.farPlane = derived.FarPlane;
        group.instanceCount = context.InstanceCount;
        group.frameIndex = context.FrameIndex;
        group.deltaTime = context.DeltaTime;
        // This all-caster slice proves resident pages and keeps off-camera casters animated.
        // A page that renders draws from its own slice, which DeclarePages culls to the page.
        for (auto& plane : group.frustumPlanes[0])
            plane = Mathematics::Vector4{0.0f, 0.0f, 0.0f, 1.0f};
        context.CullingPipeline->SubmitCascadeGroup(group);
    }
}

void VirtualShadowRenderFeature::OnDeviceRebuilt(Rendering::IDevice* device)
{
    ResetMinMax(false);
    // Device teardown already freed these buffers. Forget their old handles.
    for (auto& [view, state] : m_Views)
        state->Feedback.Destroy(nullptr);
    for (auto& state : m_RetiredViews)
        state->Feedback.Destroy(nullptr);
    m_Views.Clear();
    m_RetiredViews.clear();
    m_Device = device;
    if (m_SoftwareRaster)
    {
        m_SoftwareRaster->Shutdown();
        m_SoftwareRaster.reset();
    }
    if (m_ClusterLodRaster)
    {
        m_ClusterLodRaster->Shutdown();
        m_ClusterLodRaster.reset();
    }
    if (m_SunMask)
        m_SunMask->OnDeviceRebuilt(device);
}

VirtualShadowSoftwareRasterizer* VirtualShadowRenderFeature::EnsureSoftwareRasterizer()
{
    if (!m_Device)
        return nullptr;
    if (!m_SoftwareRaster)
        m_SoftwareRaster = std::make_unique<VirtualShadowSoftwareRasterizer>();
    if (!m_SoftwareRaster->IsInitialized())
    {
        if (!m_SoftwareRaster->Initialize(*m_Device))
            return nullptr;
        if (m_Device->BuildsPipelineRequestsOffCallingThread())
            m_SoftwareRaster->RequestPipelinesAhead();
    }
    return m_SoftwareRaster.get();
}

ClusterLODSoftwareRasterizer* VirtualShadowRenderFeature::EnsureClusterLodSoftwareRasterizer()
{
    if (!m_Device)
        return nullptr;
    if (!m_ClusterLodRaster)
        m_ClusterLodRaster = std::make_unique<ClusterLODSoftwareRasterizer>();
    if (!m_ClusterLodRaster->IsInitialized())
    {
        if (!m_ClusterLodRaster->Initialize(*m_Device))
            return nullptr;
        if (m_Device->BuildsPipelineRequestsOffCallingThread())
            m_ClusterLodRaster->RequestPipelinesAhead();
    }
    return m_ClusterLodRaster.get();
}

RenderGraph::RGTexture VirtualShadowRenderFeature::DeclareSunMask(RenderGraph::RGFrame& frame,
                                                                  const VirtualShadowSunMaskRequest& request)
{
    if (!m_Device)
        return {};
    if (!m_SunMask)
        m_SunMask = std::make_unique<VirtualShadowSunMask>(m_Device);
    const RenderGraph::RGTexture mask = m_SunMask->Declare(frame, request);
    if (mask.IsValid())
    {
        if (const auto found = m_Views.Find(request.ViewId))
        {
            (*found)->SunMaskFor.Stamp(frame);
            (*found)->SunMaskTex = mask;
        }
    }
    return mask;
}

RenderGraph::RGTexture VirtualShadowRenderFeature::GetViewSunMask(const RenderGraph::RGFrame& frame,
                                                                  Rendering::ViewId view) const
{
    const auto found = m_Views.Find(view);
    if (!found || !(*found)->SunMaskFor.IsFor(frame))
        return {};
    return (*found)->SunMaskTex;
}

void VirtualShadowRenderFeature::CollectRetiredViews()
{
    if (!m_Device)
        return;
    std::erase_if(m_RetiredViews, [this](const std::unique_ptr<ViewState>& state)
    {
        state->RemoveCompletedUses(*m_Device);
        if (!state->Uses.empty())
            return false;
        state->Feedback.Destroy(m_Device);
        return true;
    });
}

void VirtualShadowRenderFeature::OnViewReleased(Rendering::ViewId view)
{
    const auto found = m_Views.Find(view);
    if (!found)
        return;
    // Recorded work may not have submitted yet. Its state still receives frame hooks.
    m_RetiredViews.push_back(std::move(*found));
    m_Views.Erase(view);
    CollectRetiredViews();
}

void VirtualShadowRenderFeature::OnFrameSubmittedRG(RenderGraph::RGFrame& frame,
                                                    const Rendering::IDevice::GpuSyncToken& token)
{
    for (auto& [view, state] : m_Views)
        state->Stamp(frame, token);
    for (auto& state : m_RetiredViews)
        state->Stamp(frame, token);
    CollectRetiredViews();
}

void VirtualShadowRenderFeature::OnFrameAbortedRG(RenderGraph::RGFrame& frame)
{
    for (auto& [view, state] : m_Views)
    {
        state->Feedback.CancelUnsubmitted(frame);
        state->CancelUnsubmitted(frame, false);
        if (state->PlanFrame == &frame && state->PlanFrameIndex == frame.FrameIndex())
        {
            state->PlanFrame = nullptr;
            state->Plan = {};
            state->DirectionalPagesResident = false;
        }
    }
    for (auto& state : m_RetiredViews)
    {
        state->Feedback.CancelUnsubmitted(frame);
        state->CancelUnsubmitted(frame, false);
    }
    CollectRetiredViews();
}

void VirtualShadowRenderFeature::OnFrameStreamRetiredRG(RenderGraph::RGFrame& frame)
{
    for (auto& [view, state] : m_Views)
    {
        state->Feedback.OnFrameStreamRetired(frame);
        state->CancelUnsubmitted(frame, true);
        if (state->PlanFrame == &frame)
        {
            state->PlanFrame = nullptr;
            state->Plan = {};
        }
    }
    for (auto& state : m_RetiredViews)
    {
        state->Feedback.OnFrameStreamRetired(frame);
        state->CancelUnsubmitted(frame, true);
    }
    CollectRetiredViews();
}

VirtualShadowRenderFeature::ViewState* VirtualShadowRenderFeature::FindView(
    Rendering::ViewId view, const RasterPlan& plan)
{
    const auto found = m_Views.Find(view);
    if (!found || !(*found)->HasUnsubmittedUse(plan.For) || (*found)->Generation != plan.ViewGeneration ||
        (*found)->AtlasGeneration != plan.AtlasGeneration || (*found)->PhysicalAtlas != plan.PhysicalAtlas)
        return nullptr;
    return found->get();
}

bool VirtualShadowRenderFeature::IsCurrentPage(Rendering::ViewId view, const RasterPlan& plan,
                                               const VirtualShadowPageWork& work)
{
    auto* state = FindView(view, plan);
    return state && state->Cache.Contains(work);
}

bool VirtualShadowRenderFeature::MatchesLayout(Rendering::ViewId view, const RasterPlan& plan,
                                                const VirtualShadowFeedbackLayout& layout)
{
    const auto* state = FindView(view, plan);
    if (!state || state->Previous.World != layout.World ||
        state->Previous.RenderLayerMask != layout.RenderLayerMask ||
        state->Previous.WordCount != layout.WordCount || state->Previous.Projections.size() != layout.Projections.size())
        return false;
    for (size_t index = 0; index < layout.Projections.size(); ++index)
    {
        const auto& previous = state->Previous.Projections[index];
        const auto& current = layout.Projections[index];
        if (previous.BasePage != current.BasePage || previous.FirstPage != current.FirstPage ||
            !SameVirtualShadowProjection(previous, current))
            return false;
    }
    return true;
}

bool VirtualShadowRenderFeature::ValidatePage(Rendering::ViewId view, const RasterPlan& plan,
    const VirtualShadowPageWork& work, const DepthProducerState& producer)
{
    auto* state = FindView(view, plan);
    if (!state || work.NeedsRender || !state->Cache.Contains(work))
        return false;
    const auto& certificate = state->Certificates[work.Tile];
    if (!work.NeedsRender && producer.Complete && certificate &&
        certificate->Work.Page == work.Page && certificate->Work.Revision == work.Revision &&
        certificate->Producer == producer)
        return true;
    state->Cache.MarkDirty(work.Page);
    state->Certificates[work.Tile].reset();
    return false;
}

bool VirtualShadowRenderFeature::CertifyPage(Rendering::ViewId view, const RasterPlan& plan,
    const VirtualShadowPageWork& work, const DepthProducerState& producer, bool recorded)
{
    auto* state = FindView(view, plan);
    if (!state || !recorded || !producer.Complete || !state->Cache.MarkRendered(work))
        return false;
    state->Certificates[work.Tile] = ViewState::Certificate{work, producer};
    return true;
}

VirtualShadowRenderFeature::RasterPlan VirtualShadowRenderFeature::DeclareFeedback(
    RenderGraph::RGFrame& frame, Rendering::ViewId view, RenderGraph::RGBuffer requests,
    const bool* marked, const VirtualShadowFeedbackLayout& layout,
    const ShadowCasterChangeSet& casters, uint64_t geometryRevision, const char* passName,
    const std::optional<ShadowCasterChangeSphere>& deformationBounds)
{
    if (!m_Device || !requests.IsValid() || !marked || layout.WordCount == 0 ||
        layout.WordCount > ViewState::kMaxWords)
        return {};
    CollectRetiredViews();
    auto& entry = m_Views.GetOrInsert(view);
    if (!entry)
        entry = std::make_unique<ViewState>(m_NextViewGeneration++, VirtualShadowInitialPoolPages(PhysicalPages()));
    auto& state = *entry;
    if (state.PlanFrame == &frame && state.PlanFrameIndex == frame.FrameIndex())
        return state.Plan;
    state.PlanFrame = &frame;
    state.PlanFrameIndex = frame.FrameIndex();
    state.Plan = {};

    if (!state.Feedback.IsInitialized())
    {
        Rendering::BufferDesc descriptor{};
        descriptor.size = ViewState::kMaxWords * sizeof(uint32_t);
        descriptor.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferDst);
        descriptor.memoryUsage = Rendering::BufferMemoryUsage::Readback;
        descriptor.debugName = "VirtualShadowFeedback";
        if (!state.Feedback.Init(m_Device, descriptor, std::max(1u, m_Device->GetFramesInFlight()) + 2u,
                                 RenderGraph::RGReadbackRetention::PreserveUnread))
            return {};
    }

    if (state.Previous.World != layout.World || state.Previous.RenderLayerMask != layout.RenderLayerMask ||
        state.GeometryRevision != geometryRevision)
    {
        state.Captured = {};
        state.Words.clear();
        state.Cache.InvalidateAll();
        state.DirectionalPagesResident = false;
        state.DeformationBounds.reset();
    }
    else
    {
        const auto markDeformedInSpheres = [&state, &layout](std::span<const ShadowCasterChangeSphere> spheres)
        {
            state.Cache.MarkDeformedPages([&layout, spheres](const VirtualShadowPage& page)
            {
                return std::ranges::any_of(layout.Projections, [&page, spheres](const auto& projection)
                {
                    if (projection.StaticFoliageShadow)
                        return false;
                    return VirtualShadowPageTouchedByCasters(projection, page, spheres);
                });
            });
        };

        const bool boundsChanged = !SameDeformationBounds(state.DeformationBounds, deformationBounds);
        bool vertexDeformationOnly = false;
        if (state.CasterVersion != casters.Version)
        {
            if (casters.Version == state.CasterVersion + 1 && casters.VertexDeformation)
                vertexDeformationOnly = true;
            else if (casters.Version != state.CasterVersion + 1 || casters.Unbounded)
            {
                state.Cache.InvalidateAll();
                state.DirectionalPagesResident = false;
            }
            else
                state.Cache.InvalidatePages([&layout, &casters](const VirtualShadowPage& page)
                {
                    return std::ranges::any_of(layout.Projections, [&page, &casters](const auto& projection)
                    {
                        return VirtualShadowPageTouchedByCasters(projection, page, casters.Spheres);
                    });
                });
        }

        if (vertexDeformationOnly || boundsChanged)
        {
            if (!deformationBounds || !(deformationBounds->Radius > 0.0f) ||
                (boundsChanged && (!state.DeformationBounds ||
                                   state.DeformationBounds->Radius != deformationBounds->Radius)))
            {
                state.Cache.MarkDeformed();
            }
            else if (boundsChanged)
            {
                const std::array spheres{*deformationBounds, *state.DeformationBounds};
                markDeformedInSpheres(spheres);
            }
            else
            {
                markDeformedInSpheres(std::span<const ShadowCasterChangeSphere>(&*deformationBounds, 1));
            }
        }
    }
    state.DeformationBounds = deformationBounds;
    for (const auto& previous : state.Previous.Projections)
    {
        if (std::ranges::none_of(layout.Projections, [&previous](const auto& current)
            { return SameVirtualShadowProjection(previous, current); }))
            state.Cache.InvalidateProjection(previous.BasePage);
    }
    state.Previous = layout;
    state.CasterVersion = casters.Version;
    state.GeometryRevision = geometryRevision;

    const uint32_t maxResults = std::max(1u, m_Device->GetFramesInFlight()) + 2u;
    for (uint32_t result = 0; result < maxResults; ++result)
    {
        ViewState::FeedbackSnapshot captured;
        const auto* words = static_cast<const uint32_t*>(state.Feedback.MapOldestReady(m_Device, &captured));
        if (!words)
            break;
        if (captured.Sequence > state.CapturedSequence)
        {
            state.Words.assign(words, words + captured.Layout.WordCount);
            state.Captured = std::move(captured.Layout);
            state.CapturedSequence = captured.Sequence;
        }
        state.Feedback.Unmap(m_Device);
    }
    state.CancelStaleIncarnations(frame);
    state.RemoveCompletedUses(*m_Device);
    const uint32_t framesInFlight = std::max(1u, m_Device->GetFramesInFlight());
    const auto demand = DecodeVirtualShadowFeedback(state.Words, state.Captured, layout);
    if (state.Uses.size() >= framesInFlight + 2u)
        return {};
    const uint64_t completed = state.CompletedSequence();
    const uint64_t sequence = state.TrackUse(frame);
    state.DirectionalPagesResident = false;
    if (!demand.empty())
    {
        const uint32_t maxPages = PhysicalPages();
        const uint32_t targetPages =
            VirtualShadowPoolPagesForDemand(state.PhysicalPages, maxPages, demand.size(), framesInFlight);
        if (targetPages != state.PhysicalPages)
        {
            state.PhysicalPages = targetPages;
            state.Cache = VirtualShadowPageCache(targetPages);
            state.Certificates.assign(targetPages, std::nullopt);
            state.PhysicalAtlas = {};
            state.PhysicalMinMaxAtlas = {};
            ++state.AtlasGeneration;
        }

        Rendering::TextureDesc descriptor{};
        descriptor.width = descriptor.height = kVirtualShadowPageTexels;
        descriptor.arrayLayers = state.PhysicalPages;
        descriptor.depth = descriptor.mipLevels = descriptor.sampleCount = 1;
        descriptor.format = static_cast<uint32_t>(Rendering::TextureFormat::D32_FLOAT);
        descriptor.usage = static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil |
            Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferSrc |
            Rendering::TextureUsage::TransferDst);
        descriptor.flags = Rendering::TextureCreateFlags::ForceArrayView;
        const std::string name = "VirtualShadowDepth.View" + std::to_string(view);
        descriptor.debugName = name.c_str();
        const auto atlas = frame.ImportPersistentTexture(name.c_str(), descriptor);
        const auto physical = atlas.IsValid() ? frame.PhysicalTexture(atlas) : Rendering::TextureHandle{};
        if (physical.IsValid())
        {
            RenderGraph::RGTexture minMaxAtlas{};
            Rendering::TextureHandle physicalMinMax{};
            constexpr uint32_t kMinMaxUsage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource) |
                                            static_cast<uint32_t>(Rendering::TextureUsage::UnorderedAccess);
            if (m_Device->IsTextureFormatSupported(Rendering::TextureFormat::R32G32_FLOAT, kMinMaxUsage))
            {
                Rendering::TextureDesc minMaxDesc{};
                minMaxDesc.width = minMaxDesc.height = kVirtualShadowPageTexels / 16u;
                minMaxDesc.arrayLayers = state.PhysicalPages;
                minMaxDesc.depth = minMaxDesc.mipLevels = minMaxDesc.sampleCount = 1;
                minMaxDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R32G32_FLOAT);
                minMaxDesc.usage = kMinMaxUsage;
                minMaxDesc.flags = Rendering::TextureCreateFlags::ForceArrayView;
                const std::string minMaxName = "VirtualShadowDepthMinMax.View" + std::to_string(view);
                minMaxDesc.debugName = minMaxName.c_str();
                minMaxAtlas = frame.ImportPersistentTexture(minMaxName.c_str(), minMaxDesc);
                physicalMinMax = minMaxAtlas.IsValid() ? frame.PhysicalTexture(minMaxAtlas) : Rendering::TextureHandle{};
                if (!physicalMinMax.IsValid())
                    minMaxAtlas = {};
            }
            if (state.PhysicalAtlas != physical || state.PhysicalMinMaxAtlas != physicalMinMax)
            {
                state.Cache.InvalidateAll();
                state.PhysicalAtlas = physical;
                state.PhysicalMinMaxAtlas = physicalMinMax;
                ++state.AtlasGeneration;
                std::ranges::fill(state.Certificates, std::nullopt);
            }
            const uint32_t retirementReserve = VirtualShadowRetirementReserve(state.PhysicalPages, framesInFlight);
            const auto* work = frame.AllocatePassData<std::vector<VirtualShadowPageWork>>(
                state.Cache.Plan(demand, sequence, completed, retirementReserve));
            frame.MarkOutput(atlas, RenderGraph::RGImageLayout::ShaderReadOnly);
            if (minMaxAtlas.IsValid())
                frame.MarkOutput(minMaxAtlas, RenderGraph::RGImageLayout::ShaderReadOnly);
            state.Plan = {*work, state.PhysicalPages - retirementReserve, atlas, minMaxAtlas, physical, physicalMinMax,
                          state.Generation, state.AtlasGeneration, {}};
            state.Plan.For.Stamp(frame);
            state.DirectionalPagesResident =
                state.CapturedSequence > 0 && VirtualShadowDirectionalCoarsestDemandedLevelResident(*work);
        }
    }

    uint64_t reservation = 0;
    const auto slot = state.Feedback.ReserveWrite(frame, ViewState::FeedbackSnapshot{layout, sequence}, reservation);
    if (!slot.IsValid())
        return state.Plan;
    const size_t bytes = layout.WordCount * sizeof(uint32_t);
    const auto destination = frame.ImportExternalBuffer(passName, slot, bytes);
    if (!destination.IsValid())
        return state.Plan;
    const uint64_t generation = state.Generation;
    auto* copied = frame.AllocatePassData<bool>(false);
    frame.AddPass(passName, Rendering::PassPhase::kDefault,
        [this, view, generation, requests, destination, slot, reservation, copied](RenderGraph::RGPassBuilder& builder)
        {
            builder.Read(requests, RenderGraph::RGBufferRead::CopySrc);
            builder.Write(destination, RenderGraph::RGBufferWrite::CopyDst);
            builder.PreventCulling();
            builder.OnSubmitted([this, view, generation, slot, reservation, copied]
            {
                const auto found = m_Views.Find(view);
                if (*copied && found && (*found)->Generation == generation)
                    (*found)->Feedback.MarkRecorded(slot, reservation);
            });
        },
        [requests, destination, bytes, marked, copied, feedback = &state.Feedback, slot]
        (RenderGraph::RGContext& context)
        {
            if (!*marked || !context.Cmd)
                return;
            const auto source = context.GetBuffer(requests);
            const auto target = context.GetBuffer(destination);
            if (!source.IsValid() || !target.IsValid())
                return;
            context.Cmd->CopyBuffer(source, target, bytes);
            feedback->RecordResolve(context.Cmd, slot);
            *copied = true;
        });
    return state.Plan;
}
} // namespace GameEngine::Engine::Renderer
