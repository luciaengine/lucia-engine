#include "Engine/Rendering/Pipeline/Nodes/WorldRenderNode.h"
#include "Core/CpuProfiler.h"

#include "Core/Time.h"
#include "Engine/Rendering/CameraAspectRatio.h"
#include "Engine/Rendering/ContactShadowFeature.h"
#include "Engine/Rendering/DDGIProbeFeature.h"
#include "Engine/Rendering/IEnvironmentSource.h" // complete type for the feature's inline source members
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/ForwardFogKeywords.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/ReflectionsProvider.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/CameraSurfaceFeature.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureFeature.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"
#include "Engine/Rendering/VariableRateShadingFeature.h"
#include "Engine/Rendering/VirtualMaterial/VirtualMaterialRenderFeature.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowRenderFeature.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialKeywordDerivation.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
// The frame a view's sky light is decided for: the GPU scene's, so the per-view block and every colour pass of a
// frame share one decision; 0 (a decision at each call) without a GPU scene.
uint64_t SkyLightDecisionFrame(Engine::Renderer::RenderServices& services)
{
    const Rendering::GPUScene* scene = services.GetGPUScene();
    return scene ? static_cast<uint64_t>(scene->GetFrameIndex()) : 0u;
}
} // namespace

Rendering::MaterialKeyword ParseWorldPassKeywords(const std::string& passJson)
{
    Rendering::MaterialKeyword keywords = Rendering::MaterialKeyword::None;
    try
    {
        auto j = nlohmann::json::parse(passJson);
        if (j.is_object() && j.contains("keywords") && j["keywords"].is_array())
        {
            for (const auto& kw : j["keywords"])
            {
                if (!kw.is_string())
                    continue;
                const std::string& s = kw.get_ref<const std::string&>();
                if (s == "ForwardPlus")
                    keywords |= Rendering::MaterialKeyword::ForwardPlus;
                else if (s == "Instanced")
                    keywords |= Rendering::MaterialKeyword::Instanced;
                else if (s == "Shadows")
                    keywords |= Rendering::MaterialKeyword::Shadows;
                else if (s == "IBL")
                    keywords |= Rendering::MaterialKeyword::IBL;
            }
        }
    }
    catch (...)
    {
    }
    return keywords;
}

Rendering::MaterialKeyword DecideViewSkyLightKeyword(Engine::Renderer::RenderServices& services,
                                                     const Rendering::ViewDesc& view,
                                                     Rendering::MaterialKeyword passKeywords)
{
    auto* ibl = services.GetFeature<Engine::Renderer::ImageBasedLightingFeature>();
    if (!ibl)
        return Rendering::MaterialKeyword::None;
    return ibl->DecideSkyLightPassKeyword(passKeywords, services.Views(), view.id, SkyLightDecisionFrame(services),
                                          Time::GetCumulativeSeconds());
}

float DecideViewSkyLightShare(Engine::Renderer::RenderServices& services, Rendering::ViewId viewId)
{
    auto* ibl = services.GetFeature<Engine::Renderer::ImageBasedLightingFeature>();
    return ibl ? ibl->DecideSkyLightViewShare(services.Views(), viewId, SkyLightDecisionFrame(services),
                                              Time::GetCumulativeSeconds())
               : 0.0f;
}

Rendering::WorldPassViewState ReadWorldPassViewState(Engine::Renderer::RenderServices& services,
                                                     const Rendering::ViewDesc& view,
                                                     Rendering::MaterialKeyword passKeywords,
                                                     bool heightFogParamsPublished)
{
    Rendering::WorldPassViewState state;
    const PostProcessSettings& pp = services.GetEffectivePostProcessSettings(view.id, view.worldId);
    // GTAO is consumed when an AO PostProcessVolume or a ContactShadowReceiver is active for this
    // view; mirror AONode's gate so the StandardPBR variant (and the ge_gtao bind) match the producer.
    const auto* contactShadow = services.GetFeature<Engine::Renderer::ContactShadowFeature>();
    const auto* wdfFeature = services.GetFeature<Engine::Renderer::WorldDistanceFieldFeature>();
    const bool hasDfao = wdfFeature && wdfFeature->HasWorldData(view.worldId) &&
                         services.GetWorldShadowSettings(view.worldId).DistanceFieldAO &&
                         services.GetWorldShadowSettings(view.worldId).DistanceFieldAOIntensity > 1e-4f;
    state.AmbientOcclusion =
        pp.IsAOActive() || (contactShadow && contactShadow->HasReceiver(view.worldId)) || hasDfao;
    // The height fog is evaluated in every surface's own shader (forward_fog.glsl).
    state.HeightFog = HeightFogKeyword(pp, heightFogParamsPublished) != Rendering::MaterialKeyword::None;
    // DDGI replaces the IBL diffuse term (ibl.glsl), so only an IBL pass takes it, and only while a
    // converged volume lights this view's world.
    if (HasKeyword(passKeywords, Rendering::MaterialKeyword::IBL))
    {
        const bool ptActive = services.IsPathTracingActiveForWorld(view.worldId);
        auto* ddgi = services.GetFeature<Engine::Renderer::DDGIProbeFeature>();
        state.DDGI = !ptActive && ddgi && ddgi->HasConvergedVolume() &&
                     ddgi->GetActiveVolume().WorldId == view.worldId;
        state.SkyLight = DecideViewSkyLightKeyword(services, view, passKeywords);
    }
    // The Parallax steps debug view, per view. The variant cache keeps it off every material that
    // does not march (NarrowColorPassKeywords).
    state.ParallaxStepsView = services.Views().GetViewParallaxStepsView(view.id);
    // The WebGPU profile does not ship the blend resolve and cannot
    // multisample the R32_UINT ID attachment. Omit its material keyword too.
    const auto* device = services.GetDevice();
    if (const auto* blend = services.GetFeature<Engine::Renderer::SurfaceBlendFeature>();
        blend && (!device || device->GetAPI() != Rendering::GraphicsAPI::WebGPU))
        state.SurfaceBlend = blend->ShouldRunForView(view.worldId, pp);
    return state;
}

void ResolveViewVrsTargets(const ViewDeclare& d,
                           Rendering::RenderGraph::RGTexture& outShadingRate,
                           uint32_t& outTileW,
                           uint32_t& outTileH,
                           const Rendering::IRasterizationRateMap*& outRateMap)
{
    outRateMap = nullptr;
    const auto mode = ::GameEngine::Rendering::Passes::GetVrsMode();
    if (mode == ::GameEngine::Rendering::Passes::VrsMode::Off)
        return;

    IDevice* dev = d.Services.GetDevice();
    if (!dev)
        return;
    const auto& caps = dev->GetCapabilities();
    if (caps.supportsVariableRateShadingImage)
    {
        const RenderGraph::RGTexture rateImg = d.ResolveTexture(Names::View::VRSRateImage);
        if (rateImg.IsValid())
        {
            outShadingRate = rateImg;
            outTileW = caps.vrsTileWidth > 0u ? caps.vrsTileWidth : 16u;
            outTileH = caps.vrsTileHeight > 0u ? caps.vrsTileHeight : 16u;
        }
    }
    // Metal MTLRasterizationRateMap compresses rasterized fragments into a smaller physical sub-region of
    // the color/depth attachments, so attaching it to linear screen-space World/SortedTransparent passes
    // leaves the outer rim unshaded unless the pipeline allocates dedicated physical targets and runs a
    // screen-space VRR resolve pass afterward.
}

bool WorldRenderNode::Initialize(std::string nodeId, std::string nodeJson, std::string* /*outError*/)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);

    // colorResolveTarget is not parsed here: it is captured at blueprint-compile
    // time (RenderPipelineBlueprint::worldColorResolveTargetRef) and applied
    // per-view by RenderPipelineInstance::EnsureNodes.
    m_PassKeywords = ParseWorldPassKeywords(m_Json);
    m_ContactGIPyramid.Initialize(
        m_Id + ".ContactGIPyramid",
        R"({"reduce":"nearest","requiresPhaseB":false,"input":"View.DepthResolved","output":"View.ContactGIHiZ","poolName":"Pipeline.ContactGIHiZ.View"})",
        nullptr);

    return true;
}

void WorldRenderNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& ctx)
{
    ctx.Services.EnsureFeature<Engine::Renderer::VirtualMaterialRenderFeature>();
    ctx.Services.EnsureFeature<Engine::Renderer::RuntimeVirtualTextureFeature>();
    ctx.Services.EnsureFeature<Engine::Renderer::SurfaceBlendFeature>();
    m_ContactGIPyramid.Declare(instance, ctx);
}

void WorldRenderNode::DeclareForView(ViewDeclare& d)
{
    GE_CPU_PROFILE_SCOPE("World.Declare");
    if (auto* virtualMaterials = d.Services.GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>())
    {
        virtualMaterials->SubmitWorldDrawDemand(d.View.id, d.Services);
        virtualMaterials->DeclareForView(d.Frame, d.View.id, d.Services);
        const auto feedbackDepth = d.ViewDepthResolved.IsValid() ? d.ViewDepthResolved : d.ViewDepth;
        if (feedbackDepth.IsValid() && virtualMaterials->HasAdmittedBundles(d.View.id))
            virtualMaterials->RecordTileFeedbackPass(d.Frame, d.View.id, d.Services, feedbackDepth);
    }
    if (auto* rvt = d.Services.GetFeature<Engine::Renderer::RuntimeVirtualTextureFeature>())
        rvt->RecordDepthFeedback(d.Frame, d.View.id, d.Services,
                                 d.ViewDepthResolved.IsValid() ? d.ViewDepthResolved : d.ViewDepth);
    const bool targetPreExposed = d.ViewColor.IsValid() && d.IsPreExposed(d.ViewColor);
    d.Services.EmitFrameForwardCommandsForView(d.Frame, d.View.id, d.ResolveTexture(Names::View::ForestOcclusionHZB),
                                               targetPreExposed);
    if (!d.ViewColor.IsValid() && !d.ViewDepth.IsValid())
        return;
    if (d.ViewDepth.IsValid())
        d.Services.AddWorldLateNonOccludingDepthPrepassForView(d.Frame, d.View.id, d.ViewDepth);

    // Build the sorted transparent (Blend) draw set first so the opaque pass's
    // peel sees the active flag and drops those batches (T2). Empty-set early-out
    // costs nothing for views with no transparents.
    //
    // ONLY when this pipeline has the SortedTransparent node to drain it. The
    // drain relocated out of this node (S1), so a pipeline without that node
    // (debug-overlay / post-stack / preview / builtin-fallback / project-local
    // ForwardPlus copies) would peel Blend here and never draw it → vanish.
    // Skipping the build keeps the set inactive so the peel drops nothing and
    // Blend rides the batched path — same guard as PipelineHasTransmissivePass.
    if (d.PipelineHasSortedTransparentPass)
        d.Services.BuildSortedTransparentForView(d.View.id);

    // The pre-pass already applied the MSAA-off collapse onto ViewColor and
    // resolved the pipeline resolve target into ViewResolve; the arm does the
    // resolve three-way internally from these values.
    Engine::Renderer::RenderServices::WorldPassTargetsRG t{};
    t.Color = d.ViewColor;
    t.Depth = d.ViewDepth;
    t.Resolve = d.ViewResolve;
    t.BloomSampleDelta = d.ViewBloomSampleDelta;
    t.DepthResolved = d.ViewDepthResolved;
    t.HasMeshletOccluderDepth = d.ResolveTexture(Names::View::MeshletOcclusionDepth).IsValid();
    // The contact shadows march the occluders' depth, which has no grass heads (DepthResolveNode).
    t.OccluderDepthResolved = d.ViewOccluderDepthResolved;
    // Screen-space GTAO, published by the AmbientOcclusion node earlier in the
    // graph; invalid when absent (the binder falls back to the no-occlusion default).
    t.GTAO = d.ResolveTexture(Names::View::GTAO);
    t.SkyBackdrop = d.ResolveTexture(Names::Res::SkyBackdrop);
    t.ResolveFromPipeline = d.ResolveFromPipeline;
    ResolveViewVrsTargets(d, t.ShadingRateImage, t.ShadingRateTexelWidth, t.ShadingRateTexelHeight,
                          t.RasterizationRateMap);
    // Peel transmissive glass into the dedicated post-grab transmissive pass when this view has any
    // AND this pipeline actually has that pass; otherwise glass renders inline here via the env-cube
    // fallback (thumbnails, single-material previews, or any pipeline without the transmissive node)
    // instead of vanishing.
    const auto scope = (d.Services.HasTransmissionInView(d.View.id) && d.PipelineHasTransmissivePass)
                           ? Engine::Renderer::RenderServices::WorldPassDrawScope::OpaqueOnly
                           : Engine::Renderer::RenderServices::WorldPassDrawScope::All;
    Rendering::WorldPassViewState viewState = ReadWorldPassViewState(
        d.Services, d.View, m_PassKeywords, d.ResolveBuffer(Names::Res::HeightFogParams).IsValid());
    // Start the view's resolve and contact pipelines alongside the first probe solve.
    // The diffuse resolve can run while the optional contact passes are still warming.
    bool contactGIReady = true;
    if (d.View.purpose == ViewPurpose::EditorScene && HasKeyword(m_PassKeywords, MaterialKeyword::IBL))
    {
        auto* device = d.Services.GetDevice();
        auto* ddgi = d.Services.GetFeature<DDGIProbeFeature>();
        if (device && device->BuildsPipelineRequestsOffCallingThread() && ddgi &&
            ddgi->GetActiveVolume().Enabled && ddgi->GetActiveVolume().WorldId == d.View.worldId)
        {
            auto contact = PipelineBuildState::Warm;
            const auto resolve = ddgi->RequestGlossyResolvePipelinesAhead(&contact);
            const auto pyramid = ddgi->IsContactGIActive()
                                     ? m_ContactGIPyramid.RequestBuildPipelines(*device, d.RenderWidth, d.RenderHeight)
                                     : PipelineBuildState::Warm;
            if (resolve == PipelineBuildState::Pending || contact == PipelineBuildState::Pending ||
                pyramid == PipelineBuildState::Pending)
                d.Services.Views().RequestViewFrame(d.View.id);
            if (resolve != PipelineBuildState::Warm)
                viewState.DDGI = false;
            contactGIReady = contact == PipelineBuildState::Warm && pyramid == PipelineBuildState::Warm;
        }
    }
    // Materialize exposure history before the resolve so Contact GI can un-pre-expose
    // previous-frame scene color, and forward shaders can read the metered scale.
    const PipelineBufferBindingRG exposureHistory = d.ResolveBuffer(Names::Res::ExposureHistory);
    // The DDGI resolve's shading-normal history for this frame's world pass to
    // write (valid only on frames the resolve pass was declared).
    Rendering::RenderGraph::RGTexture shadingNormal{};
    if (viewState.DDGI)
    {
        if (auto* ddgi = d.Services.GetFeature<Engine::Renderer::DDGIProbeFeature>())
        {
            // Probe resolve: one compute pass per view, after the depth
            // prepass (it samples the 1-sample view depth), before this world
            // pass (which Reads its outputs). It carries the diffuse
            // irradiance and, with EnableGlossy, the two reflection lobes;
            // the forward consume has no gather of its own. Declares nothing
            // when the view cannot feed it (MSAA depth with no resolve) — the
            // consume then keeps the flat environment sample (the C0 UBO's
            // uParams2.w flag stays in sync, see GlossyResolveConsumeActive).
            // Published so the phase-B recover pass (ScatterBNode) binds the
            // same textures.
            const auto viewParams = d.ResolveBuffer(Names::Res::ViewParams);
            Rendering::RenderGraph::RGTexture contactGIHiZ{};
            if (contactGIReady && ddgi->IsContactGIActive())
            {
                m_ContactGIPyramid.DeclareForView(d);
                contactGIHiZ = d.ResolveTexture("View.ContactGIHiZ");
            }
            const Mathematics::Rect viewportRect =
                ComputeViewportRect(d.Services.Views().GetViewLetterbox(d.View.id),
                                    d.RenderWidth, d.RenderHeight);
            Rendering::RenderGraph::RGTexture resolveLobes{};
            Rendering::RenderGraph::RGTexture resolveIrradiance{};
            Rendering::RenderGraph::RGTexture resolveGatherNormal{};
            // For the DDGIVolume debug overlay ONLY. The overlay writes
            // display-referred [0,1] colours into the scene-linear irradiance
            // target, and the kernel divides them by this scale so they read
            // at about one display white under the view's exposure. Lighting
            // never sees it: with DebugView == None the kernel ignores the
            // value, and the resolved irradiance is not exposed here.
            const float viewExposureScale =
                d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId).Exposure;
            if (ddgi->DeclareGlossyResolveForView(
                    d.Frame, d.Services, viewParams.Buffer, viewParams.Offset, viewParams.Size,
                    d.ViewDepthResolved, d.RenderWidth, d.RenderHeight,
                    static_cast<uint32_t>(d.View.id), viewExposureScale,
                    d.PassName("DDGIGlossyResolve").c_str(), resolveLobes,
                    resolveIrradiance, resolveGatherNormal, shadingNormal,
                    contactGIHiZ, exposureHistory.Graph, exposureHistory.Buffer,
                    exposureHistory.Offset, exposureHistory.Size, viewportRect))
            {
                t.DDGIResolveLobes = resolveLobes;
                t.DDGIResolveIrradiance = resolveIrradiance;
                t.DDGIResolveGatherNormal = resolveGatherNormal;
                d.PublishTexture(Names::View::DDGIResolveLobes, resolveLobes);
                d.PublishTexture(Names::View::DDGIResolveIrradiance, resolveIrradiance);
                d.PublishTexture(Names::View::DDGIResolveGatherNormal, resolveGatherNormal);
            }
        }
    }
    // Feature-owned MRT slices ride the world pass through the generic
    // extra-attachment list; each provider owns its targets and its keyword.
    // The DDGI resolve's shading-normal history is the normal slice when it
    // exists: the provider attaches the G-buffer for it even without SSSR.
    viewState.Reflections = ReflectionsProvider::ContributeWorldPassTargets(d, t, shadingNormal) ==
                            Rendering::MaterialKeyword::SSSRNormalRoughness;
    if (viewState.SurfaceBlend && d.RenderWidth > 0u && d.RenderHeight > 0u)
    {
        const auto colorTarget = t.Color.IsValid() ? t.Color : t.Resolve;
        const uint32_t colorSamples =
            colorTarget.IsValid() ? std::max(1u, d.Frame.Graph().ResourceDesc(colorTarget.Id).SampleCount) : 1u;
        Rendering::TextureDesc sbDesc{};
        sbDesc.width = d.RenderWidth;
        sbDesc.height = d.RenderHeight;
        sbDesc.mipLevels = 1u;
        sbDesc.arrayLayers = 1u;
        sbDesc.sampleCount = colorSamples;
        sbDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R32_UINT);
        sbDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget |
                                             Rendering::TextureUsage::ShaderResource);
        sbDesc.debugName = "SurfaceBlend.Id";
        const RenderGraph::RGTexture sbIdTex = d.Frame.CreateTexture(d.PassName("SurfaceBlend.Id").c_str(), sbDesc);
        if (sbIdTex.IsValid())
        {
            RenderGraph::RGAttachmentOps sbOps{};
            sbOps.Load = RenderGraph::RGLoadOp::Clear;
            sbOps.Store = RenderGraph::RGStoreOp::Store;
            sbOps.Clear.Color = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
            const uint32_t sbLocation = viewState.Reflections ? 4u : 1u;
            t.AddExtraColor(sbLocation, sbIdTex, sbOps);
            d.PublishTexture(Names::View::SurfaceBlendId, sbIdTex);
            d.PublishTexture(Names::View::SurfaceBlendIdWritten, sbIdTex);
        }
        else
        {
            viewState.SurfaceBlend = false;
        }
    }
    const Rendering::MaterialKeyword effectiveKeywords =
        Rendering::ComposeWorldPassViewKeywords(m_PassKeywords, viewState);
    if (shadingNormal.IsValid() && viewState.Reflections)
    {
        if (auto* ddgi = d.Services.GetFeature<Engine::Renderer::DDGIProbeFeature>())
            ddgi->MarkGlossyResolveNormalWritten(static_cast<uint32_t>(d.View.id),
                                                 d.Frame.FrameIndex());
        d.Frame.MarkPersistentTextureInitialized(shadingNormal);
    }

    const Rendering::IRasterizationRateMap* vrrMap = nullptr;
    Rendering::RenderGraph::RGTexture vrrColor{};
    Rendering::RenderGraph::RGTexture vrrColorResolve{};
    Rendering::RenderGraph::RGTexture vrrBloomDelta{};
    Rendering::RenderGraph::RGTexture vrrDepth{};
    Rendering::RenderGraph::RGTexture vrrBackdrop{};
    uint32_t vrrSampleCount = 1u;
    if (IDevice* dev = d.Services.GetDevice();
        dev != nullptr && dev->GetCapabilities().supportsRasterizationRateMap &&
        !d.View.worldPaused && t.ExtraColorCount == 0u &&
        d.RenderWidth > 0u && d.RenderHeight > 0u &&
        d.ViewColor.IsValid() && d.ViewDepth.IsValid() &&
        ::GameEngine::Rendering::Passes::GetVrsMode() != ::GameEngine::Rendering::Passes::VrsMode::Off)
    {
        VariableRateShadingSettings vrrSettings{};
        vrrSettings.Enabled = true;
        vrrSettings.FoveationRadius =
            (::GameEngine::Rendering::Passes::GetVrsMode() == ::GameEngine::Rendering::Passes::VrsMode::Foveated)
                ? ::GameEngine::Rendering::Passes::GetVrsFoveationRadius()
                : 0.70f;
        vrrSettings.FoveationPeripheryRate = 0.5f;
        auto& vrsFeature = d.Services.EnsureFeature<VariableRateShadingFeature>();
        if (const Rendering::IRasterizationRateMap* candidate =
                vrsFeature.AcquireFoveatedRateMap(*dev, d.RenderWidth, d.RenderHeight, vrrSettings);
            candidate != nullptr && vrsFeature.EnsureUnwarpReady(*dev) &&
            (candidate->PhysicalWidth() < d.RenderWidth || candidate->PhysicalHeight() < d.RenderHeight))
        {
            vrrSampleCount = std::max(1u, d.Frame.Graph().ResourceDesc(d.ViewColor.Id).SampleCount);
            const auto depthDesc = d.Frame.Graph().ResourceDesc(d.ViewDepth.Id);
            TextureDesc vrrColDesc{};
            vrrColDesc.width = candidate->PhysicalWidth();
            vrrColDesc.height = candidate->PhysicalHeight();
            vrrColDesc.mipLevels = 1u;
            vrrColDesc.arrayLayers = 1u;
            vrrColDesc.sampleCount = vrrSampleCount;
            vrrColDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
            vrrColDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                                     TextureUsage::TransferSrc);
            vrrColDesc.debugName = "VRR.PhysicalColor";
            vrrColor = d.Frame.CreateTexture("VRR.PhysicalColor", vrrColDesc);

            if (vrrSampleCount > 1u)
            {
                TextureDesc vrrResDesc = vrrColDesc;
                vrrResDesc.sampleCount = 1u;
                vrrResDesc.debugName = "VRR.PhysicalResolve";
                vrrColorResolve = d.Frame.CreateTexture("VRR.PhysicalResolve", vrrResDesc);

                if (d.ViewBloomSampleDelta.IsValid())
                {
                    TextureDesc vrrBloomDesc = vrrResDesc;
                    vrrBloomDesc.format = d.Frame.Graph().ResourceDesc(d.ViewBloomSampleDelta.Id).Format;
                    vrrBloomDesc.debugName = "VRR.PhysicalBloomDelta";
                    vrrBloomDelta = d.Frame.CreateTexture("VRR.PhysicalBloomDelta", vrrBloomDesc);
                }
            }

            TextureDesc vrrDepthDesc{};
            vrrDepthDesc.width = candidate->PhysicalWidth();
            vrrDepthDesc.height = candidate->PhysicalHeight();
            vrrDepthDesc.mipLevels = 1u;
            vrrDepthDesc.arrayLayers = 1u;
            vrrDepthDesc.sampleCount = vrrSampleCount;
            vrrDepthDesc.format = depthDesc.Format;
            vrrDepthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil |
                                                       (vrrSampleCount == 1u ? TextureUsage::ShaderResource
                                                                             : TextureUsage::None));
            vrrDepthDesc.debugName = "VRR.PhysicalDepth";
            vrrDepth = d.Frame.CreateTexture("VRR.PhysicalDepth", vrrDepthDesc);

            vrrBackdrop = d.ResolveTexture(Names::Res::SceneColor);
            if (!vrrBackdrop.IsValid())
                vrrBackdrop = d.ViewResolve.IsValid() ? d.ViewResolve : d.ViewColor;

            vrrMap = candidate;
            t.Color = vrrColor;
            t.Depth = vrrDepth;
            t.Resolve = (vrrSampleCount > 1u) ? vrrColorResolve : RenderGraph::RGTexture{};
            t.BloomSampleDelta = vrrBloomDelta;
            t.ResolveFromPipeline = false;
            t.RasterizationRateMap = vrrMap;
        }
    }

    if (auto* surfaces = d.Services.GetFeature<CameraSurfaceFeature>())
    {
        ForwardEmitContext context{};
        context.Services = &d.Services;
        context.Frame = &d.Frame;
        context.ViewId = d.View.id;
        context.Device = d.Services.GetDevice();
        context.FrameIndex = context.Device ? context.Device->GetFrameIndex() : 0;
        context.TargetPreExposed = d.ViewColor.IsValid() && d.IsPreExposed(d.ViewColor);
        surfaces->Emit(context, {}, effectiveKeywords);
    }
    const auto worldPass = d.Services.AddWorldPassForView(d.Frame, d.View.id, t, effectiveKeywords, scope);
    d.Frame.SetGraphicsPipelineSpecialization(worldPass.Pass, m_ForwardSpecialization.Resolve(d.Services, d.View));
    if (auto* vsmFeature = d.Services.GetFeature<Engine::Renderer::VirtualShadowRenderFeature>())
    {
        const RenderGraph::RGTexture sunMask = vsmFeature->GetViewSunMask(d.Frame, d.View.id);
        if (sunMask.IsValid())
            d.PublishTexture(Names::View::VirtualShadowMask, sunMask);
    }

    RenderGraph::RGTexture effectiveColor = worldPass.EffectiveColor;
    if (vrrMap != nullptr)
    {
        if (IDevice* dev = d.Services.GetDevice())
        {
            auto& vrsFeature = d.Services.EnsureFeature<VariableRateShadingFeature>();
            const RenderGraph::RGTexture unwarped = vrsFeature.DeclareUnwarpPass(
                d.Frame, *dev, *vrrMap, (vrrSampleCount > 1u) ? vrrColorResolve : vrrColor,
                (vrrSampleCount == 1u) ? vrrDepth : RenderGraph::RGTexture{}, vrrBackdrop);
            if (unwarped.IsValid())
            {
                if (vrrBackdrop.IsValid() && d.IsPreExposed(vrrBackdrop))
                    d.MarkPreExposed(unwarped);
                d.PublishTexture(Names::View::Color, unwarped);
                if (d.ViewResolve.IsValid() || d.ResolveFromPipeline)
                    d.PublishTexture(Names::View::Resolve, unwarped);
                if (d.ResolveTexture(Names::Res::SceneColor).IsValid() || d.ResolveFromPipeline)
                    d.PublishTexture(Names::Res::SceneColor, unwarped);
                effectiveColor = unwarped;
            }
            if (vrrBloomDelta.IsValid())
            {
                const RenderGraph::RGTexture unwarpedBloom = vrsFeature.DeclareUnwarpPass(
                    d.Frame, *dev, *vrrMap, vrrBloomDelta, RenderGraph::RGTexture{}, RenderGraph::RGTexture{},
                    RenderGraph::RGTexture{}, "VRR.BloomUnwarp", "VRR.UnwarpedBloomDelta");
                if (unwarpedBloom.IsValid())
                {
                    if (d.IsPreExposed(d.ViewBloomSampleDelta))
                        d.MarkPreExposed(unwarpedBloom);
                    d.PublishTexture(Names::View::BloomSampleDelta, unwarpedBloom);
                }
            }
        }
    }

    // The thumbnail/readback contract: what the pass ACTUALLY wrote.
    if (effectiveColor.IsValid())
    {
        d.PublishTexture(Names::View::EffectiveColor, effectiveColor);
        if (viewState.DDGI && contactGIReady)
        {
            if (auto* ddgi = d.Services.GetFeature<Engine::Renderer::DDGIProbeFeature>())
                ddgi->DeclareContactGISceneHistoryCapture(
                    d.Frame, d.Services, effectiveColor,
                    static_cast<uint32_t>(d.View.id), d.RenderWidth, d.RenderHeight);
        }
    }

    // The sorted transparent (Blend) drain moved to SortedTransparentNode
    // (transparency-scale S1): it must render after HZBBuild so the GPU cull can
    // test transparents against the current-frame opaque HZB. The set is still
    // BUILT above (BuildSortedTransparentForView) so the opaque peel drops those
    // batches; the relocated node reads it back and issues the draw.
}

void WorldRenderNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    // The declare sets the view's keywords first: RecordPausedViewWarmKeys for a paused view, the
    // world pass declare for a live view. The screen-space shadow keyword
    // tells that the world pass of the live frame takes the mask, and the mask passes use their pipelines.
    const std::optional<MaterialKeyword> keywords =
        ahead.Services.Views().GetViewDeclaredWorldPassKeywords(ahead.View.id);
    if (keywords && HasKeyword(*keywords, MaterialKeyword::ScreenSpaceShadows))
        ahead.Services.RequestScreenSpaceShadowPipelines();
    if (ahead.Services.GetWorldShadowSettings(ahead.View.worldId).DistanceFieldShadows)
    {
        if (auto* wdf = ahead.Services.GetFeature<Engine::Renderer::WorldDistanceFieldFeature>())
            if (IDevice* device = ahead.Services.GetDevice())
                wdf->RequestPipelines(*device);
    }
    if (HasKeyword(m_PassKeywords, MaterialKeyword::IBL))
    {
        if (auto* ddgi = ahead.Services.GetFeature<Engine::Renderer::DDGIProbeFeature>();
            ddgi && ddgi->HasConvergedVolume() && ddgi->GetActiveVolume().WorldId == ahead.View.worldId)
        {
            ddgi->RequestGlossyResolvePipelinesAhead();
            if (ddgi->IsContactGIActive())
                if (IDevice* device = ahead.Services.GetDevice())
                    m_ContactGIPyramid.RequestBuildPipelines(*device, ahead.RenderWidth, ahead.RenderHeight);
        }
    }
    if (auto* virtualMaterials = ahead.Services.GetFeature<Engine::Renderer::VirtualMaterialRenderFeature>();
        virtualMaterials && virtualMaterials->HasAdmittedBundles(ahead.View.id))
    {
        virtualMaterials->RequestFeedbackPipelineAhead(ahead.Services.GetDevice());
    }
    // The world pass resolves a multisampled View.Color after its pass. A live view's world pass adds no
    // pass when it has nothing to draw or clear, and then the node publishes no View.EffectiveColor.
    // A paused view asks for its first live frame.
    if (::GameEngine::Rendering::Passes::GetVrsMode() != ::GameEngine::Rendering::Passes::VrsMode::Off)
    {
        if (IDevice* device = ahead.Services.GetDevice();
            device && device->GetCapabilities().supportsRasterizationRateMap)
        {
            ahead.Services.EnsureFeature<VariableRateShadingFeature>().RequestPipelinesAhead(*device);
        }
    }
    if (ahead.View.worldPaused || ahead.PublishesTexture(Names::View::EffectiveColor))
        ahead.RequestMsaaColorResolvePipeline();
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
