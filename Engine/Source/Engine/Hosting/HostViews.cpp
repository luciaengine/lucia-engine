#include "Engine/Hosting/HostViews.h"

#include "ECS/World.h"
#include "ECSModules/Rendering/Systems/RenderExtractionSystem.h"
#include "Engine/Hosting/HostCubeCaptures.h"
#include "Engine/Rendering/AntiAliasing.h"
#include "Engine/Rendering/Camera.h"
#include "Engine/Rendering/CameraExposureHelpers.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Passes/MipChainPass.h"
#include "Rendering/Passes/ViewCompositePass.h"

#include "../Rendering/Systems/CameraExposureStamp.h"

#include <algorithm>
#include <cassert>
#include <memory>

namespace GameEngine
{
namespace RG = Rendering::RenderGraph;

namespace
{
constexpr uint32 kTargetViewSamples = 4;
// A target view's linear exposure: the reference white (203 nits) stores as 1, the scene-linear value a later view
// samples.
constexpr float32 kTargetViewExposure = 1.0f;
constexpr ColorLinear kTransparent{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Rendering::TextureFormat kCanvasFormat = Rendering::TextureFormat::R16G16B16A16_FLOAT;
constexpr uint32 kCanvasUsage = static_cast<uint32>(Rendering::TextureUsage::RenderTarget) |
                                static_cast<uint32>(Rendering::TextureUsage::ShaderResource) |
                                static_cast<uint32>(Rendering::TextureUsage::TransferSrc);

bool IsTargetView(const HostViewRecord& record)
{
    return record.Target.IsValid();
}

// A whole-destination clear: the composite's load clears every pixel before its draws.
bool ClearsWholeDestination(const HostViewRecord& record)
{
    return record.Clear.has_value() && record.Scissor.IsEmpty();
}

void DeclareCanvasClear(RG::RGFrame& frame, RG::RGTexture canvas)
{
    frame.AddPass(
        "HostViews.CanvasClear", Rendering::PassPhase::kFinalize,
        [canvas](RG::RGPassBuilder& pass)
        {
            RG::RGAttachmentOps ops{};
            ops.Load = RG::RGLoadOp::Clear;
            ops.Store = RG::RGStoreOp::Store;
            ops.Clear.Color = kTransparent;
            pass.AttachColor(0, canvas, ops);
        },
        [](RG::RGContext&) {});
}
} // namespace

HostViews::HostViews(Engine::Renderer::RenderServices& renderServices)
    : m_RenderServices(renderServices), m_Targets(renderServices),
      m_CubeCaptures(std::make_unique<HostCubeCaptures>(renderServices, m_Targets))
{
}

HostViews::~HostViews()
{
    for (PooledView& pooled : m_Pool)
        ReleasePooledView(pooled);
}

void HostViews::Record(const HostViewRecord& record)
{
    if (record.Viewport.IsEmpty())
    {
        assert(false && "HostViews::Record: the viewport is empty");
        Logger::Log::Error("HostViews: a view with an empty viewport is not drawn; give the viewport a width and a height");
        return;
    }
    m_Records.push_back(record);
}

void HostViews::RecordCubeCapture(const HostCubeCaptureRecord& record)
{
    m_CubeCaptures->Record(record);
}

bool HostViews::HasRecords() const
{
    return !m_Records.empty() || m_CubeCaptures->HasPending();
}

const HostViewRecord* HostViews::SingleCanvasView(uint32 canvasWidth, uint32 canvasHeight) const
{
    if (m_Records.size() != 1 || m_CubeCaptures->HasPending())
        return nullptr;
    const HostViewRecord& record = m_Records.front();
    const Mathematics::RectInt canvas{0, 0, static_cast<int32_t>(canvasWidth), static_cast<int32_t>(canvasHeight)};
    if (IsTargetView(record) || record.Viewport != canvas || !record.Scissor.IsEmpty())
        return nullptr;
    return &record;
}

size_t HostViews::AcquirePooledView(const HostViewRecord& record)
{
    // A view recorded twice in one frame takes a second pooled view: each draw keeps its own targets. The key has
    // no viewport position: a view that moves keeps its view, its history and its targets.
    for (size_t index = 0; index < m_Pool.size(); ++index)
    {
        const PooledView& pooled = m_Pool[index];
        if (pooled.View != 0 && pooled.LastFrame != m_FrameCount && pooled.Camera == record.Camera &&
            pooled.Target == record.Target && pooled.Width == record.Viewport.Width &&
            pooled.Height == record.Viewport.Height)
            return index;
    }
    Engine::Renderer::ViewRegistry& views = m_RenderServices.Views();
    PooledView pooled{};
    pooled.Camera = record.Camera;
    pooled.Target = record.Target;
    pooled.Width = record.Viewport.Width;
    pooled.Height = record.Viewport.Height;
    pooled.CameraId = views.AllocateCamera("HostViews.Camera");
    // On demand: a pooled view that a frame does not record sleeps.
    pooled.View = views.AllocateView("HostViews.View", pooled.CameraId, Rendering::ViewPurpose::Game,
                                     Rendering::ViewParticipation::OnDemand);
    const std::string prefix = "HostViews.View" + std::to_string(pooled.View);
    pooled.ColorName = prefix + ".Color";
    pooled.DepthName = prefix + ".Depth";
    pooled.ResolveName = prefix + ".Resolve";
    const auto freeSlot = std::find_if(m_Pool.begin(), m_Pool.end(), [](const PooledView& p) { return p.View == 0; });
    if (freeSlot != m_Pool.end())
    {
        *freeSlot = std::move(pooled);
        return static_cast<size_t>(freeSlot - m_Pool.begin());
    }
    m_Pool.push_back(std::move(pooled));
    return m_Pool.size() - 1;
}

void HostViews::PrepareTargetView(const FrameView& view, uint64 worldId, const Components::Camera& camera)
{
    Engine::Renderer::ViewRegistry& views = m_RenderServices.Views();
    const PooledView& pooled = m_Pool[view.Pooled];
    // MSAA only: no temporal state a target's view could share with a canvas view of the same camera.
    views.SetViewAntiAliasing(pooled.View, false,
                              view.Samples > 1 ? Engine::Renderer::AntiAliasingMode::MSAA
                                               : Engine::Renderer::AntiAliasingMode::Off,
                              m_RenderServices.GetTaaSequenceLength());
    // The camera owns its exposure: the target's sensor is the camera's, pinned to a fixed exposure of 1, so the
    // camera's lens and DoF carry through and reference white stores as 1.
    Engine::Renderer::ViewRegistry::CameraExposure exposure = Engine::Renderer::ToCameraExposure(camera);
    exposure.Mode = static_cast<int32>(Components::ExposureMode::Fixed);
    exposure.Exposure = kTargetViewExposure;
    views.SetCameraExposure(pooled.CameraId, exposure);
    // Scene-linear, as a texture a later view samples: no look, and no screen-space or temporal effect. The override
    // replaces the world's settings whole, so it carries the exposure itself, not the world's default sensor.
    views.ClearViewPostProcessOverride(pooled.View);
    Engine::Renderer::PostProcessSettings post = m_RenderServices.GetEffectivePostProcessSettings(pooled.View, worldId);
    // The world's compensation grades the canvas's sensor; the target's exposure is the fixed 1 above.
    post.ExposureCompensationEv = 0.0f;
    Engine::Renderer::ApplyCameraExposure(post, exposure);
    post.ViewOutput = Engine::Renderer::PostProcessViewOutput::NoLook;
    post.AOIntensity = 0.0f;
    post.SSSRIntensity = 0.0f;
    post.VolumetricFogIntensity = 0.0f;
    post.DisableBloom();
    views.SetViewPostProcessOverride(pooled.View, post);
}

void HostViews::PrepareViews(ECS::World& world, uint32 canvasWidth, uint32 canvasHeight)
{
    m_CanvasWidth = canvasWidth;
    m_CanvasHeight = canvasHeight;
    m_FrameViews.clear();
    m_CubeCaptures->Arm(world.GetWorldId());
    Engine::Renderer::ViewRegistry& views = m_RenderServices.Views();
    std::vector<Rendering::ViewId> lateViews;
    std::vector<Rendering::ViewId> lateCanvasViews;
    for (const HostViewRecord& record : m_Records)
    {
        const std::optional<Engine::Renderer::Camera> camera = Engine::Renderer::FindCamera(world, record.Camera);
        if (!camera)
        {
            if (!m_WarnedMissingCamera)
            {
                m_WarnedMissingCamera = true;
                Logger::Log::Warning("HostViews: a recorded view names an entity with no Camera; the view is not drawn");
            }
            continue;
        }
        if (IsTargetView(record) && !m_Targets.IsAlive(record.Target))
            continue;
        FrameView view{};
        view.Record = record;
        view.Pooled = AcquirePooledView(record);
        PooledView& pooled = m_Pool[view.Pooled];
        pooled.LastFrame = m_FrameCount;
        // Views allocated or woken after RenderExtractionSystem::Update lack this frame's
        // submissions, batch keys and (for canvas views) per-view exposure stamp.
        const bool needsExtraction = !views.IsViewExtractionCurrent(pooled.View);
        const uint32 width = static_cast<uint32>(record.Viewport.Width);
        const uint32 height = static_cast<uint32>(record.Viewport.Height);
        const Engine::Renderer::GameCameraViewState state = Engine::Renderer::ApplyGameCameraToView(
            m_RenderServices, pooled.View, pooled.CameraId, *camera, world.GetWorldId(), width, height);
        view.Samples = state.SampleCount;
        if (IsTargetView(record))
        {
            view.Samples = record.Samples > 1 ? kTargetViewSamples : 1u;
            PrepareTargetView(view, world.GetWorldId(), camera->params);
        }
        if (record.Layers)
            views.SetViewRenderLayerMask(pooled.View, *record.Layers);
        Rendering::ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearColorValue = record.Clear.value_or(kTransparent);
        clear.clearDepth = true;
        clear.clearDepthValue = Rendering::ReverseZ::kClearFar;
        views.SetViewClearConfig(pooled.View, clear);
        // Forward+ lighting reads the view's light buffer.
        m_RenderServices.WriteViewLightBuffer(pooled.View);
        if (needsExtraction)
        {
            lateViews.push_back(pooled.View);
            if (!IsTargetView(record))
                lateCanvasViews.push_back(pooled.View);
        }
        m_FrameViews.push_back(view);
    }
    if (!lateViews.empty())
        Engine::Renderer::ExtractLateViews(world, m_RenderServices, lateViews, lateCanvasViews);
}

void HostViews::DeclareTargets(RG::RGFrame& frame, Engine::Renderer::FrameOrchestrator::FrameGraphBuildParamsRG& params)
{
    m_ViewTargets.clear();
    m_StageEnds.clear();
    m_Canvas = {};
    m_CanvasWritten = false;
    Rendering::IDevice* device = m_RenderServices.GetDevice();
    if (!device)
        return;
    if (device->BuildsPipelineRequestsOffCallingThread())
    {
        for (const FrameView& view : m_FrameViews)
        {
            const bool target = IsTargetView(view.Record);
            const Rendering::TextureFormat dstFormat =
                target ? m_Targets.Format(view.Record.Target) : kCanvasFormat;
            if (dstFormat == Rendering::TextureFormat::Unknown)
                continue;
            Rendering::PipelineFormatKey formats{};
            formats.ColorFormats[0] = dstFormat;
            formats.ColorCount = 1u;
            formats.RasterizationSamples = 1u;
            const Rendering::Passes::ViewCompositeBlend blend =
                view.Record.Clear ? Rendering::Passes::ViewCompositeBlend::Replace
                                  : Rendering::Passes::ViewCompositeBlend::PremultipliedOver;
            const bool fillsRect = view.Record.Clear.has_value() && !view.Record.Scissor.IsEmpty();
            Rendering::Passes::RequestViewCompositePipelines(*device, formats, blend, fillsRect);
            if (target && m_Targets.HasMipmaps(view.Record.Target))
                Rendering::Passes::RequestMipChainPipeline(*device, formats);
        }
    }
    m_CubeStage = m_CubeCaptures->HasFed();
    if (m_CubeStage)
        m_StageEnds.push_back(0u);
    const Rendering::TextureFormat depthFormat = device->GetCapabilities().preferredDepthAndStencilFormat;
    for (size_t index = 0; index < m_FrameViews.size(); ++index)
    {
        const FrameView& view = m_FrameViews[index];
        const PooledView& pooled = m_Pool[view.Pooled];
        const Engine::Renderer::Pipeline::ViewTargetNamesRG names{pooled.ColorName.c_str(), pooled.DepthName.c_str(),
                                                                  pooled.ResolveName.c_str()};
        m_ViewTargets.push_back(Engine::Renderer::Pipeline::ImportViewTargetsRG(
            frame, pooled.View, names, static_cast<uint32>(view.Record.Viewport.Width),
            static_cast<uint32>(view.Record.Viewport.Height), view.Samples, depthFormat));
        // A render target's write ends the stage: a later view can sample it.
        if (IsTargetView(view.Record) && index + 1 < m_FrameViews.size())
            m_StageEnds.push_back(static_cast<uint32_t>(index + 1));
    }
    if (m_ViewTargets.empty() && !m_CubeStage)
        return;
    if (HasCanvasView())
        m_Canvas = frame.CreateTexture(
            "HostViews.Canvas", Engine::Renderer::Pipeline::MakeViewTargetDescRG(
                                    "HostViews.Canvas", std::max(1u, m_CanvasWidth), std::max(1u, m_CanvasHeight),
                                    kCanvasFormat, kCanvasUsage, 1u));
    if (!m_ViewTargets.empty())
        m_StageEnds.push_back(static_cast<uint32_t>(m_ViewTargets.size()));
    params.ViewTargets = m_ViewTargets;
    params.ViewStages.Ends = m_StageEnds;
    params.ViewStages.OnStageDeclared = [this](RG::RGFrame& stageFrame, uint32_t stage)
    { DeclareStageComposites(stageFrame, stage); };
    params.ViewStages.OnFrameDeclared = [this](RG::RGFrame& frame) { DeclareCubeCaptures(frame); };
}

RG::RGTexture HostViews::CanvasImage(RG::RGFrame& frame)
{
    // A canvas view whose pipeline gave no image writes nothing: the canvas is still cleared.
    if (m_Canvas.IsValid() && !m_CanvasWritten)
    {
        DeclareCanvasClear(frame, m_Canvas);
        m_CanvasWritten = true;
    }
    return m_Canvas;
}

bool HostViews::HasCanvasView() const
{
    return std::any_of(m_FrameViews.begin(), m_FrameViews.end(),
                       [](const FrameView& view) { return !IsTargetView(view.Record); });
}

void HostViews::DeclareStageComposites(RG::RGFrame& frame, uint32 stage)
{
    const size_t begin = stage == 0 ? 0u : m_StageEnds[stage - 1];
    for (size_t index = begin; index < m_StageEnds[stage]; ++index)
        DeclareComposite(frame, index);
}

void HostViews::DeclareComposite(RG::RGFrame& frame, size_t frameView)
{
    const FrameView& view = m_FrameViews[frameView];
    const Rendering::ViewId viewId = m_Pool[view.Pooled].View;
    const RG::RGTexture image = m_RenderServices.GetPipelineOutputRG(frame, viewId).Out;
    if (!image.IsValid())
        return;
    const bool target = IsTargetView(view.Record);
    RG::RGTexture destination = target ? m_Targets.Import(view.Record.Target, frame) : m_Canvas;
    if (!destination.IsValid())
        return;

    Rendering::Passes::ViewCompositeParamsRG composite{};
    composite.Source = image;
    composite.Destination = destination;
    composite.Viewport = view.Record.Viewport;
    composite.Scissor = view.Record.Scissor;
    composite.FlipRows = target;
    composite.Blend = view.Record.Clear ? Rendering::Passes::ViewCompositeBlend::Replace
                                        : Rendering::Passes::ViewCompositeBlend::PremultipliedOver;
    composite.Clear = view.Record.Clear;
    // The canvas starts each frame transparent, as a drawing buffer that is not preserved does.
    if (!target && !m_CanvasWritten && !ClearsWholeDestination(view.Record))
        DeclareCanvasClear(frame, m_Canvas);
    if (!target)
        m_CanvasWritten = true;
    if (!Rendering::Passes::AddViewCompositePassRG(frame, composite, target ? "HostViews.TargetComposite"
                                                                             : "HostViews.CanvasComposite")
             .IsValid())
        return;
    if (!target)
        return;

    const std::span<const Rendering::TextureViewHandle> mipViews = m_Targets.MipViews(view.Record.Target);
    if (!mipViews.empty())
        Rendering::Passes::AddMipChainPassesRG(frame, {destination, mipViews}, "HostViews.TargetMips");
    m_Targets.MarkWritten(view.Record.Target, frame, destination);
    // Every later view's world pass may sample the target: its declared read takes an edge from this write.
    for (size_t later = frameView + 1; later < m_FrameViews.size(); ++later)
        m_RenderServices.EmitForwardSampledRead(frame, m_Pool[m_FrameViews[later].Pooled].View, destination);
}

void HostViews::DeclareCubeCaptures(RG::RGFrame& frame)
{
    // Every view's world pass may sample a cube: its declared read takes an edge from the capture's write.
    for (const RG::RGTexture cube : m_CubeCaptures->Declare(frame))
        for (const FrameView& view : m_FrameViews)
            m_RenderServices.EmitForwardSampledRead(frame, m_Pool[view.Pooled].View, cube);
}

void HostViews::EndFrame()
{
    ++m_FrameCount;
    m_CubeCaptures->EndFrame();
    m_CubeStage = false;
    m_Canvas = {};
    m_Records.clear();
    m_FrameViews.clear();
    m_ViewTargets.clear();
    m_StageEnds.clear();
    for (PooledView& pooled : m_Pool)
        if (pooled.View != 0 && m_FrameCount - pooled.LastFrame > kRetireFrames)
            ReleasePooledView(pooled);
}

void HostViews::ReleasePooledView(PooledView& pooled)
{
    if (pooled.View == 0)
        return;
    Engine::Renderer::ViewRegistry& views = m_RenderServices.Views();
    views.ClearViewPostProcessOverride(pooled.View);
    views.ReleaseView(pooled.View);
    views.ReleaseCamera(pooled.CameraId);
    pooled = PooledView{};
}

} // namespace GameEngine
