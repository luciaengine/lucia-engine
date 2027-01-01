#include "Ocean/OceanPlanarReflection.h"

#include "Ocean/OceanFrameStamp.h"

#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/MirrorCaptureView.h"
#include "Engine/Rendering/Pipeline/ForwardFogKeywords.h"
#include "Engine/Rendering/Pipeline/Nodes/HeightFogParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/SkyRenderNode.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PlanarReflectionMath.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector3Int.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Core/ViewParamsLayout.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>

namespace GameEngine::Ocean
{

using namespace ::GameEngine::Rendering;
namespace RG = ::GameEngine::Rendering::RenderGraph;

namespace
{

// Scaled reflection colour: HDR so reflected highlights survive the Fresnel
// blend, with alpha as coverage (0 where nothing drew -> sky-dome fallback).
constexpr TextureFormat kReflectionColorFormat = TextureFormat::R16G16B16A16_FLOAT;

constexpr float kReflectionClipBiasMeters = 0.02f;

// Flip the mirror plane normal when the camera is submerged so the oblique near
// clip keeps the underwater seabed/pillars and clips above-water geometry.
glm::vec4 MirrorPlaneForCamera(const CameraData& main, float seaLevel)
{
    const auto eye = Engine::Renderer::CameraEye(main);
    return eye.Y < static_cast<double>(seaLevel)
        ? glm::vec4(0.0f, -1.0f, 0.0f, seaLevel)
        : glm::vec4(0.0f, 1.0f, 0.0f, -seaLevel);
}

// Publishes the mirror view's own ViewParams and, when the declaring view draws height fog, that fog from
// the water plane up: the reflection carries the haze between the water and the reflected point, and the
// water surface adds the haze in front of it. Returns the fog's pass keyword.
MaterialKeyword PublishMirrorViewBuffers(Engine::Renderer::Pipeline::ViewDeclare& d,
                                         OceanPlanarReflection::Mirror& mirror, float seaLevel,
                                         uint32_t width, uint32_t height)
{
    namespace Pipeline = Engine::Renderer::Pipeline;
    Engine::Renderer::RenderServices& services = d.Services;
    const Engine::Renderer::PostProcessSettings& post =
        services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);

    ViewParamsUBO viewParams{};
    if (!Pipeline::Nodes::ViewParamsUploadNode::Build(d.Frame, services, mirror.Capture.View, width, height, width,
                                                      post, viewParams))
        return MaterialKeyword::None;
    // The mirror draws with the declaring view's sky light keyword, so it takes that view's share as well.
    viewParams.ge_skyLight[0] = Pipeline::Nodes::DecideViewSkyLightShare(services, d.View.id);
    auto viewAlloc = d.Frame.AllocUpload<ViewParamsUBO>();
    if (!viewAlloc.Valid())
        return MaterialKeyword::None;
    *viewAlloc.Ptr = viewParams;
    mirror.ViewParamsBinding = {viewAlloc.Buffer, viewAlloc.Offset, sizeof(ViewParamsUBO), {}};
    d.PublishBufferForView(mirror.Capture.View, Pipeline::Names::Res::ViewParams, mirror.ViewParamsBinding);

    const MaterialKeyword fog = Pipeline::HeightFogPassKeyword(d);
    if (fog == MaterialKeyword::None)
        return fog;
    const CameraData* camera = services.Views().FindCameraData(mirror.Capture.Camera);
    Engine::Renderer::HeightFogParamsUBO fogParams{};
    Pipeline::Nodes::HeightFogParamsUploadNode::Build(services, d.View.id, post, camera, fogParams);
    Engine::Renderer::SetHeightFogStartPlane(
        seaLevel, camera ? Engine::Renderer::CameraRenderOriginSector(*camera) : Mathematics::Vector3Int{}, fogParams);
    auto fogAlloc = d.Frame.AllocUpload<Engine::Renderer::HeightFogParamsUBO>();
    if (!fogAlloc.Valid())
        return MaterialKeyword::None;
    *fogAlloc.Ptr = fogParams;
    const Engine::Renderer::Pipeline::PipelineBufferBindingRG mirrorFog{
        fogAlloc.Buffer, fogAlloc.Offset, sizeof(Engine::Renderer::HeightFogParamsUBO), {}};
    d.PublishBufferForView(mirror.Capture.View, Pipeline::Names::Res::HeightFogParams, mirrorFog);
    Pipeline::Nodes::SkyRenderNode::PatchHeightFogParamsWithSkyHorizonMean(d, mirror.Capture.View, mirrorFog);
    return fog;
}
} // namespace

OceanPlanarReflection::~OceanPlanarReflection()
{
    // The reflection views and cameras live in the RenderServices registry, which outlives this member. The
    // view-released handler goes first, so the mirror view releases below do not call back into this object.
    m_ViewReleased.Reset();
    for (auto& [viewId, mirror] : m_MirrorsByView)
        ReleaseMirror(*mirror);
    m_MirrorsByView.Clear();
    if (m_Device && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}

void OceanPlanarReflection::ReleaseMirror(Mirror& mirror)
{
    if (m_Device && mirror.ColorTexture.IsValid())
        m_Device->DestroyTexture(mirror.ColorTexture);
    mirror.ColorTexture = {};
    if (!m_RenderServices)
        return;
    Engine::Renderer::ReleaseMirrorCaptureView(*m_RenderServices, mirror.Capture);
}

void OceanPlanarReflection::ReleaseView(ViewId viewId)
{
    std::unique_ptr<Mirror>* slot = m_MirrorsByView.Find(viewId);
    if (!slot)
        return;
    // The release of the mirror's view below calls ReleaseView again with an id that keys no mirror.
    std::unique_ptr<Mirror> mirror = std::move(*slot);
    m_MirrorsByView.Erase(viewId);
    if (mirror)
        ReleaseMirror(*mirror);
}

const OceanPlanarReflection::Mirror* OceanPlanarReflection::Find(ViewId viewId) const
{
    const auto* mirror = m_MirrorsByView.Find(viewId);
    return mirror ? mirror->get() : nullptr;
}

void OceanPlanarReflection::AppendMirrorCullView(ViewId source, const CameraData& sourceCamera, float seaLevel,
                                                 std::vector<Engine::Renderer::ViewRegistry::DerivedCullView>& out) const
{
    const Mirror* mirror = Find(source);
    if (mirror == nullptr || mirror->Capture.View == 0)
        return;
    // DeclareForView declines a camera without a projection; so does the cull.
    if (sourceCamera.proj[0][0] == 0.0f && sourceCamera.proj[1][1] == 0.0f)
        return;
    out.push_back({mirror->Capture.View, MakeMirroredCamera(sourceCamera, seaLevel)});
}

void OceanPlanarReflection::EnsureCullViewProvider(Engine::Renderer::ViewRegistry& views,
                                                   Engine::Renderer::ViewRegistry::DerivedCullViewProvider provider)
{
    if (!m_CullViewProvider)
        m_CullViewProvider = views.RegisterDerivedCullViews(std::move(provider));
}

bool OceanPlanarReflection::IsReflectionView(ViewId viewId) const
{
    if (viewId == 0)
        return false;
    for (const auto& [mainViewId, mirror] : m_MirrorsByView)
        if (mirror->Capture.View == viewId)
            return true;
    return false;
}

CameraData OceanPlanarReflection::MakeMirroredCamera(const CameraData& main, float seaLevel)
{
    CameraData reflected{};
    if (!Engine::Renderer::MakeMirrorCaptureCamera(main, MirrorPlaneForCamera(main, seaLevel),
                                                   kReflectionClipBiasMeters, false, reflected))
        return {};
    return reflected;
}
bool OceanPlanarReflection::EnsureColorTexture(IDevice& device, Mirror& mirror, uint32_t width,
                                               uint32_t height)
{
    if (width == 0 || height == 0)
        return false;
    if (mirror.ColorTexture.IsValid() && width == mirror.Width && height == mirror.Height)
        return true;

    if (mirror.ColorTexture.IsValid())
        device.DestroyTexture(mirror.ColorTexture);
    mirror.ColorTexture = {};

    TextureDesc td{};
    td.width = width;
    td.height = height;
    td.depth = 1;
    td.mipLevels = 1;
    td.arrayLayers = 1;
    td.sampleCount = 1;
    td.format = static_cast<uint32_t>(kReflectionColorFormat);
    td.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    // Rests in ShaderResource so the surface's descriptor-direct sample sees a
    // stable layout and next frame's import starts from a defined state.
    td.initialState = ResourceState::ShaderResource;
    td.debugName = mirror.Name.c_str();
    mirror.ColorTexture = device.CreateTexture(td);
    if (!mirror.ColorTexture.IsValid())
        return false;
    mirror.Width = width;
    mirror.Height = height;

    if (!m_Sampler.IsValid())
    {
        const std::string samplerName = m_NamePrefix + "_PlanarReflection_Sampler";
        m_Sampler =
            device.CreateSampler(SamplerDesc::MaterialLinearClamp(samplerName.c_str()));
    }
    return m_Sampler.IsValid();
}

bool OceanPlanarReflection::DeclareForView(Engine::Renderer::Pipeline::ViewDeclare& d, float seaLevel,
                                           float resolutionScale)
{
    auto& rs = d.Services;
    auto* device = rs.GetDevice();
    if (!device)
        return false;
    m_Device = device;
    m_RenderServices = &rs;

    if (!m_ViewReleased)
        m_ViewReleased = rs.Views().RegisterViewReleased([this](ViewId viewId) { ReleaseView(viewId); });
    std::unique_ptr<Mirror>& slot = m_MirrorsByView.GetOrInsert(d.View.id);
    if (!slot)
    {
        slot = std::make_unique<Mirror>();
        slot->Name = m_NamePrefix + "_PlanarReflection_View" + std::to_string(d.View.id);
        slot->DepthName = slot->Name + "_Depth";
    }
    Mirror& mirror = *slot;
    mirror.Ready = {};
    mirror.ViewParamsBinding = {};

    // Copies, not references: d.View may be an element of the view registry's
    // view vector and FindCameraData points into its camera vector. The first
    // frame's UpdateMirrorCaptureView pushes to both, so nothing read after it may come from
    // a reference taken before it.
    const ViewDesc mainView = d.View;

    const CameraData* mainCamData = rs.Views().FindCameraData(mainView.cameraId);
    if (!mainCamData)
        return false;
    const CameraData mainCam = *mainCamData;
    // Uninitialized camera (e.g. a thumbnail before its first update): inverting a
    // zero projection produces NaNs that poison culling.
    if (mainCam.proj[0][0] == 0.0f && mainCam.proj[1][1] == 0.0f)
        return false;

    // Underwater cameras flip the clip plane to reflect the submerged seabed and pillars
    // instead of keeping the above-water clip.
    CameraData reflected{};
    if (!Engine::Renderer::MakeMirrorCaptureCamera(mainCam, MirrorPlaneForCamera(mainCam, seaLevel),
                                                   kReflectionClipBiasMeters, false, reflected))
        return false;
    // The shared capture view requests extraction while the mirror is active; when
    // reflections turn off the request lapses and the view stops costing extraction.
    // A refused bucketer or a stale extraction declines: the surface uses the sky dome.
    Engine::Renderer::UpdateMirrorCaptureView(rs, mainView, reflected, 0xFFFFFFFFu, mirror.Capture);

    const float scale = std::clamp(std::isfinite(resolutionScale) ? resolutionScale : 0.5f,
                                   0.125f, 1.0f);
    const uint32_t w = std::max(1u, static_cast<uint32_t>(
        std::ceil(static_cast<float>(d.RenderWidth) * scale)));
    const uint32_t h = std::max(1u, static_cast<uint32_t>(
        std::ceil(static_cast<float>(d.RenderHeight) * scale)));
    if (!EnsureColorTexture(*device, mirror, w, h))
        return false;

    // The texture exists before the prepare step, so a declined first frame still leaves it bound.
    if (!Engine::Renderer::PrepareMirrorCaptureView(d, mirror.Capture))
        return false;
    const MaterialKeyword fog = PublishMirrorViewBuffers(d, mirror, seaLevel, w, h);

    // Targets: the feature-owned colour (imported external, so the contributor can
    // bind it descriptor-direct on the surface draw) + a pooled depth (graph-
    // internal only; a transient would trip BuildPassResourcesRG's ge_sceneDepth
    // physical resolve, so use a persistent pool import like the thumbnail path).
    const RG::RGTexture color = d.Frame.ImportExternalTexture(
        mirror.Name.c_str(), mirror.ColorTexture, ResourceState::ShaderResource,
        kReflectionColorFormat);

    mirror.DepthFormat = rs.GetDepthFormat();
    TextureDesc dd{};
    dd.width = w;
    dd.height = h;
    dd.depth = 1;
    dd.mipLevels = 1;
    dd.arrayLayers = 1;
    dd.sampleCount = 1;
    dd.format = static_cast<uint32_t>(mirror.DepthFormat);
    dd.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
    dd.debugName = mirror.DepthName.c_str();
    const RG::RGTexture depth = d.Frame.ImportPersistentTexture(mirror.DepthName.c_str(), dd);
    if (!color.IsValid() || !depth.IsValid())
        return false;

    ViewClearConfig clear{};
    clear.clearColor = true;
    clear.clearColorValue.a = 0.0f;
    clear.clearDepth = true;
    clear.clearDepthValue = ReverseZ::kClearFar;
    rs.Views().SetViewClearConfig(mirror.Capture.View, clear);

    // Emit the registered forward producers for this view; the CBT terrain draws the declaring view's
    // tree of this frame. The meshes reflect through the bucketer stream above.
    rs.EmitProducerForwardCommandsForView(mirror.Capture.View, Engine::Renderer::ForwardEmitPurpose::PlanarReflection,
                                          &d.Frame);

    Engine::Renderer::RenderServices::WorldPassTargetsRG targets{};
    targets.Color = color;
    targets.Depth = depth;
    targets.DepthResolved = d.Frame.ImportExternalTexture(
        "MirrorCapture.SceneDepthFallback", rs.GetAreaShadowFallbackTexture(), ResourceState::ShaderResource,
        TextureFormat{});
    if (!targets.DepthResolved.IsValid())
        return false;
    if (fog != MaterialKeyword::None)
        targets.SkyBackdrop = d.ResolveTexture(Engine::Renderer::Pipeline::Names::Res::SkyBackdrop);
    // The declaring view's world pass keywords: this frame's if its world pass has declared, else last frame's.
    // Pre-exposure reads as 1 (no render graph), so the mirror stores absolute radiance and the water surface
    // applies the main view's P.
    const std::optional<MaterialKeyword> recorded = rs.GetWorldPassKeywords(mainView.id);
    const MaterialKeyword declared =
        recorded ? *recorded : rs.Views().GetViewDeclaredWorldPassKeywords(mainView.id).value_or(MaterialKeyword::None);
    const auto world = rs.AddWorldPassForView(d.Frame, mirror.Capture.View, targets,
                                              PlanarReflectionWorldPassKeywords(declared, fog));
    if (!world.Pass.IsValid())
        return false;
    d.Frame.SetGraphicsPipelineSpecialization(world.Pass, mirror.Capture.ResolveForwardSpecialization(rs, false));

    // The same-frame consumer (OceanSurface) declares its Sampled read via
    // ImportForSampling + the sampledTextures span — a real RAW edge that both
    // orders the surface after this mirror pass and lands the
    // RenderTarget->ShaderReadOnly transition before it records. MarkOutput
    // sink-anchors the hidden reflection span (bucketer -> world pass) against
    // culling and restores ShaderReadOnly on frames where the surface declines.
    d.Frame.MarkOutput(color, RG::RGImageLayout::ShaderReadOnly);

    mirror.Ready.Frame = d.Frame.FrameIndex();
    return true;
}

RG::RGTexture OceanPlanarReflection::ImportForSampling(RG::RGFrame& frame, ViewId viewId) const
{
    const Mirror* mirror = Find(viewId);
    if (!mirror || !mirror->IsReady(frame.FrameIndex()))
        return {};
    return frame.ImportExternalTexture(mirror->Name.c_str(), mirror->ColorTexture, ResourceState::ShaderResource,
                                       kReflectionColorFormat);
}

RG::RGTexture OceanPlanarReflection::ImportDepthForSampling(RG::RGFrame& frame, ViewId viewId) const
{
    const Mirror* mirror = Find(viewId);
    if (!mirror || !mirror->IsReady(frame.FrameIndex()) || mirror->Width == 0u || mirror->Height == 0u)
        return {};
    TextureDesc dd{};
    dd.width = mirror->Width;
    dd.height = mirror->Height;
    dd.depth = 1;
    dd.mipLevels = 1;
    dd.arrayLayers = 1;
    dd.sampleCount = 1;
    dd.format = static_cast<uint32_t>(mirror->DepthFormat);
    dd.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);
    dd.debugName = mirror->DepthName.c_str();
    return frame.ImportPersistentTexture(mirror->DepthName.c_str(), dd);
}

RG::RGTexture OceanPlanarReflection::ImportColorForOverlay(RG::RGFrame& frame, ViewId viewId) const
{
    return ImportForSampling(frame, viewId);
}

bool OceanPlanarReflection::GetMirrorViewParams(
    ViewId viewId, uint64 frameIndex, Engine::Renderer::Pipeline::PipelineBufferBindingRG& outViewParams) const
{
    const Mirror* mirror = Find(viewId);
    if (!mirror || !mirror->IsReady(frameIndex) || !mirror->ViewParamsBinding.IsValid())
        return false;
    outViewParams = mirror->ViewParamsBinding;
    return true;
}

} // namespace GameEngine::Ocean
