#include "Ocean/OceanRenderNode.h"
#include "Ocean/LakeRenderFeature.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "Ocean/OceanAnchor.h"
#include "Ocean/OceanLightShafts.h"
#include "Ocean/OceanRenderFeature.h"
#include "Ocean/OceanShapeSampleInputs.h"
#include "Ocean/WaterRippleFeature.h"

#include "Core/Engine.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/ReflectionsProvider.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RainWaterGrid.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/BackgroundPipelineRequest.h"
#include "Rendering/Materials/Shader/ShaderProfileDefines.h"
#include "SceneLoadTracker/SceneLoadTracker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace GameEngine::Ocean
{

namespace
{

::GameEngine::Rendering::CameraId ResolveOceanSnapCamera(
    const Engine::Renderer::RenderServices& rs,
    const ::GameEngine::Rendering::ViewDesc& currentView)
{
    // The ocean sim cascades are shared once per frame. If this declaration is
    // for the editor scene viewport, snap directly to that view's freshly-
    // declared camera so a stale global viewpoint (or a live Game View) cannot
    // make foam/flow appear to trail while navigating the editor camera.
    if (currentView.purpose == ::GameEngine::Rendering::ViewPurpose::EditorScene &&
        currentView.cameraId != 0 && rs.Views().FindCameraData(currentView.cameraId))
    {
        return currentView.cameraId;
    }

    const auto viewpointCamera = rs.Views().GetViewpointCamera();
    if (viewpointCamera != 0 && rs.Views().FindCameraData(viewpointCamera))
        return viewpointCamera;

    for (const auto& view : rs.Views().GetViews())
    {
        if (!view.RenderedByPipeline() || view.renderLayerMask == Rendering::RenderLayerMask::None())
            continue;
        if (view.purpose == ::GameEngine::Rendering::ViewPurpose::EditorScene &&
            view.cameraId != 0 && rs.Views().FindCameraData(view.cameraId))
        {
            return view.cameraId;
        }
    }

    return currentView.cameraId;
}

// Reflected caustics light receivers up to `bandHeight` above the displaced
// surface, traced back to the water along a ray that rises at least
// kReflectedCausticsMinRise, so the lit band hugs the water bodies: the pass is
// declared only when that band, around any water footprint, can be on screen.
bool IsReflectedCausticsBandInView(const Engine::Renderer::RenderServices& rs,
                                   const OceanRenderFeature& feature,
                                   const ::GameEngine::Rendering::ViewDesc& view,
                                   const OceanParamsGPU& params, float bandHeight,
                                   float displacement)
{
    const auto* camera = rs.Views().FindCameraData(view.cameraId);
    if (!camera)
        return true;
    const float maxHeightAboveSurface = bandHeight + 2.0f * displacement;
    return feature.IsWaterFootprintInView(OceanAnchorViewProjection(*camera, feature.GetAnchor()),
                                          params.SeaLevel - displacement,
                                          params.SeaLevel + displacement + bandHeight,
                                          maxHeightAboveSurface / kReflectedCausticsMinRise);
}

// Whether any water surface can be on this view's screen: the band the displaced
// surface can occupy, over the water footprint widened by how far waves move the
// surface sideways, intersects the view frustum. Conservative: the bound is the
// displacement clamp, not a measurement.
bool IsWaterSurfaceInView(const Engine::Renderer::RenderServices& rs,
                          const OceanRenderFeature& feature,
                          const ::GameEngine::Rendering::ViewDesc& view, const OceanParamsGPU& params)
{
    const auto* camera = rs.Views().FindCameraData(view.cameraId);
    if (!camera)
        return true;
    const float displacement = ReflectedCausticsSurfaceDisplacementBound(params, nullptr);
    return feature.IsWaterFootprintInView(OceanAnchorViewProjection(*camera, feature.GetAnchor()),
                                          params.SeaLevel - displacement,
                                          params.SeaLevel + displacement,
                                          std::max(params.MaxHorizontalDisplacement, 0.0f));
}

// Reads the view's own camera, not the shared ocean camera: else one viewport's submersion state tints
// every other viewport. A view without camera data reads the snap camera. An editor 2D-ortho view is
// never submerged.
OceanViewSubmersion FindViewSubmersion(const Engine::Renderer::RenderServices& rs, const OceanRenderFeature& feature,
                                       const ::GameEngine::Rendering::ViewDesc& view)
{
    const auto* camera = rs.Views().FindCameraData(view.cameraId);
    // cameraPos.w == 1 is the editor 2D-ortho marker (CameraTypes.h).
    if (camera && camera->cameraPos.w == 1.0f)
        return {};
    if (!camera)
        camera = rs.Views().FindCameraData(ResolveOceanSnapCamera(rs, view));
    if (!camera)
        return {};
    return feature.SampleViewSubmersion(*camera);
}

// Whether the pre-world step captures the planar mirror of a view: a camera to snap the sims to, water in
// the view, a view that is not a hidden capture (probe, mirror, depth capture), and planar reflections on.
bool DeclaresPlanarReflection(bool haveCamera, bool waterInView, ::GameEngine::Rendering::ViewPurpose purpose,
                              const OceanParamsGPU& params)
{
    return haveCamera && waterInView && purpose != ::GameEngine::Rendering::ViewPurpose::UtilityCapture &&
           params.PlanarReflections != 0u;
}

// The derived cull view of a pipeline view (ViewRegistry::RegisterDerivedCullViews): its planar mirror, when
// this frame's pre-world step captures one for it. The inputs of DeclaresPlanarReflection come from the
// same functions DeclareForView reads, so the CBT terrain culls for exactly the mirrors that draw.
void AppendPlanarReflectionCullView(Engine::Renderer::RenderServices& rs, const ::GameEngine::Rendering::ViewDesc& source,
                                    const ::GameEngine::Rendering::CameraData& sourceCamera,
                                    std::vector<Engine::Renderer::ViewRegistry::DerivedCullView>& out)
{
    auto* feature = rs.GetFeature<OceanRenderFeature>();
    if (!feature || !feature->HasOcean() || !feature->IsInitialized())
        return;
    const OceanParamsGPU params = feature->GetParams();
    const bool haveCamera = rs.Views().FindCameraData(ResolveOceanSnapCamera(rs, source)) != nullptr;
    const bool waterInView =
        FindViewSubmersion(rs, *feature, source).Submerged || IsWaterSurfaceInView(rs, *feature, source, params);
    if (DeclaresPlanarReflection(haveCamera, waterInView, source.purpose, params))
        feature->GetPlanarReflection().AppendMirrorCullView(source.id, sourceCamera, params.SeaLevel, out);
}

// Secondary rays can reach waves outside the camera frustum.
bool SimulatesWaves(OceanRenderFeature& feature, bool waterInView, const Engine::Renderer::RenderServices& services,
                    const ::GameEngine::Rendering::ViewDesc& view)
{
    return waterInView || (services.GetPathTracingService() && services.GetWorldPathTracingSettings(view.worldId).Enabled) ||
           feature.HasRecentSurfaceQueries() ||
           (feature.IsGPUQueryReady() && feature.GetGPUQuery().HasPending());
}

// Request all the simulation passes before claiming a dispatch or consuming the foam steps.
// The surface and the path tracer both use the FFT dispatch stamp to identify current waves.
bool EditorWavesReady(OceanRenderFeature& feature, Engine::Renderer::Pipeline::ViewDeclare& d, bool waterInView)
{
    auto* device = d.Services.GetDevice();
    if (d.View.purpose != Rendering::ViewPurpose::EditorScene || !device->BuildsPipelineRequestsOffCallingThread())
        return true;
    const auto state = feature.RequestWaveSimulationPipelines(waterInView);
    if (state == Rendering::PipelineBuildState::Pending)
        d.Services.Views().RequestViewFrame(d.View.id);
    return state == Rendering::PipelineBuildState::Warm;
}

// Only the reflection slices actually attached to the late pass belong in the surface program.
Rendering::MaterialKeyword SurfacePassKeywords(Engine::Renderer::Pipeline::ViewDeclare& d,
                                              Engine::Renderer::RenderServices::WorldPassTargetsRG& targets)
{
    auto keywords = d.Services.GetWorldPassKeywords(d.View.id).value_or(Rendering::MaterialKeyword::None) &
                    ~Rendering::MaterialKeyword::SSSRNormalRoughness;
    if (!Rendering::IsCompatShaderProfile())
        keywords = keywords | Engine::Renderer::Pipeline::ReflectionsProvider::ContributeLateForwardPassTargets(
                                  d, targets);
    return keywords;
}

bool RequestEditorSurface(Engine::Renderer::Pipeline::ViewDeclare& d, OceanRenderFeature& feature)
{
    auto& rs = d.Services;
    auto& engine = EngineCore::GetInstance();
    // Reserve the compile workers for the first visible frame. Only the absent
    // surface waits here. A real ocean requests its shaders during the draw.
    if (!engine.IsInitialized() || !engine.GetSceneLoadTracker().IsReadyToShow() ||
        rs.Views().GetViewWorldColorSampleCount(d.View.id) == 0u)
        return false;

    // The world pass recorded the resolved color format and sample count. Its other outputs
    // (for example a terrain surface ID) are absent from the ocean pass.
    auto formats = rs.Views().GetViewWorldColorFormatKey(d.View.id);
    Engine::Renderer::RenderServices::WorldPassTargetsRG targets{};
    targets.Depth = d.ViewDepth;
    const auto keywords = SurfacePassKeywords(d, targets);
    if (formats.ColorCount < 1u + targets.ExtraColorCount)
        return false;
    formats.ColorCount = static_cast<uint8_t>(1u + targets.ExtraColorCount);
    // Queue behind new foreground work without waiting for an empty queue.
    const Rendering::BackgroundPipelineRequest background;
    return feature.RequestSurfacePipeline(rs, d.View.id, keywords, formats);
}

// The reflected-caustics surface bound for this frame. The height-field
// readback measures the global FFT surface; local FFT streams are not in it, so
// with any of them ready the bound falls back to the clamp.
float ResolveReflectedCausticsDisplacement(OceanRenderFeature& feature,
                                           const OceanParamsGPU& params,
                                           uint32 localFFTReadyMask)
{
    float measured = 0.0f;
    const bool hasMeasurement = localFFTReadyMask == 0u && feature.IsHeightFieldReady() &&
                                feature.GetHeightField().GetRecentMaxVerticalDisplacement(measured);
    return ReflectedCausticsSurfaceDisplacementBound(params, hasMeasurement ? &measured : nullptr);
}

// The colour the surface refracts. Under MSAA: the raw multisampled View.Color, which the grab resolves at
// the depth resolve's sample; the presentation resolve mixes sky into partly covered edges, and refracting
// that beside the resolved depth draws a bright outline around submerged objects.
::GameEngine::Rendering::RenderGraph::RGTexture RefractionSource(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    namespace Names = Engine::Renderer::Pipeline::Names;
    const ::GameEngine::Rendering::RenderGraph::RGTexture raw = d.ResolveTexture(Names::View::Color);
    if (raw.IsValid() && d.Frame.Graph().ResourceDesc(raw.Id).SampleCount > 1)
        return raw;
    const ::GameEngine::Rendering::RenderGraph::RGTexture effective = d.ResolveTexture(Names::View::EffectiveColor);
    return effective.IsValid() ? effective : raw;
}

} // namespace

OceanRenderNode::~OceanRenderNode() = default;

bool OceanRenderNode::Initialize(std::string nodeId, std::string nodeJson, std::string* /*outError*/)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);
    // The post-world overlay instance is declared explicitly in the node JSON
    // ("mode": "underwater") — the node id is a label, not a switch.
    m_UnderwaterMode = false;
    try
    {
        const auto j = nlohmann::json::parse(m_Json);
        if (j.contains("mode") && j["mode"].is_string())
            m_UnderwaterMode = j["mode"].get<std::string>() == "underwater";
    }
    catch (...)
    {
    }
    if (m_UnderwaterMode)
    {
        Engine::Renderer::Pipeline::Nodes::InitializePostWorldDepthResolve(m_PostOceanDepthResolve,
                                                                           m_Id + ".PostOceanDepthResolve");
        // Its own output key and pool: the copy publishes neither View.DepthResolved nor the occluder depth.
        m_PreSurfaceDepthKey = m_Id + ".PreSurfaceDepth";
        m_PreSurfaceDepthCopy.Initialize(
            m_Id + ".PreSurfaceDepthCopy",
            R"({"output":")" + m_PreSurfaceDepthKey + R"(","poolName":"Pipeline.OceanPreSurfaceDepth.View"})",
            nullptr);
    }
    // Migration tripwire, not a fallback: project .rendergraph copies predating
    // the explicit mode field would silently lose the ocean surface + underwater
    // overlay. Fail loudly with the one-line fix instead.
    if (!m_UnderwaterMode && m_Id.find("Underwater") != std::string::npos)
    {
        Logger::Log::Error(
            "OceanRenderNode: node '{}' looks like the post-world overlay instance but has no "
            "\"mode\": \"underwater\" field — add it to this pipeline's .rendergraph (or re-copy "
            "the default), or the ocean surface and underwater overlay will not render.",
            m_Id);
    }
    return true;
}

void OceanRenderNode::Declare(Engine::Renderer::Pipeline::RenderPipelineInstance& instance,
                              const Engine::Renderer::Pipeline::PipelineDeclareContext& ctx)
{
    if (m_UnderwaterMode)
    {
        m_PostOceanDepthResolve.Declare(instance, ctx);
        m_PreSurfaceDepthCopy.Declare(instance, ctx);
    }
}

::GameEngine::Rendering::RenderGraph::RGTexture OceanRenderNode::SurfaceSceneDepth(
    Engine::Renderer::Pipeline::ViewDeclare& d)
{
    // At one sample without a DepthResolve node, the resolved depth is the depth attachment itself.
    if (d.ViewDepthResolved.IsValid() && d.ViewDepthResolved.Id != d.ViewDepth.Id)
        return d.ViewDepthResolved;
    m_PreSurfaceDepthCopy.DeclareForView(d);
    return d.ResolveTexture(m_PreSurfaceDepthKey);
}

void OceanRenderNode::RequestPipelinesAhead(const Engine::Renderer::Pipeline::ViewPipelinesAhead& ahead)
{
    // The gates of DeclareForView: a device and an initialized feature with an ocean. A view sees
    // water when it is submerged or the surface is in its frustum. A view that sees no water runs no
    // view simulation and draws no surface; gameplay queries can still run the wave simulation.
    auto& rs = ahead.Services;
    auto* device = rs.GetDevice();
    if (!device)
        return;
    if (m_UnderwaterMode)
    {
        // A live Scene View requests just the variants it draws during declaration. Keep the
        // broader prewarm for paused views, which have no surface declaration to request them.
        const bool requestedAtDeclare = !ahead.View.worldPaused &&
            ahead.View.purpose == ::GameEngine::Rendering::ViewPurpose::EditorScene &&
            device->BuildsPipelineRequestsOffCallingThread();
        if (auto* rippleFeature = rs.GetFeature<WaterRippleFeature>();
            !requestedAtDeclare && rippleFeature && rippleFeature->HasPoolsInWorld(ahead.View.worldId))
        {
            if (const std::optional<::GameEngine::Rendering::PipelineFormatKey> formats = ahead.WorldColorTargetsKey())
                rippleFeature->RequestPoolRenderPipeline(*device, *formats);
        }
        if (auto* lakeFeature = rs.GetFeature<LakeRenderFeature>();
            lakeFeature && lakeFeature->HasLakesInWorld(ahead.View.worldId))
        {
            const std::optional<::GameEngine::Rendering::PipelineFormatKey> formats = ahead.WorldColorTargetsKey();
            const std::optional<::GameEngine::Rendering::PipelineFormatKey> grabSource =
                ahead.SingleColorTargetKey(Engine::Renderer::Pipeline::Names::View::Color);
            if (formats)
            {
                if (!requestedAtDeclare)
                    lakeFeature->RequestRenderPipelines(*device, *formats, grabSource ? &*grabSource : nullptr);
                if (formats->RasterizationSamples > 1u)
                    ahead.RequestMsaaColorResolvePipeline();
                if (formats->DepthFormat != ::GameEngine::Rendering::TextureFormat{})
                    RequestDepthCopyPipelines(*device, formats->RasterizationSamples);
            }
        }
        if (auto* shallowFeature = rs.GetFeature<ShallowWaterRenderFeature>();
            shallowFeature && shallowFeature->HasShallowWatersInWorld(ahead.View.worldId))
        {
            const std::optional<::GameEngine::Rendering::PipelineFormatKey> formats = ahead.WorldColorTargetsKey();
            const std::optional<::GameEngine::Rendering::PipelineFormatKey> grabSource =
                ahead.SingleColorTargetKey(Engine::Renderer::Pipeline::Names::View::Color);
            if (formats)
            {
                if (!requestedAtDeclare)
                    shallowFeature->RequestRenderPipelines(*device, *formats, grabSource ? &*grabSource : nullptr);
                if (formats->RasterizationSamples > 1u)
                    ahead.RequestMsaaColorResolvePipeline();
                if (formats->DepthFormat != ::GameEngine::Rendering::TextureFormat{})
                    RequestDepthCopyPipelines(*device, formats->RasterizationSamples);
            }
        }
    }
    auto& feature = rs.EnsureFeature<OceanRenderFeature>();
    if (!feature.HasOcean() || (!feature.IsInitialized() && !feature.Initialize(device)))
        return;
    if (!m_UnderwaterMode)
    {
        // As in the live pre-world step, the submersion is recorded for the post-world step and the
        // surface's two-sided choice to read.
        const OceanViewSubmersion submersion = FindViewSubmersion(rs, feature, ahead.View);
        feature.SetUnderwaterActive(ahead.View.id, submersion.Submerged, submersion.Depth);
        const bool waterInView =
            submersion.Submerged || IsWaterSurfaceInView(rs, feature, ahead.View, feature.GetParams());
        if (waterInView)
            feature.RequestViewSimulationPipelines();
        feature.FoldSurfaceQueries();
        if (SimulatesWaves(feature, waterInView, rs, ahead.View))
            feature.RequestWaveSimulationPipelines();
        return;
    }
    const OceanParamsGPU viewParams = feature.GetParamsForView(ahead.View.id);
    if (viewParams.Underwater == 0u && !IsWaterSurfaceInView(rs, feature, ahead.View, viewParams))
        return;
    // Prepare the first dive while the editor camera can already see the ocean.
    if (ahead.View.purpose == ::GameEngine::Rendering::ViewPurpose::EditorScene && feature.IsUnderwaterEnabled())
    {
        if (const auto color = ahead.SingleColorTargetKey(Engine::Renderer::Pipeline::Names::Res::SceneColor))
        {
            const auto* shadows = rs.Views().GetViewShadowResources(ahead.View.id);
            feature.GetUnderwater().RequestPipelines(*device, color->ColorFormats[0], color->RasterizationSamples > 1,
                                                     shadows && shadows->shadowSampler.IsValid());
        }
    }
    // The scene grab reads the view colour, and the surface refracts it.
    if (const std::optional<::GameEngine::Rendering::PipelineFormatKey> grabSource =
            ahead.SingleColorTargetKey(Engine::Renderer::Pipeline::Names::View::Color))
        feature.GetSceneGrab().RequestPipeline(*device, *grabSource);
    const std::optional<::GameEngine::Rendering::PipelineFormatKey> formats = ahead.WorldColorTargetsKey();
    if (!formats)
        return;
    // The post-ocean depth copy runs after each surface draw into a view with a depth target. The copy
    // before the draw runs only when no depth resolve node ran, which this hook cannot see.
    const bool copiesDepth = formats->DepthFormat != ::GameEngine::Rendering::TextureFormat{};
    // A live view requests the pipeline its draw bound. The editor scene can still be waiting
    // for the surface material to publish, in which case a later frame requests it.
    const bool waitingForWaves = ahead.View.purpose == Rendering::ViewPurpose::EditorScene &&
                                 feature.IsFFTReady() && !feature.IsFFTReadyForFrame(device->GetFrameIndex());
    if (!ahead.View.worldPaused && !waitingForWaves)
    {
        if (feature.RequestBoundSurfacePipeline(ahead.View.id, *formats) && copiesDepth)
            RequestDepthCopyPipelines(*device, formats->RasterizationSamples);
        return;
    }
    // The surface pass draws with the world pass's keywords, less the reflection slices it adds itself.
    const ::GameEngine::Rendering::MaterialKeyword passKeywords =
        rs.Views().GetViewDeclaredWorldPassKeywords(ahead.View.id).value_or(::GameEngine::Rendering::MaterialKeyword::None) &
        ~::GameEngine::Rendering::MaterialKeyword::SSSRNormalRoughness;
    if (feature.RequestSurfacePipeline(rs, ahead.View.id, passKeywords, *formats) && copiesDepth)
        RequestDepthCopyPipelines(*device, formats->RasterizationSamples);
}

void OceanRenderNode::RequestDepthCopyPipelines(::GameEngine::Rendering::IDevice& device, uint32_t depthSampleCount)
{
    m_PreSurfaceDepthCopy.RequestPipeline(device, depthSampleCount);
    m_PostOceanDepthResolve.RequestPipeline(device, depthSampleCount);
}

void OceanRenderNode::DeclareForView(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    namespace RenderGraph = ::GameEngine::Rendering::RenderGraph;
    auto& rs = d.Services;
    auto* device = rs.GetDevice();
    if (!device)
        return;

    // Render localized WaterRipplePool surfaces in the post-world step whether or not an
    // OceanSurface exists in the world (courtyard fountains, ponds, puddles).
    if (m_UnderwaterMode)
    {
        if (auto* rippleFeature = rs.GetFeature<WaterRippleFeature>();
            rippleFeature && rippleFeature->HasPoolsInWorld(d.View.worldId))
        {
            rippleFeature->DeclarePoolsRenderRG(d);
        }
    }
    else
    {
        if (auto* lakeFeature = rs.GetFeature<LakeRenderFeature>();
            lakeFeature && lakeFeature->HasLakesInWorld(d.View.worldId))
        {
            lakeFeature->DeclarePlanarReflectionForView(d);
        }
        if (auto* shallowFeature = rs.GetFeature<ShallowWaterRenderFeature>();
            shallowFeature && shallowFeature->HasShallowWatersInWorld(d.View.worldId))
        {
            shallowFeature->DeclarePlanarReflectionForView(d);
        }
    }

    auto declareLakesPostWorld = [&](RenderGraph::RGTexture preSurfaceDepth)
    {
        auto* lakeFeature = rs.GetFeature<LakeRenderFeature>();
        auto* shallowFeature = rs.GetFeature<ShallowWaterRenderFeature>();
        const bool isPlanar =
            (lakeFeature && lakeFeature->IsPlanarReflectionView(d.View.id)) ||
            (shallowFeature && shallowFeature->IsPlanarReflectionView(d.View.id));
        if (d.View.purpose == ::GameEngine::Rendering::ViewPurpose::UtilityCapture || isPlanar)
            return;

        const bool hasLakes = lakeFeature && lakeFeature->HasLakesInWorld(d.View.worldId);
        const bool hasShallow = shallowFeature && shallowFeature->HasShallowWatersInWorld(d.View.worldId);
        auto* pools = rs.GetFeature<WaterRippleFeature>();
        const bool hasPools = pools && pools->HasPoolsInWorld(d.View.worldId);
        if (!hasLakes && !hasShallow && !hasPools)
            return;

        using Engine::Renderer::RainWaterGrid;
        RainWaterGrid* rain = nullptr;
        const auto& pp = rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
        if (pp.RainSettingsActive && pp.RainIntensity > 0.0f)
        {
            if (const auto* camera = rs.Views().FindCameraData(d.View.cameraId))
                rain = d.Frame.AllocatePassData<RainWaterGrid>(camera->Eye.X, camera->Eye.Z);
        }

        const bool drawsOcean = preSurfaceDepth.IsValid();
        if ((hasLakes || hasShallow) && !preSurfaceDepth.IsValid() && d.ViewDepth.IsValid())
            preSurfaceDepth = SurfaceSceneDepth(d);
        const auto refrSrc = (hasLakes || hasShallow) ? RefractionSource(d) : RenderGraph::RGTexture{};
        if (hasLakes)
            lakeFeature->DeclareLakesRenderRG(d, refrSrc, preSurfaceDepth, rain);
        if (hasShallow)
            shallowFeature->DeclareShallowWaterRenderRG(d, refrSrc, preSurfaceDepth, rain);
        if (hasShallow && !drawsOcean && pp.IsComicOutlineActive() && preSurfaceDepth.IsValid())
        {
            d.PublishTexture(Engine::Renderer::Pipeline::Names::View::DepthBeforeWater, preSurfaceDepth);
            m_PostOceanDepthResolve.DeclareForView(d);
        }
        if (rain)
        {
            if (hasPools)
                pools->ApplyRainContacts(d.View.worldId, *rain);
            if (std::any_of(rain->Hits.begin(), rain->Hits.end(), [](const auto& hit) { return hit.ShoreDistance > 0; }))
            {
                const auto data = d.Frame.AllocUpload<RainWaterGrid::Contacts>();
                if (data.Valid())
                {
                    *data.Ptr = rain->Hits;
                    d.PublishBuffer(RainWaterGrid::Binding, {data.Buffer, data.Offset, sizeof(rain->Hits), {}});
                }
            }
        }
    };

    // Initialize creates the FFT, the simulation cascades and the caustics texture. A world
    // with no ocean declares nothing here, so the feature initializes when the first ocean appears.
    auto& feature = rs.EnsureFeature<OceanRenderFeature>();
    if (!feature.HasOcean())
    {
        if (m_UnderwaterMode)
        {
            declareLakesPostWorld({});
            if (!m_RequestedEditorSurface && d.View.purpose == Rendering::ViewPurpose::EditorScene &&
                !d.View.worldPaused && !feature.IsInitialized() && device->BuildsPipelineRequestsOffCallingThread())
                m_RequestedEditorSurface = RequestEditorSurface(d, feature);
        }
        return;
    }
    if (!feature.IsInitialized() && !feature.Initialize(device))
        return;
    const uint32 frameIndex = device->GetFrameIndex();

    // Post-world overlay instance: schedule ONLY the submerged fullscreen overlay,
    // using the submersion state the pre-world instance recorded this frame. It must
    // be a separate node placed after World so it reads the fully-drawn scene colour
    // (the pre-world instance would tint sky-only colour that World then overwrites).
    if (m_UnderwaterMode)
    {
        if (d.View.purpose == Rendering::ViewPurpose::EditorScene && feature.IsFFTReady() &&
            !feature.IsFFTReadyForFrame(frameIndex) && device->BuildsPipelineRequestsOffCallingThread())
        {
            declareLakesPostWorld({});
            return;
        }
        const OceanParamsGPU viewParams = feature.GetParamsForView(d.View.id);
        if (const auto* shadowCam = rs.Views().FindCameraData(d.View.cameraId))
        {
            const OceanAnchor shadowAnchor = OceanCameraSector(*shadowCam);
            const bool haveSeabed =
                feature.IsSeabedDepthReady() && feature.GetSeabedDepth().HasSeabeds();
            feature.GetShadows().SetSurfaceInputs(
                feature.IsFFTReady() ? feature.GetDisplacementTexture() : Rendering::TextureHandle{},
                feature.IsFFTReady() ? feature.GetDisplacementSampler() : Rendering::SamplerHandle{},
                feature.IsFFTReady() ? feature.GetFFT().ImportDisplacementRG(d.Frame) : RenderGraph::RGTexture{},
                viewParams.Weight, viewParams.MaxVerticalDisplacement, viewParams.FFTCascadeCount,
                haveSeabed ? feature.GetSeabedDepthTexture() : Rendering::TextureHandle{},
                haveSeabed ? feature.GetSeabedDepthSampler() : Rendering::SamplerHandle{},
                haveSeabed ? feature.GetSeabedDepth().ImportRG(d.Frame) : RenderGraph::RGTexture{},
                haveSeabed ? feature.GetSeabedDepth().LayoutInAnchor(shadowAnchor) : OceanCascadeLayoutGPU{},
                haveSeabed);
        }
        feature.GetShadows().DeclareForView(d, viewParams, feature.GetAnchor());
        // The surface and the scene grab it refracts only when this view can
        // see water: from below (the overlay is active) or within the frustum.
        const bool waterInView =
            viewParams.Underwater != 0u || IsWaterSurfaceInView(rs, feature, d.View, viewParams);
        if (waterInView)
        {
            feature.NoteWaterInView();
            feature.GetSceneGrab().DeclareForView(d, RefractionSource(d));
        }

        // The surface draws into the view's targets with the world pass's keywords this frame,
        // the height fog among them: the surface takes the fog by its own distance. The water
        // keeps writing the screen-space reflection slices the world pass started, so the
        // reflections replace the water's own reflection; it takes that keyword only with the
        // slices attached to this pass. The compatibility profile's surface has no environment
        // term and no cooked reflection variant, so it keeps the world pass's slices as they are.
        Engine::Renderer::RenderServices::WorldPassTargetsRG targets{};
        targets.Color = d.ViewColor;
        targets.Depth = d.ViewDepth;
        targets.Resolve = d.ViewResolve;
        targets.BloomSampleDelta = d.ViewBloomSampleDelta;
        targets.DepthResolved = d.ViewDepthResolved;
        targets.SkyBackdrop = d.ResolveTexture(Engine::Renderer::Pipeline::Names::Res::SkyBackdrop);
        targets.ResolveFromPipeline = d.ResolveFromPipeline;
        const auto passKeywords = waterInView ? SurfacePassKeywords(d, targets) : Rendering::MaterialKeyword::None;

        Engine::Renderer::DrawCommand surfaceCommand{};
        std::span<const RenderGraph::RGTexture> sampledCascades{};
        RenderGraph::RGTexture sharedPreSurfaceDepth{};
        if (waterInView &&
            feature.BuildSurfaceCommandForView(rs, d.Frame, d.View.id, frameIndex, passKeywords,
                                               d.FindPublishedViewTexture(d.View.id, Engine::Renderer::Pipeline::Names::Res::CloudPanorama),
                                               surfaceCommand, &sampledCascades))
        {
            // Declared sampled reads for every dynamic texture the surface
            // draw binds descriptor-direct (grab, planar reflection, and all
            // sim cascades — collected by BuildForwardCommand at the bind
            // sites, so a texture is declared iff it is bound). The declared
            // reads are what order this pass after the producers and land
            // the layout transitions; the bind alone forms no edge.
            std::array<Engine::Renderer::DrawCommand, 1> commands{surfaceCommand};
            sharedPreSurfaceDepth = SurfaceSceneDepth(d);
            targets.DepthResolved = sharedPreSurfaceDepth;
            const auto oceanPass = rs.AddForwardCommandPassForView(
                d.Frame, d.View.id, targets, passKeywords, commands, sampledCascades, "OceanSurface");
            if (oceanPass.IsValid())
                d.Frame.SetGraphicsPipelineSpecialization(oceanPass, m_ForwardSpecialization.Resolve(rs, d.View));
            if (sharedPreSurfaceDepth.IsValid() &&
                rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId).IsComicOutlineActive())
                d.PublishTexture(Engine::Renderer::Pipeline::Names::View::DepthBeforeWater, sharedPreSurfaceDepth);
            declareLakesPostWorld(sharedPreSurfaceDepth);
            m_PostOceanDepthResolve.DeclareForView(d);
        }
        else
        {
            declareLakesPostWorld({});
        }

        feature.GetSprayGPU().DeclareForView(d, feature);

        // The underwater pass and the light shafts build their blocks from the view's camera.
        const auto* viewCamera = rs.Views().FindCameraData(d.View.cameraId);
        if (!viewCamera)
            return;
        const OceanParamsGPU uwParams = feature.GetParamsForView(d.View.id);
        const OceanUnderwaterSettings uwSettings = feature.GetUnderwaterSettings();
        // The wave-shape inputs the fullscreen passes sample: raw handles for
        // the binds + RG imports for the declared reads (which order those
        // passes after the sims even when the surface pass declined).
        OceanShapeSampleInputs shape{};
        // Underwater and the light shafts read the mask at positions in the view's ocean frame.
        OceanCascadeLayoutGPU viewMaskLayout{};
        OceanCascadeLayoutGPU viewCombineLayout{};
        shape.Displacement = feature.GetDisplacementTexture();
        shape.DisplacementSampler = feature.GetDisplacementSampler();
        shape.DisplacementRG = feature.GetFFT().ImportDisplacementRG(d.Frame);
        if (feature.IsWaveMaskReady() && feature.GetWaveMask().HasSources())
        {
            shape.LocalFFTReadyMask = feature.GetLocalFFTReadyMaskForFrame(frameIndex);
            for (uint32 stream = 0u; stream < kMaxOceanLocalFFTStreams; ++stream)
            {
                if ((shape.LocalFFTReadyMask & (1u << stream)) == 0u)
                    continue;
                shape.LocalDisplacements[stream] = feature.GetLocalDisplacementTexture(stream);
                shape.LocalDisplacementSamplers[stream] =
                    feature.GetLocalDisplacementSampler(stream);
                shape.LocalDisplacementsRG[stream] =
                    feature.GetLocalFFT(stream).ImportDisplacementRG(d.Frame);
            }
            for (uint32 page = 0u; page < kOceanLocalFFTMaskPages; ++page)
            {
                shape.LocalFFTMasks[page] = feature.GetWaveMask().GetLocalFFTMaskTexture(page);
                shape.LocalFFTMaskSamplers[page] = feature.GetWaveMaskSampler();
                shape.LocalFFTMasksRG[page] =
                    feature.GetWaveMask().ImportLocalFFTMaskRG(d.Frame, page);
            }
            viewMaskLayout = feature.GetWaveMaskLayoutForView(*viewCamera);
            shape.LocalFFTMaskLayout = &viewMaskLayout;
        }
        if (feature.IsCombineReadyForFrame(frameIndex) &&
            !(feature.IsWaveMaskReady() && feature.GetWaveMask().HasSources()) &&
            shape.LocalFFTReadyMask == 0u)
        {
            shape.CombinedDisplacement = feature.GetCombineSim().GetTexture();
            shape.CombinedDisplacementSampler = feature.GetCombineSim().GetSampler();
            shape.CombinedDisplacementRG = feature.GetCombineSim().ImportRG(d.Frame);
            viewCombineLayout =
                feature.GetCombineSim().LayoutInAnchor(OceanCameraSector(*viewCamera));
            shape.CombinedLayout = &viewCombineLayout;
            shape.CombinedAvailable =
                shape.CombinedDisplacement.IsValid() && shape.CombinedDisplacementSampler.IsValid();
        }
        const float submergedDepth = feature.GetSubmergedDepthForView(d.View.id);
        const bool overlayActive = uwParams.Underwater != 0u;
        const bool cameraIsBelowSurface = submergedDepth > 0.0f;

        // The underwater overlay can be activated slightly above sea level to
        // keep the wavy waterline stable at grazing views. That headroom must
        // not suppress above-water reflected caustics while the camera is
        // still actually above the displaced surface.
        if (!cameraIsBelowSurface)
        {
            const bool reflectedCausticsEnabled =
                uwSettings.CausticsOnGeometry &&
                uwSettings.ReflectedCaustics_Strength > 0.0f &&
                uwSettings.ReflectedCaustics_Height > 0.0f &&
                (feature.HasUserCausticsTexture() || feature.IsCausticsReady());
            const float causticsDisplacement =
                reflectedCausticsEnabled
                    ? ResolveReflectedCausticsDisplacement(feature, uwParams,
                                                           shape.LocalFFTReadyMask)
                    : 0.0f;
            if (reflectedCausticsEnabled &&
                IsReflectedCausticsBandInView(rs, feature, d.View, uwParams,
                                              uwSettings.ReflectedCaustics_Height,
                                              causticsDisplacement))
            {
                const auto userCaustics = feature.GetUserCausticsTexture();
                const auto causticsTex =
                    userCaustics.IsValid() ? userCaustics : feature.GetCausticsTexture();
                const auto causticsSampler = userCaustics.IsValid()
                    ? feature.GetRepeatSampler()
                    : feature.GetCausticsSampler();
                // Above water: reflected caustics from the water.
                feature.GetReflectedCaustics().DeclareForView(d, uwParams, uwSettings, shape,
                                                              causticsTex, causticsSampler,
                                                              causticsDisplacement);
            }
        }

        feature.FillUnderwaterPortalData(m_PortalData, *viewCamera, kMaxOceanUnderwaterPortalVolumes,
                                         kMaxOceanUnderwaterPortalExclusions,
                                         kMaxOceanUnderwaterPortalPolygons,
                                         kMaxOceanUnderwaterPortalOccluders);
        const OceanUnderwaterPortalData &portalData = m_PortalData;
        const OceanUnderwaterPortalData *portalDataPtr =
            (portalData.Enabled || !portalData.Materials.empty()) ? &portalData : nullptr;

        const auto underwaterCaustics = feature.HasUserCausticsTexture()
            ? feature.GetUserCausticsTexture() : feature.GetCausticsTexture();
        const auto underwaterCausticsSampler = feature.HasUserCausticsTexture()
            ? feature.GetRepeatSampler() : feature.GetCausticsSampler();

        if (overlayActive)
        {
            feature.GetUnderwater().DeclareForView(d, uwParams, submergedDepth, shape,
                                                   underwaterCaustics,
                                                   underwaterCausticsSampler, uwSettings,
                                                   portalDataPtr);
        }
        else
        {
            // Dry camera: the composite serves only the portal volumes, so
            // a frame that cannot see one declares no pass at all.
            if (portalData.Enabled && feature.IsUnderwaterPortalOnScreen(portalData, *viewCamera))
                feature.GetUnderwater().DeclareForView(d, uwParams, 0.0f, shape,
                                                       underwaterCaustics,
                                                       underwaterCausticsSampler, uwSettings,
                                                       &portalData);
        }
        return;
    }

    // Lazily create the surface contributor. The post-world OceanUnderwater node
    // submits the actual surface draw after it can grab the current opaque scene.
    feature.EnsureForwardContributor(rs);

    // The sim cascades (foam/flow/dyn-waves/seabed/clip/albedo) are one shared set
    // dispatched once per frame, so they can only center on one camera. Snap them to
    // the "viewpoint" camera (the editor's active scene view, set via
    // SetViewpointCamera) so the ocean detail follows the camera being navigated even
    // when a Game view is also live — mirroring the reference's single
    // OceanRenderer.Viewpoint. Falls back to this view's own camera when no viewpoint
    // is set (the runtime/Player default, where there's a single game view).
    // The cascades, the raster depth capture and the readbacks snap to that camera's exact eye
    // in the frame's anchor.
    OceanSnapEye snapEye{feature.GetAnchor()};
    bool haveCamera = false;
    auto snapCameraId = ResolveOceanSnapCamera(rs, d.View);
    if (const auto* cam = rs.Views().FindCameraData(snapCameraId))
    {
        snapEye = OceanEyeInAnchor(*cam, snapEye.Anchor);
        haveCamera = true;
        feature.SetCameraAltitudeOverSea(
            std::max(0.0f, static_cast<float>(cam->cameraPos.y) - feature.GetParams().SeaLevel));
    }

    // Apply the authored cascade resolution controls (OceanRenderer.MinScale /
    // LodDataResolution / geometry density) before the sims snap + dispatch this
    // frame: base scale feeds the next snap, a resolution change resizes the
    // cascade textures, and a density change rebuilds the grid. Idempotent across
    // views — steady frames are no-ops.
    feature.ApplyCascadeConfig(device);

    const OceanRasterDepthCaptureSettings rasterDepthSettings =
        feature.GetRasterDepthCaptureSettings();
    auto& rasterDepthCapture = feature.GetRasterDepthCapture();
    // Set when the seabed bake will bind the raster capture this frame — the
    // bake pass declares the read (below). Without it the capture's readback
    // CopySrc read is the texture's only declared access, its first-touch
    // SRV->TransferSrc transition hoists to the submission front, and the
    // kEarlySetup bake samples TransferSrc through an SRV descriptor.
    RenderGraph::RGTexture rasterDepthRG{};
    OceanRasterDepthSampling rasterSampling{};
    if (rasterDepthSettings.Enabled && haveCamera)
    {
        const OceanParamsGPU rasterParams = feature.GetParams();
        const bool declared = rasterDepthCapture.DeclareForView(
            d, snapEye, rasterParams.SeaLevel, rasterDepthSettings);
        if (declared && rasterDepthCapture.GetSampling(d.Frame, snapEye.Anchor, rasterSampling))
        {
            feature.GetSeabedDepth().SetRasterDepthCapture(
                rasterSampling.Texture, rasterSampling.Sampler, rasterSampling.OriginX, rasterSampling.OriginZ,
                rasterSampling.SizeX, rasterSampling.SizeZ, rasterSampling.Deep);
            rasterDepthRG = rasterSampling.Graph;
        }
        else
        {
            feature.GetSeabedDepth().ClearRasterDepthCapture();
            if (!declared)
                rasterDepthCapture.InvalidateReadback();
        }
    }
    else
    {
        feature.GetSeabedDepth().ClearRasterDepthCapture();
        rasterDepthCapture.InvalidateReadback();
    }

    // Record the submersion state and depth: the surface draw in this world pass reads them
    // for culling and underside shading; the post-world underwater node reads the depth.
    const OceanViewSubmersion submersion = FindViewSubmersion(rs, feature, d.View);
    feature.SetUnderwaterActive(d.View.id, submersion.Submerged, submersion.Depth);

    // The sims below serve only what a view can see, except the wave simulation,
    // which gameplay queries also read. A view that sees no water declares none of
    // the rest; the foam catches up the skipped time in its next step, and every
    // other sim is a function of the ocean clock and its sources, so it resumes
    // where an uninterrupted run would be.
    feature.BeginSimulationFrame();
    const bool waterInView =
        submersion.Submerged || IsWaterSurfaceInView(rs, feature, d.View, feature.GetParams());
    if (!waterInView)
        feature.ForgetSimulationClaimsBefore(frameIndex);
    // The surface changes this view's depth only while the view sees the water.
    if (waterInView && feature.SurfaceDepthInputsChanged())
        rs.NotifyUnversionedMotion(d.View.id);
    const bool simulateWaves = SimulatesWaves(feature, waterInView, rs, d.View);
    if (simulateWaves && feature.IsFFTReady() && !EditorWavesReady(feature, d, waterInView))
        return;

    // Planar reflection capture: re-render the opaque world mirrored across the
    // sea plane into a scaled target the surface samples for mirror reflections.
    // Pre-world (the surface binds it on the world draw), once per view that sees
    // water: each view gets its own mirror of its own camera, so two views that
    // both see water cost two reflection world passes. Hidden capture views
    // (probes, mirrors, depth captures) get none; the surface they draw, if any,
    // keeps the procedural sky dome. Gated by the authored PlanarReflections
    // toggle. Degrades to the procedural sky dome when it declines (no camera,
    // the GPU-driven spine isn't stamped this frame). A view's reflection view is
    // fed by extraction starting the frame after it is first allocated, so that
    // view's first frame is sky-only.
    // Each mirror is a derived cull view of its view: the CBT terrain, declared earlier in the frame, culls
    // its ground for the mirror of every view that passes DeclaresPlanarReflection.
    feature.GetPlanarReflection().EnsureCullViewProvider(
        rs.Views(), [&rs](const ::GameEngine::Rendering::ViewDesc& source, const ::GameEngine::Rendering::CameraData& camera,
                          std::vector<Engine::Renderer::ViewRegistry::DerivedCullView>& out)
        { AppendPlanarReflectionCullView(rs, source, camera, out); });
    const OceanParamsGPU reflParams = feature.GetParams();
    if (DeclaresPlanarReflection(haveCamera, waterInView, d.View.purpose, reflParams))
        feature.GetPlanarReflection().DeclareForView(d, reflParams.SeaLevel, feature.GetPlanarReflectionScale());

    // Sea-floor depth bake: independent of the FFT dispatch (it drives the shallow-
    // water colour + shoreline foam), so it has its own once-per-frame claim.
    // Scheduled at kEarlySetup BEFORE the foam sim (the foam
    // shoreline term reads this cascade) and before the world pass that samples it.
    // Snaps to the camera at schedule time so the bound layout matches the
    // dispatch. The seabed list is stashed by OceanExtractionSystem. Degrades
    // gracefully — no seabed tagged leaves the cascade deep, so the
    // shallow/shoreline terms stay off.
    auto& seabedDepth = feature.GetSeabedDepth();
    if (waterInView && feature.IsSeabedDepthReady() && seabedDepth.HasSeabeds() &&
        seabedDepth.BeginFrame(snapEye) &&
        feature.TryClaimSeabedDispatch(frameIndex))
    {
        auto* featurePtrDepth = &feature;
        const auto seabedParams = d.Frame.AllocUpload<OceanSeabedDepthParamsGPU>();
        if (seabedParams.Valid())
            seabedDepth.FillParams(*seabedParams.Ptr);
        const RenderGraph::RGTexture seabedRG = seabedDepth.ImportRG(d.Frame);
        auto* preparedDepth = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanSeabedDepth", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrDepth->GetSeabedDepth().GetPipelineId());
                p.Prepare([featurePtrDepth, preparedDepth, buffer = seabedParams.Buffer,
                           offset = seabedParams.Offset, rasterTexture = rasterSampling.Texture,
                           rasterSampler = rasterSampling.Sampler](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedDepth = featurePtrDepth->GetSeabedDepth().PrepareDispatch(ctx.GetDevice(), buffer, offset, rasterTexture, rasterSampler);
                    return preparedDepth->IsValid();
                });
                p.Write(seabedRG, RenderGraph::RGTextureWrite::Storage);
                // Raster capture sampled in the bake dispatch (binding 3):
                // the declared read keeps its layout ShaderReadOnly here and
                // stops the readback's CopySrc transition from hoisting past
                // this dispatch.
                if (rasterDepthRG.IsValid())
                    p.Read(rasterDepthRG, RenderGraph::RGTextureRead::SampledCompute);
            },
            [featurePtrDepth, preparedDepth](RenderGraph::RGContext& ctx)
            {
                featurePtrDepth->GetSeabedDepth().RecordDispatch(ctx.Cmd, *preparedDepth);
            });
        d.Frame.MarkOutput(seabedRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        feature.GetSplineRaster().Declare(d.Frame, device, 0u, seabedRG, seabedDepth.GetLayout(),
                                          seabedDepth.GetResolution());
    }

    // Flow bake: independent of the FFT dispatch (it advects the foam + scrolls the
    // surface detail UVs), so it has its own once-per-frame claim. Scheduled at
    // kEarlySetup BEFORE the foam sim (the foam advection
    // term reads this cascade) and before the world pass that samples it. Snaps to
    // the camera at schedule time so the bound layout matches the dispatch. The
    // flow-source list is stashed by OceanExtractionSystem. Degrades gracefully —
    // no flow source leaves the cascade at zero, so advection / UV scroll stay off.
    auto& flow = feature.GetFlow();
    if (waterInView && feature.IsFlowReady() && flow.HasSources() &&
        flow.BeginFrame(snapEye) &&
        feature.TryClaimFlowDispatch(frameIndex))
    {
        auto* featurePtrFlow = &feature;
        const auto flowParams = d.Frame.AllocUpload<OceanFlowParamsGPU>();
        if (flowParams.Valid())
            flow.FillParams(*flowParams.Ptr);
        // Declared write: the graph owns the ShaderResource->General transition
        // (imported textures are cull sinks, so no PreventCulling) and every
        // declared reader (foam, the surface span) forms a real RAW edge.
        const RenderGraph::RGTexture flowRG = flow.ImportRG(d.Frame);
        auto* preparedFlow = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanFlowSim", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrFlow->GetFlow().GetPipelineId());
                p.Prepare([featurePtrFlow, preparedFlow, buffer = flowParams.Buffer,
                           offset = flowParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedFlow = featurePtrFlow->GetFlow().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedFlow->IsValid();
                });
                p.Write(flowRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtrFlow, preparedFlow](RenderGraph::RGContext& ctx)
            {
                featurePtrFlow->GetFlow().RecordDispatch(ctx.Cmd, *preparedFlow);
            });
        // Restores the resting ShaderReadOnly at end of frame even when no
        // declared reader ran (surface declined), keeping the import claim and
        // cross-frame descriptor-direct consumers (other windows) valid. Probe
        // captures declare their reads (EmitForwardSampledRead), so they don't
        // ride this export.
        d.Frame.MarkOutput(flowRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        feature.GetSplineRaster().Declare(d.Frame, device, 1u, flowRG, flow.GetLayout(),
                                          flow.GetResolution());
    }

    // Dynamic (interactive) wave sim: independent of the FFT (spreading ripples
    // from impulses layer on top of any spectrum). Its own once-per-frame claim.
    // Scheduled at kEarlySetup before the world pass. Frame consumers bind the
    // planned final target; recording commits each step's history. The impulse list +
    // sim scalars are stashed by OceanExtractionSystem. Degrades gracefully — no
    // impulse leaves the cascade calm, so the surface reads spectrum waves only.
    if (feature.IsDynWavesReady() && feature.IsDynWavesEnabled() &&
        !feature.GetDynWaves().IsQuiescent() &&
        feature.GetDynWaves().GetPendingSubstepCount() > 0u &&
        feature.TryClaimDynWavesDispatch(rs.Spine().WorldFrameEpoch()))
    {
        auto* featurePtrDyn = &feature;
        RenderGraph::RGTexture dynWriteRG{};
        const auto& plan = feature.GetDynWaves().PlanSubsteps(d.Frame, snapEye);
        const uint32 substepCount = static_cast<uint32>(plan.Steps.size());
        for (uint32 substep = 0u; substep < substepCount; ++substep)
        {
            const auto step = plan.Steps[substep];
            const uint32 writeIndex = step.WriteIndex;
            auto* prepared = d.Frame.AllocatePassData<OceanPreparedSimulationDispatch>();
            dynWriteRG = feature.GetDynWaves().ImportWriteRG(d.Frame, writeIndex);
            const RenderGraph::RGTexture dynPrevRG =
                feature.GetDynWaves().ImportPrevRG(d.Frame, writeIndex);
            const RenderGraph::RGTexture dynSeabedRG =
                feature.IsSeabedDepthReady() ? feature.GetSeabedDepth().ImportRG(d.Frame)
                                             : RenderGraph::RGTexture{};
            const RenderGraph::RGTexture dynFlowRG =
                feature.IsFlowReady() ? feature.GetFlow().ImportRG(d.Frame)
                                      : RenderGraph::RGTexture{};

            const auto dynParams = d.Frame.AllocUpload<OceanDynWavesParamsGPU>();
            if (dynParams.Valid())
                feature.GetDynWaves().FillParams(*dynParams.Ptr, step, substep);
            d.Frame.AddPass(
                "OceanDynWavesSim", Rendering::PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(featurePtrDyn->GetDynWaves().GetPipelineId());
                    if (dynPrevRG.IsValid())
                        p.Read(dynPrevRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (dynSeabedRG.IsValid())
                        p.Read(dynSeabedRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (dynFlowRG.IsValid())
                        p.Read(dynFlowRG, RenderGraph::RGTextureRead::SampledCompute);
                    p.Write(dynWriteRG, RenderGraph::RGTextureWrite::Storage);
                    p.Prepare([featurePtrDyn, prepared, ownerPlan = &plan, substep,
                               buffer = dynParams.Buffer, offset = dynParams.Offset](RenderGraph::RGPrepareContext& ctx)
                    {
                        *prepared = featurePtrDyn->GetDynWaves().PrepareDispatch(
                            ctx.GetDevice(), buffer, offset, *ownerPlan, substep);
                        return prepared->IsValid();
                    });
                },
                [featurePtrDyn, prepared](RenderGraph::RGContext& ctx)
                {
                    featurePtrDyn->GetDynWaves().RecordDispatch(ctx.Cmd, *prepared);
                });
            d.Frame.MarkOutput(dynWriteRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        }

        // Height-query readback: its OWN pass so its sampled read of the freshly
        // written cascade is a real RAW edge. The sink is a CPU readback ring,
        // off-graph, hence PreventCulling.
        if (feature.IsDynWavesReadbackReady())
        {
            OceanCascadeLayoutGPU dynLayout = feature.GetDynWaves().LayoutInAnchor(d.Frame, snapEye.Anchor);
            const uint32 lodLimit = feature.GetLodCountLimit();
            if (lodLimit != 0u && dynLayout.LodCount > lodLimit)
                dynLayout.LodCount = lodLimit;

            auto& dynReadback = feature.GetDynWavesReadback();
            dynReadback.BeginFrame(snapEye);
            dynReadback.SetFrameInputs(feature.GetDynWavesTexture(d.Frame), feature.GetDynWavesSampler(),
                                       dynLayout);

            const auto rbParams = d.Frame.AllocUpload<OceanDynWavesQueryParamsGPU>();
            if (rbParams.Valid())
            {
                dynReadback.FillParams(*rbParams.Ptr);
                auto* rbPrepared = d.Frame.AllocatePassData<OceanPreparedReadbackDispatch>();
                d.Frame.AddPass(
                    "OceanDynWavesQuery", Rendering::PassPhase::kEarlySetup,
                    [&](RenderGraph::RGPassBuilder& p)
                    {
                        p.UsePipeline(featurePtrDyn->GetDynWavesReadback().GetPipelineId());
                        p.Read(dynWriteRG, RenderGraph::RGTextureRead::SampledCompute);
                        p.PreventCulling();
                        p.Prepare([featurePtrDyn, prepared = rbPrepared, frame = &d.Frame, buffer = rbParams.Buffer,
                                   offset = rbParams.Offset, values = rbParams.Ptr](RenderGraph::RGPrepareContext& ctx)
                        {
                            return !values || featurePtrDyn->GetDynWavesReadback().PrepareDispatch(
                                ctx.GetDevice(), *frame, buffer, offset, *values, *prepared);
                        });
                    },
                    [featurePtrDyn, prepared = rbPrepared](RenderGraph::RGContext& ctx)
                    {
                        featurePtrDyn->GetDynWavesReadback().RecordDispatch(
                            ctx.GetDevice(), ctx.Cmd, *prepared);
                    });
            }
        }
    }

    // Local wave-mask bake: per-body wave/chop multipliers. Independent of the
    // FFT and scheduled before the world pass so the surface samples this frame's
    // mask while applying spectrum and dynamic-wave displacement.
    if (waterInView && feature.IsWaveMaskReady() && feature.GetWaveMask().HasSources() &&
        feature.TryClaimWaveMaskDispatch(frameIndex))
    {
        feature.GetWaveMask().BeginFrame(snapEye);

        auto* featurePtrWaveMask = &feature;
        const auto maskParams = d.Frame.AllocUpload<OceanWaveMaskParamsGPU>();
        if (maskParams.Valid())
            feature.GetWaveMask().FillParams(*maskParams.Ptr);
        const RenderGraph::RGTexture maskRG = feature.GetWaveMask().ImportMaskRG(d.Frame);
        std::array<RenderGraph::RGTexture, kOceanLocalFFTMaskPages> maskPagesRG{};
        for (uint32 page = 0u; page < kOceanLocalFFTMaskPages; ++page)
            maskPagesRG[page] = feature.GetWaveMask().ImportLocalFFTMaskRG(d.Frame, page);
        auto* preparedWaveMask = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanWaveMaskSim", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrWaveMask->GetWaveMask().GetPipelineId());
                p.Prepare([featurePtrWaveMask, preparedWaveMask, buffer = maskParams.Buffer,
                           offset = maskParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedWaveMask = featurePtrWaveMask->GetWaveMask().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedWaveMask->IsValid();
                });
                p.Write(maskRG, RenderGraph::RGTextureWrite::Storage);
                for (const RenderGraph::RGTexture pageRG : maskPagesRG)
                    if (pageRG.IsValid())
                        p.Write(pageRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtrWaveMask, preparedWaveMask](RenderGraph::RGContext& ctx)
            {
                featurePtrWaveMask->GetWaveMask().RecordDispatch(ctx.Cmd, *preparedWaveMask);
            });
        d.Frame.MarkOutput(maskRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        for (const RenderGraph::RGTexture pageRG : maskPagesRG)
            if (pageRG.IsValid())
                d.Frame.MarkOutput(pageRG, RenderGraph::RGImageLayout::ShaderReadOnly);
    }

    // Clip bake: independent of the FFT dispatch, so it has its own once-per-frame
    // claim. Scheduled at kEarlySetup before the world pass that samples it. Snaps to the camera at
    // schedule time so the bound layout matches the dispatch. The clip-source list
    // is stashed by OceanExtractionSystem. Degrades gracefully — no clip source
    // leaves the cascade at the default state, so the surface stays solid.
    auto& clip = feature.GetClip();
    if (waterInView && feature.IsClipReady() && clip.HasSources() &&
        clip.BeginFrame(snapEye) &&
        feature.TryClaimClipDispatch(frameIndex))
    {
        auto* featurePtrClip = &feature;
        const auto clipParams = d.Frame.AllocUpload<OceanClipParamsGPU>();
        if (clipParams.Valid())
            clip.FillParams(*clipParams.Ptr);
        const RenderGraph::RGTexture clipRG = clip.ImportRG(d.Frame);
        auto* preparedClip = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanClipSim", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrClip->GetClip().GetPipelineId());
                p.Prepare([featurePtrClip, preparedClip, buffer = clipParams.Buffer,
                           offset = clipParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedClip = featurePtrClip->GetClip().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedClip->IsValid();
                });
                p.Write(clipRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtrClip, preparedClip](RenderGraph::RGContext& ctx)
            {
                featurePtrClip->GetClip().RecordDispatch(ctx.Cmd, *preparedClip);
            });
        d.Frame.MarkOutput(clipRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        feature.GetSplineRaster().Declare(d.Frame, device, 2u, clipRG, clip.GetLayout(),
                                          clip.GetResolution());
    }

    // Albedo bake: independent of the FFT dispatch, so it has its own once-per-frame
    // claim. Scheduled at kEarlySetup before the world pass that samples it. Snaps to the camera at
    // schedule time so the bound layout matches the dispatch. The albedo-source list
    // is stashed by OceanExtractionSystem. Degrades gracefully — no albedo source
    // leaves the cascade transparent, so the base water colour is unchanged.
    auto& albedo = feature.GetAlbedo();
    if (waterInView && feature.IsAlbedoReady() && albedo.HasSources() &&
        albedo.BeginFrame(snapEye) &&
        feature.TryClaimAlbedoDispatch(frameIndex))
    {
        auto* featurePtrAlbedo = &feature;
        const auto albedoParams = d.Frame.AllocUpload<OceanAlbedoParamsGPU>();
        if (albedoParams.Valid())
            albedo.FillParams(*albedoParams.Ptr);
        const RenderGraph::RGTexture albedoRG = albedo.ImportRG(d.Frame);
        auto* preparedAlbedo = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanAlbedoSim", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrAlbedo->GetAlbedo().GetPipelineId());
                p.Prepare([featurePtrAlbedo, preparedAlbedo, buffer = albedoParams.Buffer,
                           offset = albedoParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedAlbedo = featurePtrAlbedo->GetAlbedo().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedAlbedo->IsValid();
                });
                p.Write(albedoRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtrAlbedo, preparedAlbedo](RenderGraph::RGContext& ctx)
            {
                featurePtrAlbedo->GetAlbedo().RecordDispatch(ctx.Cmd, *preparedAlbedo);
            });
        d.Frame.MarkOutput(albedoRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        feature.GetSplineRaster().Declare(d.Frame, device, 3u, albedoRG, albedo.GetLayout(),
                                          albedo.GetResolution());
    }

    // Schedule the FFT wave simulation once per frame (the sim is global; views
    // share it). The declared Write on the displacement is what orders every
    // declared reader (foam, height-field bakes, the surface span) after it;
    // the FFT's INTERNAL chain textures stay manually barriered inside
    // RecordDispatch — they never leave the pass, so the graph cannot see them.
    if (simulateWaves && feature.IsFFTReady() && feature.TryClaimFFTDispatch(frameIndex))
    {
        auto* featurePtr = &feature;
        const auto fftParams = d.Frame.AllocUpload<OceanFFTParamsGPU>();
        if (fftParams.Valid())
            feature.GetFFT().FillParams(*fftParams.Ptr);
        const RenderGraph::RGTexture fftDispRG = feature.GetFFT().ImportDisplacementRG(d.Frame);
        auto* preparedFFT = d.Frame.AllocatePassData<OceanPreparedFFTDispatch>();
        d.Frame.AddPass(
            "OceanFFTGenerate", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                for (const auto pipeline : featurePtr->GetFFT().GetPipelineIds())
                    p.UsePipeline(pipeline);
                p.Prepare([featurePtr, preparedFFT, buffer = fftParams.Buffer,
                           offset = fftParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedFFT = featurePtr->GetFFT().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedFFT->IsValid();
                });
                p.Write(fftDispRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtr, preparedFFT](RenderGraph::RGContext& ctx)
            {
                featurePtr->GetFFT().RecordDispatch(ctx.Cmd, *preparedFFT);
            });
        d.Frame.MarkOutput(fftDispRG, RenderGraph::RGImageLayout::ShaderReadOnly);

        for (uint32 stream = 0u; stream < kMaxOceanLocalFFTStreams; ++stream)
        {
            if (!feature.IsLocalFFTReady(stream) ||
                !feature.TryClaimLocalFFTDispatch(stream, frameIndex))
            {
                continue;
            }

            auto* featurePtrLocal = &feature;
            const uint32 localStream = stream;
            const auto localFFTParams = d.Frame.AllocUpload<OceanFFTParamsGPU>();
            if (localFFTParams.Valid())
                feature.GetLocalFFT(stream).FillParams(*localFFTParams.Ptr);
            const RenderGraph::RGTexture localDispWriteRG =
                feature.GetLocalFFT(stream).ImportDisplacementRG(d.Frame);
            auto* preparedLocalFFT = d.Frame.AllocatePassData<OceanPreparedFFTDispatch>();
            d.Frame.AddPass(
                ("OceanLocalFFTGenerate" + std::to_string(stream)).c_str(),
                Rendering::PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    for (const auto pipeline : featurePtrLocal->GetLocalFFT(stream).GetPipelineIds())
                        p.UsePipeline(pipeline);
                    p.Prepare([featurePtrLocal, localStream, preparedLocalFFT, buffer = localFFTParams.Buffer,
                               offset = localFFTParams.Offset](RenderGraph::RGPrepareContext& ctx)
                    {
                        *preparedLocalFFT = featurePtrLocal->GetLocalFFT(localStream).PrepareDispatch(ctx.GetDevice(), buffer, offset);
                        return preparedLocalFFT->IsValid();
                    });
                    p.Write(localDispWriteRG, RenderGraph::RGTextureWrite::Storage);
                },
                [featurePtrLocal, localStream, preparedLocalFFT](RenderGraph::RGContext& ctx)
                {
                    featurePtrLocal->GetLocalFFT(localStream).RecordDispatch(ctx.Cmd, *preparedLocalFFT);
                });
            d.Frame.MarkOutput(localDispWriteRG, RenderGraph::RGImageLayout::ShaderReadOnly);

            if (feature.IsLocalHeightFieldReady(stream))
            {
                const OceanParamsGPU hp = feature.GetParams();
                auto& localHF = feature.GetLocalHeightField(stream);
                localHF.BeginFrame(snapEye);
                localHF.SetFrameInputs(feature.GetLocalDisplacementTexture(stream),
                                       feature.GetLocalDisplacementSampler(stream),
                                       feature.GetLocalFFT(stream).GetCascadeCount(), hp.SeaLevel,
                                       hp.Weight, hp.MaxHorizontalDisplacement,
                                       hp.MaxVerticalDisplacement);

                auto* featurePtrLocalHF = &feature;
                const auto localHFParams = d.Frame.AllocUpload<OceanHeightQueryParamsGPU>();
                if (localHFParams.Valid())
                    localHF.FillParams(*localHFParams.Ptr);
                // Declared read of the per-stream displacement: the RAW edge
                // orders this bake after its local FFT. PreventCulling stays:
                // the bake's sink is a CPU readback ring, invisible to the graph.
                const RenderGraph::RGTexture localDispRG =
                    feature.GetLocalFFT(stream).ImportDisplacementRG(d.Frame);
                auto* localHFPrepared = d.Frame.AllocatePassData<OceanPreparedReadbackDispatch>();
                d.Frame.AddPass(
                    ("OceanLocalHeightFieldBake" + std::to_string(stream)).c_str(),
                    Rendering::PassPhase::kEarlySetup,
                    [&](RenderGraph::RGPassBuilder& p)
                    {
                        p.UsePipeline(featurePtrLocalHF->GetLocalHeightField(stream).GetPipelineId());
                        if (localDispRG.IsValid())
                            p.Read(localDispRG, RenderGraph::RGTextureRead::SampledCompute);
                        p.PreventCulling();
                        p.Prepare([featurePtrLocalHF, prepared = localHFPrepared, frame = &d.Frame, localStream, buffer = localHFParams.Buffer,
                                   offset = localHFParams.Offset, values = localHFParams.Ptr](RenderGraph::RGPrepareContext& ctx)
                        {
                            return !values || featurePtrLocalHF->GetLocalHeightField(localStream).PrepareDispatch(
                                ctx.GetDevice(), *frame, buffer, offset, *values, *prepared);
                        });
                    },
                    [featurePtrLocalHF, prepared = localHFPrepared, localStream](RenderGraph::RGContext& ctx)
                    {
                        featurePtrLocalHF->GetLocalHeightField(localStream).RecordDispatch(
                            ctx.GetDevice(), ctx.Cmd, *prepared);
                    });
            }
        }

        // Buoyancy height-field bake: also reads this frame's FFT displacement, so
        // it runs in the same once-per-frame FFT claim, right after it. Snaps the
        // query tile to the same viewpoint camera as the sims, stashes the surface
        // shape controls, then records the bake (which reads back to the CPU).
        if (feature.IsHeightFieldReady())
        {
            const OceanParamsGPU hp = feature.GetParams();
            auto& hf = feature.GetHeightField();
            hf.BeginFrame(snapEye);
            hf.SetFrameInputs(feature.GetDisplacementTexture(), feature.GetDisplacementSampler(),
                              feature.GetFFT().GetCascadeCount(), hp.SeaLevel, hp.Weight,
                              hp.MaxHorizontalDisplacement, hp.MaxVerticalDisplacement);

            auto* featurePtrHF = &feature;
            const auto hfParams = d.Frame.AllocUpload<OceanHeightQueryParamsGPU>();
            if (hfParams.Valid())
                hf.FillParams(*hfParams.Ptr);
            // Declared read of this frame's displacement (RAW edge to the FFT
            // pass); PreventCulling stays — the sink is a CPU readback ring.
            const RenderGraph::RGTexture hfDispRG = feature.GetFFT().ImportDisplacementRG(d.Frame);
            auto* hfPrepared = d.Frame.AllocatePassData<OceanPreparedReadbackDispatch>();
            d.Frame.AddPass(
                "OceanHeightFieldBake", Rendering::PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(featurePtrHF->GetHeightField().GetPipelineId());
                    if (hfDispRG.IsValid())
                        p.Read(hfDispRG, RenderGraph::RGTextureRead::SampledCompute);
                    p.PreventCulling();
                    p.Prepare([featurePtrHF, prepared = hfPrepared, frame = &d.Frame, buffer = hfParams.Buffer,
                               offset = hfParams.Offset, values = hfParams.Ptr](RenderGraph::RGPrepareContext& ctx)
                    {
                        return !values || featurePtrHF->GetHeightField().PrepareDispatch(
                            ctx.GetDevice(), *frame, buffer, offset, *values, *prepared);
                    });
                },
                [featurePtrHF, prepared = hfPrepared](RenderGraph::RGContext& ctx)
                {
                    featurePtrHF->GetHeightField().RecordDispatch(
                        ctx.GetDevice(), ctx.Cmd, *prepared);
                });
        }

    }

    // Compose the tileable FFT bands into a world-coordinate cascade. The backing
    // tile snaps to the camera, but every output texel is evaluated from absolute
    // world XZ, so camera motion does not alter phase. The explicit RG dependency
    // orders this after FFT and before all combined-surface consumers.
    bool combineAvailable = false;
    RenderGraph::RGTexture combineRG{};
    if (simulateWaves && feature.IsCombineReady() && feature.IsCombineEnabled() && feature.IsFFTReady() &&
        feature.TryClaimCombineDispatch(frameIndex))
    {
        feature.GetCombineSim().BeginFrame(snapEye);
        const bool combineFlowReady =
            feature.IsFlowReady() && feature.IsFlowEnabled() && feature.GetFlow().HasSources();
        feature.GetCombineSim().SetFlowInputs(
            combineFlowReady ? feature.GetFlowTexture() : Rendering::TextureHandle{},
            combineFlowReady ? feature.GetFlowSampler() : Rendering::SamplerHandle{},
            combineFlowReady ? feature.GetFlow().LayoutInAnchor(snapEye.Anchor)
                             : OceanCascadeLayoutGPU{},
            1.0f, feature.GetParams().Time, combineFlowReady);
        const bool combineDynReady =
            feature.IsDynWavesReady() && feature.IsDynWavesEnabled() &&
            feature.GetDynWavesTexture(d.Frame).IsValid();
        feature.GetCombineSim().SetDynWavesInputs(
            combineDynReady ? feature.GetDynWavesTexture(d.Frame) : Rendering::TextureHandle{},
            combineDynReady ? feature.GetDynWavesSampler() : Rendering::SamplerHandle{},
            combineDynReady ? feature.GetDynWaves().LayoutInAnchor(d.Frame, snapEye.Anchor)
                            : OceanCascadeLayoutGPU{},
            feature.GetParams().DynWavesAmplitude,
            feature.GetParams().DynWavesHorizontalDisplacement,
            feature.GetParams().DynWavesDisplacementClamp, combineDynReady);
        auto* featurePtrCombine = &feature;
        const auto combineParams = d.Frame.AllocUpload<OceanCombineParamsGPU>();
        if (combineParams.Valid())
            feature.GetCombineSim().FillParams(*combineParams.Ptr);
        const RenderGraph::RGTexture fftReadRG = feature.GetFFT().ImportDisplacementRG(d.Frame);
        const RenderGraph::RGTexture combineFlowRG =
            combineFlowReady ? feature.GetFlow().ImportRG(d.Frame) : RenderGraph::RGTexture{};
        const RenderGraph::RGTexture combineDynRG =
            combineDynReady ? feature.GetDynWaves().ImportWriteRG(d.Frame) : RenderGraph::RGTexture{};
        combineRG = feature.GetCombineSim().ImportRG(d.Frame);
        auto* preparedCombine = d.Frame.AllocatePassData<OceanPreparedDispatch>();
        d.Frame.AddPass(
            "OceanCombineWaves", Rendering::PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(featurePtrCombine->GetCombineSim().GetPipelineId());
                p.Prepare([featurePtrCombine, preparedCombine, buffer = combineParams.Buffer,
                           offset = combineParams.Offset](RenderGraph::RGPrepareContext& ctx)
                {
                    *preparedCombine = featurePtrCombine->GetCombineSim().PrepareDispatch(ctx.GetDevice(), buffer, offset);
                    return preparedCombine->IsValid();
                });
                if (fftReadRG.IsValid())
                    p.Read(fftReadRG, RenderGraph::RGTextureRead::SampledCompute);
                if (combineFlowRG.IsValid())
                    p.Read(combineFlowRG, RenderGraph::RGTextureRead::SampledCompute);
                if (combineDynRG.IsValid())
                    p.Read(combineDynRG, RenderGraph::RGTextureRead::SampledCompute);
                p.Write(combineRG, RenderGraph::RGTextureWrite::Storage);
            },
            [featurePtrCombine, preparedCombine](RenderGraph::RGContext& ctx)
            {
                featurePtrCombine->GetCombineSim().RecordDispatch(ctx.Cmd, *preparedCombine);
            });
        d.Frame.MarkOutput(combineRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        combineAvailable = true;
    }
    else if (feature.IsCombineReadyForFrame(frameIndex))
    {
        combineRG = feature.GetCombineSim().ImportRG(d.Frame);
        combineAvailable = combineRG.IsValid();
    }

    // Owner-keyed arbitrary collision queries. Unlike the legacy camera tile,
    // this dispatch evaluates only the requested world points and therefore
    // covers off-screen/headless physics registrations without expanding a
    // fixed readback texture. Results land through a token-signaled ring and are
    // consumed by the provider on a later extraction tick.
    if (feature.IsGPUQueryReady())
    {
        feature.GetGPUQuery().PollCompleted(device);
        if (feature.GetGPUQuery().HasPending() && feature.IsFFTReady() &&
            feature.TryClaimGPUQueryDispatch(rs.Spine().WorldFrameEpoch()))
        {
            const bool queryDynWavesReady =
                feature.IsDynWavesReady() && feature.IsDynWavesEnabled() &&
                feature.GetDynWavesTexture(d.Frame).IsValid();
            const bool queryWaveMaskReady =
                feature.IsWaveMaskReady() && feature.GetWaveMask().HasSources() &&
                feature.GetWaveMaskTexture().IsValid();
            const bool querySeabedReady =
                feature.IsSeabedDepthReady() && feature.GetSeabedDepth().HasSeabeds() &&
                feature.GetSeabedDepthTexture().IsValid();
            feature.GetGPUQuery().SetFrameInputs(
                feature.GetDisplacementTexture(), feature.GetDisplacementSampler(),
                combineAvailable ? feature.GetCombineSim().GetTexture()
                                 : Rendering::TextureHandle{},
                combineAvailable ? feature.GetCombineSim().GetSampler()
                                 : Rendering::SamplerHandle{},
                queryDynWavesReady ? feature.GetDynWavesTexture(d.Frame)
                                   : Rendering::TextureHandle{},
                queryDynWavesReady ? feature.GetDynWavesSampler()
                                   : Rendering::SamplerHandle{},
                queryWaveMaskReady ? feature.GetWaveMaskTexture()
                                   : Rendering::TextureHandle{},
                queryWaveMaskReady ? feature.GetWaveMaskSampler()
                                   : Rendering::SamplerHandle{},
                querySeabedReady ? feature.GetSeabedDepthTexture()
                                 : Rendering::TextureHandle{},
                querySeabedReady ? feature.GetSeabedDepthSampler()
                                 : Rendering::SamplerHandle{});
            const OceanCascadeLayoutGPU combinedLayout =
                combineAvailable ? feature.GetCombineSim().GetLayout()
                                 : OceanCascadeLayoutGPU{};
            OceanGPUQueryExtraInputs extraQueryInputs{};
            extraQueryInputs.DynWavesAvailable = queryDynWavesReady;
            extraQueryInputs.WaveMaskAvailable = queryWaveMaskReady;
            extraQueryInputs.SeabedAvailable = querySeabedReady;
            extraQueryInputs.DynWavesAmplitude = feature.GetParams().DynWavesAmplitude;
            extraQueryInputs.Anchor = feature.GetAnchor();
            if (queryDynWavesReady)
                extraQueryInputs.DynWavesCascade =
                    feature.GetDynWaves().LayoutInAnchor(d.Frame, feature.GetAnchor());
            if (queryWaveMaskReady)
                extraQueryInputs.WaveMaskCascade =
                    feature.GetWaveMask().LayoutInAnchor(feature.GetAnchor());
            if (querySeabedReady)
                extraQueryInputs.SeabedCascade =
                    feature.GetSeabedDepth().LayoutInAnchor(feature.GetAnchor());
            const auto queryToken = feature.GetGPUQuery().PrepareNext(
                feature.GetParams(), combinedLayout, feature.GetCombineSim().GetAnchor(),
                combineAvailable && !queryWaveMaskReady, extraQueryInputs);
            if (queryToken != 0u)
            {
                const auto queryParams = d.Frame.AllocUpload<OceanGPUQueryParamsGPU>();
                if (queryParams.Valid())
                    feature.GetGPUQuery().FillParams(*queryParams.Ptr);
                const RenderGraph::RGTexture queryFFTRG =
                    feature.GetFFT().ImportDisplacementRG(d.Frame);
                const RenderGraph::RGTexture queryDynWavesRG =
                    queryDynWavesReady ? feature.GetDynWaves().ImportWriteRG(d.Frame)
                                       : RenderGraph::RGTexture{};
                const RenderGraph::RGTexture queryWaveMaskRG =
                    queryWaveMaskReady ? feature.GetWaveMask().ImportMaskRG(d.Frame)
                                       : RenderGraph::RGTexture{};
                const RenderGraph::RGTexture querySeabedRG =
                    querySeabedReady ? feature.GetSeabedDepth().ImportRG(d.Frame)
                                     : RenderGraph::RGTexture{};
                auto* featurePtrQuery = &feature;
                auto* queryPrepared = d.Frame.AllocatePassData<OceanPreparedQueryDispatch>();
                d.Frame.AddPass(
                    "OceanGPUQueries", Rendering::PassPhase::kEarlySetup,
                    [&](RenderGraph::RGPassBuilder& p)
                    {
                        p.UsePipeline(featurePtrQuery->GetGPUQuery().GetPipelineId());
                        if (queryFFTRG.IsValid())
                            p.Read(queryFFTRG, RenderGraph::RGTextureRead::SampledCompute);
                        if (combineAvailable && combineRG.IsValid())
                            p.Read(combineRG, RenderGraph::RGTextureRead::SampledCompute);
                        if (queryDynWavesRG.IsValid())
                            p.Read(queryDynWavesRG, RenderGraph::RGTextureRead::SampledCompute);
                        if (queryWaveMaskRG.IsValid())
                            p.Read(queryWaveMaskRG, RenderGraph::RGTextureRead::SampledCompute);
                        if (querySeabedRG.IsValid())
                            p.Read(querySeabedRG, RenderGraph::RGTextureRead::SampledCompute);
                        p.PreventCulling();
                        p.Prepare([featurePtrQuery, prepared = queryPrepared, frame = &d.Frame,
                                   queryToken, buffer = queryParams.Buffer,
                                   offset = queryParams.Offset, values = queryParams.Ptr](RenderGraph::RGPrepareContext& ctx)
                        {
                            return !values || featurePtrQuery->GetGPUQuery().PrepareDispatch(
                                ctx.GetDevice(), *frame, buffer, offset, *values, queryToken, *prepared);
                        });
                    },
                    [featurePtrQuery, prepared = queryPrepared](RenderGraph::RGContext& ctx)
                    {
                        featurePtrQuery->GetGPUQuery().RecordDispatch(ctx.Cmd, *prepared);
                    });
            }
        }
    }

    // FoamSim sums full-resolution FFT displacement so breaking crests and whitecaps
    // retain sub-cascade detail even if CombineCascade is enabled for the surface.
    const bool foamUseCombine = false;
    if (feature.IsFoamReady())
        feature.GetFoamSim().SetCombinedInputs(
            foamUseCombine ? feature.GetCombineSim().GetTexture()
                           : Rendering::TextureHandle{},
            foamUseCombine ? feature.GetCombineSim().GetSampler()
                           : Rendering::SamplerHandle{},
            foamUseCombine ? feature.GetCombineSim().GetLayout()
                           : OceanCascadeLayoutGPU{},
            foamUseCombine);

    // Foam simulation: runs once per frame after any scheduled FFT pass in source
    // order. The foam controls + dt are stashed by OceanExtractionSystem via
    // SetFrameInputs; the frame plan fixes each target and camera-snapped layout
    // without changing recorded history. Keeping this on its own
    // claim prevents the sampled foam layout from trailing the camera when the FFT
    // claim path is skipped by another view/path.
    if (waterInView && feature.IsFoamReady() && feature.GetFoamSim().GetPendingSubstepCount() > 0u &&
        feature.TryClaimFoamDispatch(rs.Spine().WorldFrameEpoch()))
    {
        // This declare consumes the pending substeps, so the hook that runs after it finds none: ask here.
        (void)device->RequestComputePipeline(feature.GetFoamSim().GetPipelineId());
        auto* featurePtrFoam = &feature;
        const RenderGraph::RGTexture foamDispRG = foamUseCombine
                                                     ? combineRG
                                                     : (feature.IsFFTReady()
                                                            ? feature.GetFFT().ImportDisplacementRG(d.Frame)
                                                            : RenderGraph::RGTexture{});
        const RenderGraph::RGTexture foamSeabedRG =
            feature.IsSeabedDepthReady() ? feature.GetSeabedDepth().ImportRG(d.Frame)
                                         : RenderGraph::RGTexture{};
        const RenderGraph::RGTexture foamFlowRG =
            feature.IsFlowReady() ? feature.GetFlow().ImportRG(d.Frame)
                                  : RenderGraph::RGTexture{};
        const auto& plan = feature.GetFoamSim().PlanSubsteps(d.Frame, snapEye);
        const uint32 substepCount = static_cast<uint32>(plan.Steps.size());
        Engine::Renderer::WdfViewClipmapRG foamWdf{};
        if (auto* wdf = rs.GetFeature<Engine::Renderer::WorldDistanceFieldFeature>();
            wdf && wdf->HasWorldData(d.View.worldId))
        {
            const float seaLevel = feature.GetParams().SeaLevel;
            const Mathematics::Vector3 focus{snapEye.X, seaLevel, snapEye.Z};
            foamWdf = wdf->EnsureViewClipmap(d.Frame, *device, d.View.worldId, static_cast<uint32>(d.View.id),
                                             focus, 48.0f);
        }
        if (foamWdf.IsValid())
            feature.GetFoamSim().SetWorldDistanceFieldParams(foamWdf.Resolution, foamWdf.CascadeCount,
                                                             feature.GetParams().SeaLevel);
        else
            feature.GetFoamSim().SetWorldDistanceFieldParams(0u, 0u, 0.0f);
        Rendering::RenderGraph::RGBuffer wdfDummyRG{};
        if (!foamWdf.IsValid())
        {
            Rendering::BufferDesc dummyDesc{};
            dummyDesc.size = 32u;
            dummyDesc.usage = static_cast<uint32>(Rendering::BufferUsage::Storage | Rendering::BufferUsage::TransferDst);
            dummyDesc.memoryUsage = Rendering::BufferMemoryUsage::DeviceLocal;
            dummyDesc.debugName = "OceanFoam.WdfDummy";
            wdfDummyRG = d.Frame.ImportPersistentBuffer("OceanFoam.WdfDummy", dummyDesc);
        }
        const Rendering::RenderGraph::RGBuffer foamCasRG = foamWdf.IsValid() ? foamWdf.CascadesBuf : wdfDummyRG;
        const Rendering::RenderGraph::RGBuffer foamDfRG = foamWdf.IsValid() ? foamWdf.DistanceFieldBuf : wdfDummyRG;
        for (uint32 substep = 0u; substep < substepCount; ++substep)
        {
            const auto step = plan.Steps[substep];
            const uint32 writeIndex = step.WriteIndex;
            auto* prepared = d.Frame.AllocatePassData<OceanPreparedSimulationDispatch>();
            const RenderGraph::RGTexture foamWriteRG =
                feature.GetFoamSim().ImportWriteRG(d.Frame, writeIndex);
            const RenderGraph::RGTexture foamPrevRG =
                feature.GetFoamSim().ImportPrevRG(d.Frame, writeIndex);
            const auto foamParams = d.Frame.AllocUpload<OceanFoamParamsGPU>();
            if (foamParams.Valid())
                feature.GetFoamSim().FillParams(*foamParams.Ptr, step, substep);
            d.Frame.AddPass(
                "OceanFoamSim", Rendering::PassPhase::kEarlySetup,
                [&](RenderGraph::RGPassBuilder& p)
                {
                    p.UsePipeline(featurePtrFoam->GetFoamSim().GetPipelineId());
                    if (foamPrevRG.IsValid())
                        p.Read(foamPrevRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (foamDispRG.IsValid())
                        p.Read(foamDispRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (foamSeabedRG.IsValid())
                        p.Read(foamSeabedRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (foamFlowRG.IsValid())
                        p.Read(foamFlowRG, RenderGraph::RGTextureRead::SampledCompute);
                    if (foamCasRG.IsValid())
                        p.Read(foamCasRG, RenderGraph::RGBufferRead::Storage);
                    if (foamDfRG.IsValid() && foamDfRG.Id != foamCasRG.Id)
                        p.Read(foamDfRG, RenderGraph::RGBufferRead::Storage);
                    p.Write(foamWriteRG, RenderGraph::RGTextureWrite::Storage);
                    p.Prepare([featurePtrFoam, prepared, ownerPlan = &plan, substep,
                               wdfCas = foamCasRG, wdfDf = foamDfRG,
                               buffer = foamParams.Buffer, offset = foamParams.Offset](RenderGraph::RGPrepareContext& ctx)
                    {
                        const Rendering::BufferHandle casBuf =
                            wdfCas.IsValid() ? ctx.GetBuffer(wdfCas) : Rendering::BufferHandle{};
                        const Rendering::BufferHandle dfBuf =
                            wdfDf.IsValid() ? ctx.GetBuffer(wdfDf) : Rendering::BufferHandle{};
                        *prepared = featurePtrFoam->GetFoamSim().PrepareDispatch(
                            ctx.GetDevice(), buffer, offset, *ownerPlan, substep, casBuf, dfBuf);
                        return prepared->IsValid();
                    });
                },
                [featurePtrFoam, prepared](RenderGraph::RGContext& ctx)
                {
                    featurePtrFoam->GetFoamSim().RecordDispatch(ctx.Cmd, *prepared);
                });
            d.Frame.MarkOutput(foamWriteRG, RenderGraph::RGImageLayout::ShaderReadOnly);
        }
    }

}

} // namespace GameEngine::Ocean
