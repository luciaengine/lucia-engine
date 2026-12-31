#include "Engine/Rendering/MirrorCaptureView.h"
#include "Engine/Rendering/Pipeline/Nodes/ViewParamsUploadNode.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Core/ViewParamsLayout.h"

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;
void ReleaseMirrorCaptureView(RenderServices& services, MirrorCaptureView& capture)
{
    if (capture.View) services.Views().ReleaseView(capture.View);
    if (capture.Camera) services.Views().ReleaseCamera(capture.Camera);
    capture = {};
}
void UpdateMirrorCaptureView(RenderServices& services, const ViewDesc& mainView,
                             const CameraData& reflected, uint32_t mask, MirrorCaptureView& capture)
{
    // mainView can point into the registry's storage; copy before allocating.
    const auto world = mainView.worldId;
    const auto ranges = services.Views().FindCameraRanges(mainView.cameraId);
    const auto layers = Rendering::RenderLayerMask{mainView.renderLayerMask.Bits & mask};
    capture.SourceView = mainView.id;
    if (!capture.View)
    {
        capture.Camera = services.Views().AllocateCamera("Mirror Capture Camera");
        capture.View = services.Views().AllocateView("Mirror Capture", capture.Camera,
            ViewPurpose::UtilityCapture, ViewParticipation::OnDemand);
        services.Views().SetViewActiveRenderPipeline(capture.View, false);
        services.Views().SetViewWorldPassFlipY(capture.View, true);
        services.Views().SetViewSchedulesOwnScatter(capture.View);
        services.Views().PerView(capture.View).SchedulesOwnWorldBucketer = true;
    }
    services.Views().SetViewWorldId(capture.View, world);
    services.Views().SetViewRenderLayerMask(capture.View, layers);
    services.Views().SetCameraData(capture.Camera, reflected, ranges);
    // Forward the source view's post-process override so capture exposure/EV matches the main view.
    // Use capture.SourceView (copied before AllocateView) and copy the settings before inserting.
    if (const PostProcessSettings* ppOverride = services.Views().FindViewPostProcessOverride(capture.SourceView))
    {
        const PostProcessSettings overrideCopy = *ppOverride;
        services.Views().SetViewPostProcessOverride(capture.View, overrideCopy);
    }
    else
    {
        services.Views().ClearViewPostProcessOverride(capture.View);
    }
}
bool PrepareMirrorCaptureView(Pipeline::ViewDeclare& d, const MirrorCaptureView& capture)
{
    return PrepareMirrorCaptureView(d, capture, {});
}
bool PrepareMirrorCaptureView(Pipeline::ViewDeclare& d, const MirrorCaptureView& capture,
                              RenderGraph::RGBuffer visibility)
{
    auto& rs = d.Services;
    if (!capture.View) return false;
    rs.Views().RequestViewFrame(capture.View);
    if (!rs.Views().IsViewExtractionCurrent(capture.View)) return false;
    rs.WriteViewLightBuffer(capture.View);
    rs.BuildWorldBatchKeysForView(capture.View);
    if (!visibility.IsValid()) return rs.ScheduleBucketerDispatchesForView(d.Frame, capture.View);
    const uint8_t cascade[] = {Rendering::GPUDrawStreamBuilder::kCascadeIndexNone};
    return rs.ScheduleBucketerDispatchesForViewSlices(d.Frame, capture.View, cascade, visibility);
}
bool DeclareMirrorCaptureWorld(Pipeline::ViewDeclare& d, const MirrorCaptureView& capture,
    RenderGraph::RGTexture color, RenderGraph::RGTexture depth, RenderGraph::RGTexture resolve)
{
    auto& rs = d.Services;
    ViewClearConfig clear{};
    clear.clearColor = true;
    clear.clearColorValue.a = 0.0f;
    clear.clearDepth = true;
    clear.clearDepthValue = ReverseZ::kClearFar;
    rs.Views().SetViewClearConfig(capture.View, clear);
    rs.EmitProducerForwardCommandsForView(capture.View, ForwardEmitPurpose::PlanarReflectionCapture, &d.Frame);
    RenderServices::WorldPassTargetsRG targets{};
    targets.Color = color;
    targets.Depth = depth;
    targets.Resolve = resolve;
    // No prepass: never let a material sample its own in-flight depth attachment.
    targets.DepthResolved = d.Frame.ImportExternalTexture("MirrorCapture.SceneDepthFallback",
        rs.GetAreaShadowFallbackTexture(), ResourceState::ShaderResource, TextureFormat{});
    if (!targets.DepthResolved.IsValid()) return false;
    auto keywords = MaterialKeyword::Instanced | MaterialKeyword::IBL;
    const bool sharedShadows = rs.ShareDirectionalShadowsRG(d.Frame, capture.SourceView, capture.View);
    if (sharedShadows)
        keywords = keywords | MaterialKeyword::Shadows;
    // Share the declaring view's ExposureHistory so planar mirror captures render at
    // the same pre-exposure P as the main HDR target (prevents blown-out white reflections
    // under physical EV exposure).
    if (const auto exposure = d.ResolveBuffer(Pipeline::Names::Res::ExposureHistory); exposure.IsValid())
        d.PublishBufferForView(capture.View, Pipeline::Names::Res::ExposureHistory, exposure);
    // Publish ViewParams for the utility capture view so display-referred emissives and
    // camera-dependent shaders resolve the source view's physical EV exposure instead of
    // RenderServices.Fallback.ViewParams (Exposure=1.0).
    if (const ViewDesc* captureDesc = rs.Views().FindViewDesc(capture.View))
    {
        const auto& colorDesc = d.Frame.Graph().ResourceDesc(color.Id);
        const PostProcessSettings& post = rs.GetEffectivePostProcessSettings(capture.View, captureDesc->worldId);
        Rendering::ViewParamsUBO ubo{};
        if (Pipeline::Nodes::ViewParamsUploadNode::Build(
                d.Frame, rs, capture.View, colorDesc.Width, colorDesc.Height, colorDesc.Width, post, ubo))
        {
            if (auto vpAlloc = d.Frame.AllocUpload<Rendering::ViewParamsUBO>(); vpAlloc.Valid())
            {
                *vpAlloc.Ptr = ubo;
                d.PublishBufferForView(capture.View, Pipeline::Names::Res::ViewParams,
                                       {vpAlloc.Buffer, vpAlloc.Offset, sizeof(Rendering::ViewParamsUBO), {}});
            }
        }
    }
    const auto pass = rs.AddWorldPassForView(d.Frame, capture.View, targets, keywords).Pass;
    if (!pass.IsValid())
        return false;

    d.Frame.SetGraphicsPipelineSpecialization(pass, capture.ResolveForwardSpecialization(rs, sharedShadows));
    return true;
}

std::shared_ptr<const SpecializationConstants> MirrorCaptureView::ResolveForwardSpecialization(
    RenderServices& services, bool sharedShadows) const
{
    const auto* view = services.Views().FindViewDesc(View);
    if (!view)
        return {};
    // The mirror borrows the source shadow map. Its shader must still read the
    // filter from that map's uniforms when the views resolve different filters.
    if (sharedShadows)
    {
        const auto* shadows = services.GetFeature<ShadowMapRenderFeature>();
        if (shadows && shadows->ResolveEffectiveFilterQuality(services, SourceView) !=
                       shadows->ResolveEffectiveFilterQuality(services, View))
            return {};
    }
    return m_ForwardSpecialization.Resolve(services, *view);
}
}
