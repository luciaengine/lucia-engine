#include "Engine/Rendering/StagingViewPool.h"

#include "ECS/Entity.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderWorldHooks.h"
#include "Engine/Rendering/WorldDrawBuilder.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/NoneCullingStrategy.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Passes/TonemapPass.h"

#include <algorithm>
#include <cassert>

namespace GameEngine::Engine::Renderer
{
namespace
{
constexpr Rendering::TextureFormat kColorFormat = Rendering::TextureFormat::R16G16B16A16_FLOAT;

// Pool targets are keyed by size, so views of one size share one set within a frame.
std::string SizedTargetName(const char* base, uint32 width, uint32 height)
{
    return std::string(base) + "." + std::to_string(width) + "x" + std::to_string(height);
}

void RequestOutputTonemapPipeline(Rendering::IDevice* device)
{
    if (!device || !device->BuildsPipelineRequestsOffCallingThread())
        return;
    Rendering::PipelineFormatKey formats{};
    formats.ColorFormats[0] = kColorFormat;
    formats.ColorCount = 1u;
    formats.RasterizationSamples = 1u;
    Rendering::Passes::RequestTonemapPipeline(*device, formats);
}
} // namespace

struct StagingViewPool::Entry
{
    // The view that holds the entry; null while the entry is free.
    StagingView* Owner = nullptr;
    std::unique_ptr<ECS::World> World;
    Rendering::CameraId Camera = 0;
    Rendering::ViewId View = 0;
    Renderer::Camera CameraPose{};
    uint32 Width = 0;
    uint32 Height = 0;
    uint32 PreferredMaxSamples = 0;
    std::string DebugName;
    std::string UiTextureName;
    // Built when the name or the size changes, so a declared frame allocates no string.
    std::string ColorMsaaTargetName;
    std::string DepthTargetName;
    std::string HdrTargetName;
    std::string OutputName;
    // Valid while the entry is held.
    RenderTargetTextureHandle Output{};
};

StagingViewPool::StagingViewPool(RenderServices& renderServices)
    : m_RenderServices(renderServices), m_Outputs(renderServices)
{
}

StagingViewPool::~StagingViewPool()
{
    ViewRegistry& views = m_RenderServices.Views();
    for (const std::unique_ptr<Entry>& entry : m_Entries)
    {
        if (!entry->World)
            continue;
        if (entry->Owner)
            entry->Owner->Detach();
        views.ReleaseView(entry->View);
        views.ReleaseCamera(entry->Camera);
    }
}

StagingView StagingViewPool::Acquire(const StagingViewDesc& desc)
{
    assert(desc.Width > 0 && desc.Height > 0 && "StagingViewPool::Acquire: the size must be non-zero");
    const StagingViewHandle handle = m_Handles.Create();
    const uint64 index = handle.Index();
    if (index == m_Entries.size())
    {
        auto entry = std::make_unique<Entry>();
        entry->World = std::make_unique<ECS::World>();
        RegisterRenderWorldHooks(*entry->World);
        m_RenderServices.SetWorldExcludedFromGlobalIdleElision(entry->World->GetWorldId(), true);
        entry->UiTextureName = "staging_view_" + std::to_string(index);
        m_Entries.push_back(std::move(entry));
    }

    Entry& entry = *m_Entries[index];
    entry.Width = desc.Width;
    entry.Height = desc.Height;
    entry.PreferredMaxSamples = 0;
    entry.DebugName = desc.DebugName ? desc.DebugName : "Staging View";
    entry.OutputName = entry.DebugName + ".Output";
    entry.CameraPose = Camera{};
    entry.Output = m_Outputs.Create(RenderTargetTextureDesc{desc.Width, desc.Height, kColorFormat, false,
                                                            entry.OutputName.c_str()});
    UpdateTargetNames(entry);

    ViewRegistry& views = m_RenderServices.Views();
    if (entry.Camera == 0)
        entry.Camera = views.AllocateCamera(entry.DebugName.c_str());
    if (entry.View == 0)
    {
        // Every entity of a staging world is meant to render: no culling dispatch.
        entry.View = views.AllocateView(entry.DebugName.c_str(), entry.Camera, Rendering::ViewPurpose::EditorPreview,
                                        Rendering::ViewParticipation::OnDemand);
        views.SetViewCullingStrategy(entry.View, std::make_shared<Rendering::NoneCullingStrategy>());
        views.SetViewSchedulesOwnScatter(entry.View);
    }
    views.SetViewWorldId(entry.View, entry.World->GetWorldId());
    WriteCameraData(entry);
    RequestOutputTonemapPipeline(m_RenderServices.GetDevice());
    return StagingView(*this, handle);
}

void StagingViewPool::RetireEntry(Entry& entry)
{
    if (entry.World)
        m_RenderServices.SetWorldExcludedFromGlobalIdleElision(entry.World->GetWorldId(), false);
    ViewRegistry& views = m_RenderServices.Views();
    views.ReleaseView(entry.View);
    views.ReleaseCamera(entry.Camera);
    entry.View = 0;
    entry.Camera = 0;
    entry.World.reset();
}

void StagingViewPool::Release(StagingViewHandle handle)
{
    Entry& entry = Resolve(handle);
    entry.Owner = nullptr;
    entry.World->Clear();
    // The view's draw lists outlive the world's entities until the next extraction: drop them here.
    m_RenderServices.GetWorldDrawBuilder().ClearView(entry.View);
    m_Outputs.Destroy(entry.Output);
    entry.Output = {};
    m_RenderServices.Views().ClearViewPostProcessOverride(entry.View);
    m_RenderServices.Views().SetViewForcedLOD(entry.View, ViewRegistry::kAutomaticLod);
    // The manager never hands out an index again after its last generation.
    const bool retires = handle.Generation() == Rendering::Detail::kGenerationMask;
    m_Handles.Destroy(handle);
    if (retires)
        RetireEntry(entry);
}

bool StagingViewPool::IsAlive(StagingViewHandle handle) const
{
    return m_Handles.IsAlive(handle);
}

void StagingViewPool::SetOwner(StagingViewHandle handle, StagingView* owner)
{
    Resolve(handle).Owner = owner;
}

ECS::World& StagingViewPool::World(StagingViewHandle handle)
{
    return *Resolve(handle).World;
}

Rendering::ViewId StagingViewPool::View(StagingViewHandle handle) const
{
    return Resolve(handle).View;
}

void StagingViewPool::SetCamera(StagingViewHandle handle, const Camera& camera)
{
    Entry& entry = Resolve(handle);
    entry.CameraPose = camera;
    WriteCameraData(entry);
}

void StagingViewPool::Resize(StagingView& view, uint32 width, uint32 height)
{
    assert(width > 0 && height > 0 && "StagingViewPool::Resize: the size must be non-zero");
    Entry& entry = Resolve(view.m_Handle);
    if (entry.Width == width && entry.Height == height)
        return;
    entry.Width = width;
    entry.Height = height;
    m_Outputs.Resize(entry.Output, width, height);
    UpdateTargetNames(entry);
    WriteCameraData(entry);
}

uint32 StagingViewPool::RenderWidth(StagingViewHandle handle) const
{
    return Resolve(handle).Width;
}

uint32 StagingViewPool::RenderHeight(StagingViewHandle handle) const
{
    return Resolve(handle).Height;
}

void StagingViewPool::SetPreferredMaxSamples(StagingViewHandle handle, uint32 maxSamples)
{
    Resolve(handle).PreferredMaxSamples = maxSamples;
}

uint32 StagingViewPool::PreferredMaxSamples(StagingViewHandle handle) const
{
    return Resolve(handle).PreferredMaxSamples;
}

StagingWorldPassRG StagingViewPool::DeclareWorldPass(StagingViewHandle handle, Rendering::RenderGraph::RGFrame& frame,
                                                     Rendering::MaterialKeyword keywords)
{
    namespace RenderGraph = Rendering::RenderGraph;
    Entry& entry = Resolve(handle);
    StagingWorldPassRG result{};
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    if (!device)
        return result;
    RequestOutputTonemapPipeline(device);

    m_RenderServices.WriteViewLightBuffer(entry.View);
    m_RenderServices.BuildWorldBatchKeysForView(entry.View);
    // The bucketer twin records before the world pass: the record order gives the draw-stream
    // edge its direction, so the draws read this frame's buffers.
    if (!m_RenderServices.ScheduleBucketerDispatchesForView(frame, entry.View))
        return result;
    // Alpha 0, so the subject composites over the panel; reverse-Z far depth.
    m_RenderServices.Views().SetViewClearConfig(
        entry.View, Rendering::ViewClearConfig(/*clearColorIn=*/true, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f),
                                               /*clearDepthIn=*/true, Rendering::ReverseZ::kClearFar));

    // World targets are pool imports, not transients: the world pass resolves the physical
    // depth at declaration for ge_sceneDepth.
    const uint32 width = entry.Width;
    const uint32 height = entry.Height;
    const uint32 defaultSamples = std::max(1u, m_RenderServices.GetDefaultMSAASampleCount());
    const uint32 capped = entry.PreferredMaxSamples > 0
                              ? std::min(defaultSamples, entry.PreferredMaxSamples)
                              : defaultSamples;
    // WebGPU supports only 1x and 4x. Orbit previews cap MSAA at 2x, so
    // use a single sample for both their textures and their draw pipelines.
    const uint32 samples = device->GetAPI() == Rendering::GraphicsAPI::WebGPU && capped < 4u ? 1u : capped;
    const bool msaa = samples > 1u;
    // Without MSAA the single-sample colour is the HDR target.
    const Pipeline::ViewTargetNamesRG names{msaa ? entry.ColorMsaaTargetName.c_str() : entry.HdrTargetName.c_str(),
                                            entry.DepthTargetName.c_str(), entry.HdrTargetName.c_str()};
    const Pipeline::ViewTargetsRG imported = Pipeline::ImportViewTargetsRG(frame, entry.View, names, width, height,
                                                                           samples, m_RenderServices.GetDepthFormat());
    const RenderGraph::RGTexture hdr = msaa ? imported.Resolve : imported.Color;
    const RenderGraph::RGTexture depth = imported.Depth;
    if (!depth.IsValid() || !hdr.IsValid() || !imported.Color.IsValid())
        return result;

    // The world pass reads the camera upload at declaration.
    WriteCameraData(entry);
    RenderServices::WorldPassTargetsRG targets{};
    targets.Color = imported.Color;
    targets.Depth = depth;
    targets.Resolve = imported.Resolve;
    const RenderServices::WorldPassRG world = m_RenderServices.AddWorldPassForView(frame, entry.View, targets, keywords);
    if (!world.Pass.IsValid())
        return result;

    result.Color = world.EffectiveColor.IsValid() ? world.EffectiveColor : hdr;
    result.Depth = depth;
    result.Width = width;
    result.Height = height;
    return result;
}

bool StagingViewPool::DeclareOutput(StagingViewHandle handle, Rendering::RenderGraph::RGFrame& frame,
                                    Rendering::RenderGraph::RGTexture source,
                                    const Rendering::Passes::TonemapParams& params)
{
    namespace RenderGraph = Rendering::RenderGraph;
    Entry& entry = Resolve(handle);
    if (!source.IsValid())
        return false;
    const RenderGraph::RGTexture output = m_Outputs.Import(entry.Output, frame);
    if (!output.IsValid())
        return false;
    if (!Rendering::Passes::AddTonemapPassRG(frame, source, output, params, entry.OutputName.c_str()).IsValid())
        return false;
    m_Outputs.MarkWritten(entry.Output, frame, output);
    return true;
}

const std::string& StagingViewPool::UiTextureName(StagingViewHandle handle) const
{
    return Resolve(handle).UiTextureName;
}

Rendering::TextureHandle StagingViewPool::OutputTexture(StagingViewHandle handle) const
{
    return m_Outputs.Texture(Resolve(handle).Output);
}

uint32 StagingViewPool::OutputWidth(StagingViewHandle handle) const
{
    return m_Outputs.Width(Resolve(handle).Output);
}

uint32 StagingViewPool::OutputHeight(StagingViewHandle handle) const
{
    return m_Outputs.Height(Resolve(handle).Output);
}

uint64 StagingViewPool::OutputRevision(StagingViewHandle handle) const
{
    return m_Outputs.Revision(Resolve(handle).Output);
}

StagingViewPool::Entry& StagingViewPool::Resolve(StagingViewHandle handle)
{
    assert(IsAlive(handle) && "StagingViewPool: the handle was released or never acquired");
    return *m_Entries[handle.Index()];
}

const StagingViewPool::Entry& StagingViewPool::Resolve(StagingViewHandle handle) const
{
    assert(IsAlive(handle) && "StagingViewPool: the handle was released or never acquired");
    return *m_Entries[handle.Index()];
}

void StagingViewPool::WriteCameraData(Entry& entry)
{
    const float aspect = static_cast<float>(entry.Width) / static_cast<float>(entry.Height);
    m_RenderServices.Views().SetCameraData(entry.Camera, entry.CameraPose.ToCameraData(aspect),
                                           entry.CameraPose.ToCameraRanges());
}

void StagingViewPool::UpdateTargetNames(Entry& entry)
{
    entry.ColorMsaaTargetName = SizedTargetName("StagingView.ColorMSAA", entry.Width, entry.Height);
    entry.DepthTargetName = SizedTargetName("StagingView.Depth", entry.Width, entry.Height);
    entry.HdrTargetName = SizedTargetName("StagingView.HDRColor", entry.Width, entry.Height);
}

} // namespace GameEngine::Engine::Renderer
