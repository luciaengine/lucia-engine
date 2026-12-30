#include "Engine/Rendering/Pipeline/Nodes/ScreenSpaceReflectionsNode.h"
#include "Engine/Rendering/CameraAspectRatio.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SceneAccelerationStructureService.h"

#include "Core/Time.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Math.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include "SssrBlueNoiseData.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
// A ray record packs its pixel as x | (y << 16) into one uint
// (sssr_classify.comp), so each dimension must fit in 16 bits.
constexpr uint32_t kMaxPackedRayDimension = 0xffffu;
// Ray-list slots past the appended count are never fetched on the normal path —
// sssr_intersect.comp gates on Args.rayCount first. The sentinel keeps a stale
// slot benign if the count and the emitted grid ever disagree.
constexpr uint32_t kEmptyRayRecord = 0xffffffffu;
// Side of a denoise tile and of an average-radiance block. Every SSSR compute
// pass dispatches 8x8 workgroups, classify appends one list entry per tile, and
// reproject reduces one workgroup to one average-radiance texel — so the tile
// grid, the tile-list capacity and the average target's extent are all this one
// number. Must match kSssrAvgRadianceBlock in Includes/sssr_common.glsl.
constexpr uint32_t kDenoiseTileSize = 8u;

uint32_t SssrDebugMode()
{
    static const uint32_t value = []
    {
        if (const char* text = std::getenv("GE_SSSR_DEBUG"))
            return static_cast<uint32_t>(std::clamp(std::atoi(text), 0, 3));
        return 0u;
    }();
    return value;
}

// Pins the frame counter the SSSR shaders animate their blue noise and rate
// control from, so successive frames — and separate builds — produce the same
// stochastic sequence for the same pose. That turns an A/B comparison of two
// binaries into an exact diff instead of a noise-bounded one. Unset in every
// normal run; only the push constant is pinned, never the history bookkeeping,
// which would falsely invalidate history every frame.
std::optional<uint32_t> SssrFramePin()
{
    static const std::optional<uint32_t> value = []() -> std::optional<uint32_t>
    {
        const char* text = std::getenv("GE_SSSR_FRAME_PIN");
        if (!text || *text == '\0')
            return std::nullopt;
        return static_cast<uint32_t>(std::max(0, std::atoi(text)));
    }();
    return value;
}
struct RtReflectPushConstantsCPU
{
    Mathematics::Vector4 SunDirMaxDist;
    Mathematics::Vector4 SunColorRayBias;
    float RoughnessCutoff;
    float EdgeFade;
    uint32_t FrameIndex;
    uint32_t PolishedOnly;
    Mathematics::Vector4 ViewportRect;
};
static_assert(sizeof(RtReflectPushConstantsCPU) == 64u,
              "Must match RtReflectPC in rt_reflections_trace.comp");
} // namespace

ReflectionMode ScreenSpaceReflectionsNode::SelectReflectionMode(
    const PostProcessSettings& settings, const IDevice* device)
{
    const bool supportsRt = device && device->GetCapabilities().supportsRayQuery;
    const auto req = static_cast<Rendering::ReflectionMode>(std::clamp(settings.ReflectionMode, 0, 2));
    return Rendering::ResolveEffectiveReflectionMode(req, supportsRt);
}

ScreenSpaceReflectionsNode::~ScreenSpaceReflectionsNode()
{
    if (m_RtReflServices)
    {
        if (auto* sceneAS = m_RtReflServices->EnsureSceneAccelerationStructureService())
        {
            if (m_RtReflTlasSlot.IsValid())
                sceneAS->ReleaseTlasChannel(m_RtReflTlasSlot);
            sceneAS->RetireBufferDeferred(m_RtReflInstanceBuf);
            sceneAS->RetireBufferDeferred(m_RtReflMatBuf);
        }
    }
    m_RtReflInstanceCap = 0u;
    m_RtReflMatCap = 0u;
    if (!m_Device)
        return;
    if (m_BlueNoiseTexture.IsValid())
        m_Device->DestroyTexture(m_BlueNoiseTexture);
    if (m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
    if (m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
}

bool ScreenSpaceReflectionsNode::Initialize(std::string nodeId, std::string nodeJson,
                                            std::string* outError)
{
    m_Id = std::move(nodeId);
    try
    {
        auto j = nlohmann::json::parse(nodeJson);
        if (j.is_object())
        {
            m_PolishedOnly = j.value("polishedOnly", false);
            m_HalfRes = j.value("halfRes", false);
            if (j.contains("input") && j["input"].is_string())
                m_InputKey = j["input"].get<std::string>();
            if (j.contains("output") && j["output"].is_string())
                m_OutputKey = j["output"].get<std::string>();
        }
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    InitializePostWorldDepthResolve(m_TraceDepthResolve, m_Id + ".TraceDepthResolve");
    m_TracePyramid.Initialize(m_Id + ".TracePyramid",
                              std::string(R"({"reduce":"nearest","input":")") + Names::View::DepthResolvedPostOcean +
                                  R"("})",
                              nullptr);
    return true;
}

void ScreenSpaceReflectionsNode::Declare(RenderPipelineInstance& instance,
                                         const PipelineDeclareContext& ctx)
{
    if (auto* device = instance.GetRenderServices().GetDevice())
        LoadShaders(device);
    m_TraceDepthResolve.Declare(instance, ctx);
    m_TracePyramid.Declare(instance, ctx);
}

DescriptorSetHandle ScreenSpaceReflectionsNode::NewSet(IDevice* device, Program program,
                                                        const char* debugName) const
{
    DescriptorSetDesc desc{};
    desc.layout = m_Programs[program].Set0Layout;
    desc.transient = true;
    desc.debugName = debugName;
    return device->CreateDescriptorSet(desc);
}

PipelineHandle ScreenSpaceReflectionsNode::BeginProgram(RenderGraph::RGContext& ctx,
                                                         Program program,
                                                         DescriptorSetHandle set,
                                                         const PostProcessSettings& settings,
                                                         uint32_t frameIndex,
                                                         bool historyValid,
                                                         const Mathematics::Rect& viewportRect,
                                                         bool hasPlanarMask) const
{
    const ComputeProgram& p = m_Programs[program];
    PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(p.Pipeline);
    if (!pipeline.IsValid() || !ctx.Cmd)
        return {};
    ctx.Cmd->SetPipeline(pipeline);
    if (p.Meta && !p.Meta->PushConstants.empty())
    {
        NamedPushConstantWriter writer(*p.Meta, p.Meta->PushConstants[0].Name);
        if (writer.IsValid())
        {
            writer.Add("sssrIntensity", settings.SSSRIntensity);
            writer.Add("sssrMaxDistance", settings.SSSRMaxDistance);
            writer.Add("sssrThickness", settings.SSSRThickness);
            writer.Add("sssrEdgeFade", settings.SSSREdgeFade);
            writer.Add("sssrMaxSteps", settings.SSSRMaxSteps);
            writer.Add("frameIndex", frameIndex);
            writer.Add("historyValid", historyValid ? 1u : 0u);
            writer.Add("debugMode", SssrDebugMode());
            writer.Add("sampleQuality", settings.SSSRSampleQuality);
            writer.Add("multiBounce", settings.SSSRMultiBounce);
            writer.Add("hasPlanarMask", hasPlanarMask ? 1u : 0u);
            writer.Add("polishedOnly", m_PolishedOnly ? 1u : 0u);
            // Rect is four consecutive floats in the shader's member order.
            static_assert(sizeof(Mathematics::Rect) == 4 * sizeof(float));
            writer.Add("viewportRect", viewportRect);
            writer.Flush(ctx.Cmd);
        }
    }
    ctx.Cmd->BindDescriptorSet(0, set, pipeline);
    return pipeline;
}

uint32_t ScreenSpaceReflectionsNode::TraceFrameIndex(Rendering::ViewId view) const
{
    const ViewHistory* history = m_ViewHistory.Find(static_cast<uint32_t>(view));
    return history != nullptr ? history->TraceFrame : 0u;
}

Mathematics::Matrix4x4 ScreenSpaceReflectionsNode::PreviousInverseViewProjection(const Rendering::CameraData& current,
                                                                                 const Rendering::CameraData& previous)
{
    return Mathematics::Inverse(ResolveTemporalReprojection(current, previous).PreviousViewProj);
}



void ScreenSpaceReflectionsNode::DeclareForView(ViewDeclare& d)
{
    // The histories are stored at the pre-exposure P of the frame that wrote them, and the readers
    // rescale them by P over the previous frame's P. A frame of this view that renders without the
    // chain (SSSR inactive, an input missing) advances that P without writing the histories, so the
    // history state is dropped: the next frame that declares the chain starts it from scratch.
    if (!DeclareChain(d))
        m_ViewHistory.Erase(static_cast<uint32_t>(d.View.id));
}

void ScreenSpaceReflectionsNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    LoadShaders(device);
    const PostProcessSettings settings =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsSSSRActive() || !m_ShadersLoaded || ahead.View.worldPaused ||
        ahead.Services.Views().GetViewLetterbox(ahead.View.id).active)
        return;
    for (size_t i = 0; i < ProgramCount; ++i)
        if (m_Programs[i].Pipeline.IsValid())
            device->RequestComputePipeline(m_Programs[i].Pipeline);
    m_TraceDepthResolve.RequestPipelinesAhead(ahead);
    m_TracePyramid.RequestBuildPipelines(*device, ahead.RenderWidth, ahead.RenderHeight);
    if (SelectReflectionMode(settings, device) != Rendering::ReflectionMode::ScreenSpace &&
        m_RtReflPipeline.IsValid())
        device->RequestComputePipeline(m_RtReflPipeline);
}

bool ScreenSpaceReflectionsNode::DeclareChain(ViewDeclare& d)
{
    const RenderGraph::RGTexture input = d.ResolveTexture(m_InputKey);
    // Resolve the actual pool-backed output before publishing the inactive
    // stitch-through under the same blackboard name.
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    if (input.IsValid())
        d.PublishTexture(m_OutputKey, input);

    PostProcessSettings settings =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!settings.IsSSSRActive() || !m_ShadersLoaded || !input.IsValid() || !output.IsValid())
    {
        if (!m_LoggedSkipReason)
        {
            m_LoggedSkipReason = true;
            LOG_INFO("ScreenSpaceReflectionsNode: view {} skipping SSSR "
                     "(active={} intensity={} maxDistance={} maxSteps={} shaders={} "
                     "input={} output={})",
                     static_cast<uint32_t>(d.View.id), settings.IsSSSRActive(),
                     settings.SSSRIntensity, settings.SSSRMaxDistance, settings.SSSRMaxSteps,
                     m_ShadersLoaded, input.IsValid(), output.IsValid());
        }
        return false;
    }

    // The G-buffer comes only through the *.Written names ReflectionsProvider
    // publishes on frames it attaches the SSR MRT. Resolving the raw names
    // would succeed even on frames nothing writes them (blueprint-declared
    // resources materialize on demand; MSAA withholds the attachments), so a
    // valid handle alone is not evidence the surfaces exist.
    const auto specularWeight = d.ResolveTexture(Names::View::SSRSpecularWeightWritten);
    const auto specularRadiance = d.ResolveTexture(Names::View::SSRSpecularRadianceWritten);
    const RenderGraph::RGTexture normalRoughness =
        d.ResolveTexture(Names::View::NormalRoughnessWritten);
    if (!normalRoughness.IsValid() || !specularWeight.IsValid() || !specularRadiance.IsValid())
    {
        if (!m_WarnedGBufferMissing)
        {
            m_WarnedGBufferMissing = true;
            LOG_WARNING("ScreenSpaceReflectionsNode: SSSR is active for view {} but the world "
                        "pass did not supply the normal and specular targets this frame. "
                        "Skipping SSSR. Check the world pass attachments and resolves.",
                        static_cast<uint32_t>(d.View.id));
        }
        return false;
    }
    // The depth after its last writer: the ocean step's resolve after the water, which follows the
    // phase-B recover, else the same copy taken here, which the fog and the exposure meter then
    // reuse. View.DepthResolved is taken before both, so a trace from it would start at the seabed
    // or the sky under a water pixel and miss what phase B drew. The ray origin, the march, the hit
    // test and the composite's sky test all read this one depth.
    const RenderGraph::RGTexture depth = DeclarePostWorldDepth(d, m_TraceDepthResolve);
    // Nearest-surface (MAX) pyramid of that depth: the intersect's crossing test needs the tile
    // NEAREST depth, not the occlusion HZB's farthest bound (which over-steps).
    m_TracePyramid.DeclareForView(d);
    const RenderGraph::RGTexture hzb = d.ResolveTexture(Names::View::SSRHiZ);
    const PipelineBufferBindingRG viewParams = d.ResolveBuffer(Names::Res::ViewParams);
    // Scene colour and the specular radiance are stored at the frame's pre-exposure P and the
    // histories at the previous frame's: the trace, the reprojection and the temporal resolve read
    // the view's ExposureHistory.
    const PipelineBufferBindingRG exposure = ResolveViewExposureHistory(d);
    if (!depth.IsValid() || !hzb.IsValid() || !viewParams.IsValid() || !exposure.IsValid())
    {
        if (!m_LoggedSkipReason)
        {
            m_LoggedSkipReason = true;
            LOG_WARNING("ScreenSpaceReflectionsNode: view {} skipping SSSR — "
                        "depth={} hzb={} viewParams={} (the trace depth or its pyramid did not "
                        "build: the depth_copy or hzb_build shaders are missing)",
                        static_cast<uint32_t>(d.View.id), depth.IsValid(), hzb.IsValid(),
                        viewParams.IsValid());
        }
        return false;
    }

    const uint32_t width = d.RenderWidth;
    const uint32_t height = d.RenderHeight;
    if (width == 0 || height == 0 || width > kMaxPackedRayDimension ||
        height > kMaxPackedRayDimension)
    {
        if (!m_LoggedSkipReason)
        {
            m_LoggedSkipReason = true;
            LOG_WARNING("ScreenSpaceReflectionsNode: view {} skipping SSSR — extent {}x{}",
                        static_cast<uint32_t>(d.View.id), width, height);
        }
        return false;
    }

    // The kernels convert between target UV and the camera's NDC on every ray,
    // so they need the rectangle the world was actually rasterized into. It is
    // the same ViewLetterbox the motion pass reads to decide its sentinel.
    const Mathematics::Rect viewportRect =
        ComputeViewportRect(d.Services.Views().GetViewLetterbox(d.View.id), width, height);

    const auto motionVectors = m_MotionVectors.Declare(d);
    if (!motionVectors.IsValid())
    {
        if (!m_LoggedSkipReason)
        {
            m_LoggedSkipReason = true;
            LOG_WARNING("ScreenSpaceReflectionsNode: view {} skipping SSSR — motion vectors unavailable",
                        static_cast<uint32_t>(d.View.id));
        }
        return false;
    }
    struct ReprojectionParams { float PrevInvViewProj[16]; };
    auto reprojectionParams = d.Frame.AllocUpload<ReprojectionParams>();
    if (!reprojectionParams.Valid())
        return false;
    const ViewDeformationClock clock =
        d.Services.TemporalHistory().ResolveDeformationClock(Time::GetCumulativeSeconds());
    const ViewTemporalSample currentSample{d.Services.Views().ResolveCameraData(d.View.id),
                                           clock.TimeSeconds,
                                           d.Services.GetScrollAnimationTimeSeconds(), clock.Origin};
    // A declare path: the rotation takes the frame stream's submitted-frame
    // count so a declared-and-abandoned frame never becomes a later previous.
    bool previousValid = false;
    const auto* previousSample = d.Services.TemporalHistory().Advance(
        d.View.id, d.Frame.FrameIndex(), currentSample, d.Frame.SubmittedFrameCount(),
        &previousValid);
    const Matrix4x4 previousInvVP = PreviousInverseViewProjection(currentSample.Camera, previousSample->Camera);
    std::memcpy(reprojectionParams.Ptr->PrevInvViewProj, previousInvVP.Data(), sizeof(float) * 16);

    const uint64_t frameIndex64 = d.Frame.FrameIndex();
    ViewHistory& vh = m_ViewHistory.GetOrInsert(static_cast<uint32_t>(d.View.id));
    // History is per-view and always holds THIS view's previous render, so its
    // validity does not depend on the frame index being exactly +1. The graph
    // frame index is a per-window stream counter, and an OnDemand view that
    // lapses (hidden tab, collapsed pane, inactive split) resumes with an
    // arbitrary jump in it — a strict +1 test would throw away valid surviving
    // history on every such resume and leave fresh stochastic noise every
    // frame. The reproject pass's per-pixel depth test handles disocclusion
    // when the gap is large or the camera moved.
    //
    // Whether the physical we read still holds what we wrote is the pool's
    // question, not ours: an idle age-out, a resize realloc or a device rebuild
    // all hand back a fresh, undefined physical under the same name and desc,
    // which extent equality cannot detect. historyFresh is filled by the imports
    // below and folded into historyValid there.
    const bool historyRendered = vh.HistoryFrame > 0ull && vh.LastWrittenFrame != frameIndex64 &&
                                 vh.Width == width && vh.Height == height;
    const auto* viewDesc = d.Services.Views().FindViewDesc(d.View.id);
    const ViewContentStamp content =
        ViewContentStamp::Capture(d.Services, viewDesc != nullptr ? viewDesc->worldId : 0u);
    const bool viewStill = historyRendered && previousValid &&
                           ViewContentStamp::ViewIsStill(
                               vh.Content, content, previousSample->Camera, currentSample.Camera,
                               ViewMotionVectors::ViewHasMovers(d.Services, d.View.id, content.WorldId));
    if (!viewStill)
        ++vh.NoiseFrame;
    vh.Content = content;
    const uint32_t parity = static_cast<uint32_t>(vh.HistoryFrame++ & 1ull);
    vh.LastWrittenFrame = frameIndex64;
    vh.Width = width;
    vh.Height = height;

    // One workgroup of every SSSR pass covers one tile. When halfRes is enabled
    // on the software trace path, the trace/denoise chain runs at half resolution
    // while Composite and sceneHistory remain at full native resolution.
    const bool wantsHalfRes =
        m_HalfRes && width >= 2u && height >= 2u &&
        SelectReflectionMode(settings, d.Services.GetDevice()) == ReflectionMode::ScreenSpace;
    const uint32_t outGx = (width + kDenoiseTileSize - 1u) / kDenoiseTileSize;
    const uint32_t outGy = (height + kDenoiseTileSize - 1u) / kDenoiseTileSize;
    const uint32_t traceWidth = wantsHalfRes ? ((width + 1u) / 2u) : width;
    const uint32_t traceHeight = wantsHalfRes ? ((height + 1u) / 2u) : height;
    const uint32_t gx = (traceWidth + kDenoiseTileSize - 1u) / kDenoiseTileSize;
    const uint32_t gy = (traceHeight + kDenoiseTileSize - 1u) / kDenoiseTileSize;

    TextureDesc workDesc{};
    workDesc.width = traceWidth;
    workDesc.height = traceHeight;
    workDesc.mipLevels = 1;
    workDesc.arrayLayers = 1;
    workDesc.sampleCount = 1;
    workDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    workDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess |
                                           TextureUsage::ShaderResource);
    TextureDesc fullDesc = workDesc;
    fullDesc.width = width;
    fullDesc.height = height;

    workDesc.debugName = "SSSR.Radiance";
    const auto radiance = d.Frame.CreateTexture(d.PassName("Radiance").c_str(), workDesc);
    workDesc.debugName = "SSSR.HitData";
    const auto hitData = d.Frame.CreateTexture(d.PassName("HitData").c_str(), workDesc);
    workDesc.debugName = "SSSR.Reprojected";
    const auto reprojected = d.Frame.CreateTexture(d.PassName("Reprojected").c_str(), workDesc);
    workDesc.debugName = "SSSR.ReprojectedMoments";
    const auto reprojectedMoments =
        d.Frame.CreateTexture(d.PassName("ReprojectedMoments").c_str(), workDesc);
    workDesc.debugName = "SSSR.Prefiltered";
    const auto prefiltered = d.Frame.CreateTexture(d.PassName("Prefiltered").c_str(), workDesc);

    // Block-scale reflection reference: reproject reduces each of its workgroups
    // to one texel here, the prefilter samples it back bilinearly. 1/64 of the
    // frame's area, and the widest support in the denoise chain.
    TextureDesc avgDesc = workDesc;
    avgDesc.width = gx;
    avgDesc.height = gy;
    avgDesc.debugName = "SSSR.AverageRadiance";
    const auto avgRadiance =
        d.Frame.CreateTexture(d.PassName("AverageRadiance").c_str(), avgDesc);
    // Reflection radiance at the frame's pre-exposure (rgb; the alphas are confidence). The hit
    // data and the moments are not colour.
    d.MarkPreExposed(radiance);
    d.MarkPreExposed(reprojected);
    d.MarkPreExposed(prefiltered);
    d.MarkPreExposed(avgRadiance);

    TextureDesc historyDesc = workDesc;
    historyDesc.persistent = true;
    const std::string historyBase =
        "SSSR.View" + std::to_string(static_cast<uint32_t>(d.View.id));
    historyDesc.debugName = "SSSR.History";
    const auto historyWrite = d.Frame.ImportPersistentTexture(
        (historyBase + ".History" + std::to_string(parity)).c_str(), historyDesc);
    bool historyReadFresh = false;
    const auto historyRead = d.Frame.ImportPersistentTexture(
        (historyBase + ".History" + std::to_string(parity ^ 1u)).c_str(), historyDesc,
        &historyReadFresh);
    historyDesc.debugName = "SSSR.Moments";
    const auto momentsWrite = d.Frame.ImportPersistentTexture(
        (historyBase + ".Moments" + std::to_string(parity)).c_str(), historyDesc);
    bool momentsReadFresh = false;
    const auto momentsRead = d.Frame.ImportPersistentTexture(
        (historyBase + ".Moments" + std::to_string(parity ^ 1u)).c_str(), historyDesc,
        &momentsReadFresh);
    // World normal (oct), roughness and log2 linear depth. Half-float log
    // depth retains relative precision near and far at half the bandwidth of
    // RGBA32F; the shader decodes before its 2% relative validation.
    TextureDesc surfaceDesc = historyDesc;
    surfaceDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    surfaceDesc.debugName = "SSSR.SurfaceHistory";
    const auto surfaceWrite = d.Frame.ImportPersistentTexture(
        (historyBase + ".Surface" + std::to_string(parity)).c_str(), surfaceDesc);
    bool surfaceReadFresh = false;
    const auto surfaceRead = d.Frame.ImportPersistentTexture(
        (historyBase + ".Surface" + std::to_string(parity ^ 1u)).c_str(), surfaceDesc,
        &surfaceReadFresh);
    // Previous frame's final composited color (written by Composite, read
    // reprojected by next frame's Intersect for multi-bounce). Single mip: the
    // contact-hardening LOD clamps to 0 on this path; the prefilter compensates.
    TextureDesc sceneHistoryDesc = fullDesc;
    sceneHistoryDesc.persistent = true;
    sceneHistoryDesc.debugName = "SSSR.SceneHistory";
    const auto sceneHistoryWrite = d.Frame.ImportPersistentTexture(
        (historyBase + ".Scene" + std::to_string(parity)).c_str(), sceneHistoryDesc);
    bool sceneHistoryReadFresh = false;
    const auto sceneHistoryRead = d.Frame.ImportPersistentTexture(
        (historyBase + ".Scene" + std::to_string(parity ^ 1u)).c_str(), sceneHistoryDesc,
        &sceneHistoryReadFresh);
    // Reflection radiance and the composited scene, stored at the frame's pre-exposure (the
    // moments hold luminance and its square, not colour).
    d.MarkPreExposed(historyRead);
    d.MarkPreExposed(historyWrite);
    d.MarkPreExposed(sceneHistoryRead);
    d.MarkPreExposed(sceneHistoryWrite);

    // A fresh physical on any history plane means nothing we wrote survives:
    // accumulate from scratch this frame rather than blending against undefined
    // memory (Intersect's multi-bounce read of the scene history is gated on the
    // same flag). The pool arms discharge at the bottom, once the passes that
    // rewrite these planes have actually been declared.
    const bool historyValid =
        historyRendered && !historyReadFresh && !momentsReadFresh && !sceneHistoryReadFresh &&
        !surfaceReadFresh;

    const ReflectionMode effectiveReflectionMode = SelectReflectionMode(settings, d.Services.GetDevice());
    const bool wantsRtRefl =
        (effectiveReflectionMode == ReflectionMode::RayTraced ||
         effectiveReflectionMode == ReflectionMode::Hybrid) &&
        m_RtReflPipeline.IsValid();
    SceneAccelerationStructureService::SceneTlasBuildResult tlasRes{};
    if (wantsRtRefl)
    {
        if (auto* sceneAS = d.Services.EnsureSceneAccelerationStructureService();
            sceneAS && sceneAS->GetBackend())
        {
            if (!m_RtReflTlasSlot.IsValid())
            {
                m_RtReflTlasSlot = sceneAS->AcquireTlasChannel("RTReflections");
                m_RtReflServices = &d.Services;
            }
            if (m_RtReflTlasSlot.IsValid())
            {
                tlasRes = sceneAS->DeclareSceneTlasAndMaterialsRG(
                    d.Frame, m_RtReflTlasSlot, m_RtReflInstanceBuf, m_RtReflInstanceCap, m_RtReflMatBuf,
                    m_RtReflMatCap, "RTReflections.ASBuild", &d.Services.Materials());
            }
        }
    }
    const bool hardwareTrace = m_RtReflTlasSlot.IsValid() && tlasRes.TlasBuilt &&
                               tlasRes.InstanceCount > 0u && tlasRes.MaterialTableBuffer.IsValid();
    // IsSSSRActive requires positive steps. Zero in this view's dispatch
    // constants means the hardware pass owns every ray, including misses.
    if (hardwareTrace)
        settings.SSSRMaxSteps = 0;

    // Keep a valid descriptor for the shared classifier on the hardware path.
    BufferDesc rayDesc{};
    const size_t rayBytes = (hardwareTrace ? 1u : static_cast<size_t>(traceWidth) * traceHeight) * sizeof(uint32_t);
    rayDesc.size = rayBytes;
    rayDesc.stride = sizeof(uint32_t);
    rayDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    rayDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    rayDesc.debugName = "SSSR.RayList";
    const auto rayList = d.Frame.CreateBuffer(d.PassName("RayList").c_str(), rayDesc);

    // One denoise tile per entry; the prefilter runs one workgroup per entry.
    BufferDesc tileDesc{};
    const size_t tileBytes = static_cast<size_t>(gx) * gy * sizeof(uint32_t);
    tileDesc.size = tileBytes;
    tileDesc.stride = sizeof(uint32_t);
    tileDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    tileDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    tileDesc.debugName = "SSSR.DenoiseTileList";
    const auto tileList = d.Frame.CreateBuffer(d.PassName("DenoiseTileList").c_str(), tileDesc);

    BufferDesc argsDesc{};
    // Two VkDispatchIndirectCommand triples: Intersect's ray dispatch at offset 0,
    // Prefilter's tile dispatch at offset kTileArgsOffset. Classify appends into
    // each triple's fourth word (the count vkCmdDispatchIndirect does not read),
    // and PrepareArgs turns those counts into the grids. Field order is shared
    // with the shaders through Includes/sssr_dispatch.glsl.
    constexpr size_t kArgsBytes = sizeof(uint32_t) * 8u;
    constexpr size_t kTileArgsOffset = sizeof(uint32_t) * 4u;
    argsDesc.size = kArgsBytes;
    argsDesc.stride = sizeof(uint32_t);
    argsDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect |
                                           BufferUsage::TransferDst);
    argsDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    argsDesc.debugName = "SSSR.IndirectArgs";
    const auto indirectArgs = d.Frame.CreateBuffer(d.PassName("IndirectArgs").c_str(), argsDesc);

    if (!radiance.IsValid() || !hitData.IsValid() || !reprojected.IsValid() ||
        !reprojectedMoments.IsValid() || !prefiltered.IsValid() || !avgRadiance.IsValid() ||
        !historyWrite.IsValid() || !historyRead.IsValid() || !momentsWrite.IsValid() ||
        !momentsRead.IsValid() || !rayList.IsValid() || !indirectArgs.IsValid() ||
        !tileList.IsValid() || !surfaceRead.IsValid() || !surfaceWrite.IsValid())
    {
        if (!m_LoggedSkipReason)
        {
            m_LoggedSkipReason = true;
            LOG_WARNING("ScreenSpaceReflectionsNode: view {} skipping SSSR — work/history "
                        "resource create failed",
                        static_cast<uint32_t>(d.View.id));
        }
        return false;
    }

    if (!m_LoggedChainDeclared)
    {
        m_LoggedChainDeclared = true;
        LOG_INFO("ScreenSpaceReflectionsNode: view {} declaring SSSR chain {}x{} (trace {}x{} halfRes={}) "
                 "intensity={}",
                 static_cast<uint32_t>(d.View.id), width, height, traceWidth, traceHeight, wantsHalfRes, settings.SSSRIntensity);
    }

    vh.TraceFrame = SssrFramePin().value_or(vh.NoiseFrame);
    const uint32_t frameIndex = vh.TraceFrame;

    // Reset the append counter/dispatch args and sentinel-fill the rounded
    // tail of the ray list before classification writes compact records.
    d.Frame.AddPass(
        d.PassName("ClearRayList").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Write(rayList, RenderGraph::RGBufferWrite::CopyDst);
            p.Write(indirectArgs, RenderGraph::RGBufferWrite::CopyDst);
        },
        [rayList, indirectArgs, rayBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd) return;
            ctx.Cmd->FillBuffer(ctx.GetBuffer(rayList), 0, rayBytes, kEmptyRayRecord);
            ctx.Cmd->FillBuffer(ctx.GetBuffer(indirectArgs), 0, kArgsBytes, 0u);
        });

    d.Frame.AddPass(
        d.PassName("ClassifyTiles").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Classify].Pipeline);
            p.Read(specularWeight, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(momentsRead, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(surfaceRead, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(motionVectors, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
            p.Write(radiance, RenderGraph::RGTextureWrite::Storage);
            p.Write(hitData, RenderGraph::RGTextureWrite::Storage);
            // Classify defines the prefilter's whole target; the prefilter itself
            // only visits listed tiles. This is what keeps the pixels it skips out
            // of the temporal resolve's neighbourhood statistics as zero rather
            // than as aliased transient memory.
            p.Write(prefiltered, RenderGraph::RGTextureWrite::Storage);
            p.Write(rayList, RenderGraph::RGBufferWrite::Storage);
            p.Write(indirectArgs, RenderGraph::RGBufferWrite::Storage);
            p.Write(tileList, RenderGraph::RGBufferWrite::Storage);
        },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice();
            if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, Classify, "SSSR.Classify.Set0");
            const auto& meta = *m_Programs[Classify].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddCombinedImageSampler("uSpecularWeight", ctx.GetTexture(specularWeight), m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                           m_PointSampler);
            writer.AddStorageBuffer("RayList", ctx.GetBuffer(rayList), 0, rayBytes);
            writer.AddStorageBuffer("Args", ctx.GetBuffer(indirectArgs), 0, kArgsBytes);
            writer.AddStorageBuffer("TileList", ctx.GetBuffer(tileList), 0, tileBytes);
            writer.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(motionVectors),
                                           m_PointSampler);
            writer.AddCombinedImageSampler("uMoments", ctx.GetTexture(momentsRead), m_PointSampler);
            writer.AddCombinedImageSampler("uSurfaceHistory", ctx.GetTexture(surfaceRead), m_PointSampler);
            writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                    viewParams.Size);
            writer.Flush();
            Detail::BindStorageImageByName(device, set, meta, "uRadiance",
                                           ctx.GetTexture(radiance));
            Detail::BindStorageImageByName(device, set, meta, "uHitData",
                                           ctx.GetTexture(hitData));
            Detail::BindStorageImageByName(device, set, meta, "uPrefiltered",
                                           ctx.GetTexture(prefiltered));
            if (BeginProgram(ctx, Classify, set, settings, frameIndex, historyValid, viewportRect, false).IsValid())
                ctx.Cmd->Dispatch(gx, gy, 1);
        });

    // One thread, between the appends and the first consumer of the grids they
    // drive. A workgroup count is not something an atomic can produce: it has to be
    // bounded at the dispatch-width limit and the overflow spilled into Y, which is
    // a division over the final count rather than a running maximum.
    d.Frame.AddPass(
        d.PassName("PrepareArgs").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[PrepareArgs].Pipeline);
            p.Read(indirectArgs, RenderGraph::RGBufferRead::Storage);
            p.Write(indirectArgs, RenderGraph::RGBufferWrite::Storage);
            },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice();
            if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, PrepareArgs, "SSSR.PrepareArgs.Set0");
            const auto& meta = *m_Programs[PrepareArgs].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddStorageBuffer("Args", ctx.GetBuffer(indirectArgs), 0, kArgsBytes);
            writer.Flush();
            if (BeginProgram(ctx, PrepareArgs, set, settings, frameIndex, historyValid, viewportRect, false)
                    .IsValid())
                ctx.Cmd->Dispatch(1, 1, 1);
        });

    if (hardwareTrace)
    {
        Mathematics::Vector3 sunToLight{0.4f, 0.8f, 0.4f};
        Mathematics::Vector3 sunColor{0.0f, 0.0f, 0.0f};
        if (const ExtractedLight* sun =
                SelectPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
        {
            sunToLight =
                Mathematics::Vector3{-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]}
                    .NormalizeOr(sunToLight);
            sunColor = Mathematics::Vector3{sun->color[0], sun->color[1], sun->color[2]} *
                       sun->intensity;
        }

        RtReflectPushConstantsCPU rtPc{};
        rtPc.RoughnessCutoff = std::clamp(settings.RtRoughnessCutoff, 0.02f, 1.0f);
        rtPc.EdgeFade = settings.SSSREdgeFade;
        rtPc.PolishedOnly = m_PolishedOnly ? 1u : 0u;
        rtPc.ViewportRect = Mathematics::Vector4{viewportRect.X, viewportRect.Y, viewportRect.Width, viewportRect.Height};
        rtPc.SunDirMaxDist = Mathematics::Vector4{
            sunToLight.x, sunToLight.y, sunToLight.z,
            std::max(settings.RtMaxRayDistance, 1.0f)};
        rtPc.SunColorRayBias = Mathematics::Vector4{
            sunColor.x, sunColor.y, sunColor.z,
            std::max(settings.RtRayBias, 0.0001f)};
        rtPc.FrameIndex = frameIndex;

        const TlasSlotHandle tlasSlot = m_RtReflTlasSlot;
        const RenderGraph::RGAccelerationStructure tlasRG = tlasRes.TlasRG;
        const BufferHandle matBuf = tlasRes.MaterialTableBuffer;
        const size_t matBytes = tlasRes.MaterialTableBytes;
        d.Frame.AddComputePass(
            d.PassName("RTReflections").c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_RtReflPipeline);
                p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
                if (tlasRG.IsValid())
                    p.Read(tlasRG);
                p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(specularRadiance, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(input, RenderGraph::RGTextureRead::SampledCompute);
                p.Write(radiance, RenderGraph::RGTextureWrite::Storage);
                p.Write(hitData, RenderGraph::RGTextureWrite::Storage);
            },
            [this, depth, normalRoughness, input, specularRadiance, radiance, hitData, tlasSlot, matBuf, matBytes,
             viewParams, exposure, rtPc, gx, gy](
                RenderGraph::RGContext& ctx)
            {
                auto* device = ctx.GetDevice();
                if (!device || !ctx.Cmd)
                    return;
                const auto pipe = ctx.GetOrCreatePipelineVariant(m_RtReflPipeline);
                if (!pipe.IsValid())
                    return;
                auto set = device->CreateDescriptorSet(m_RtReflSet0);
                if (!set.IsValid())
                    return;
                const auto depthTex = ctx.GetTexture(depth);
                const auto nrTex = ctx.GetTexture(normalRoughness);
                const auto envTex = ctx.GetTexture(input);
                const auto radTex = ctx.GetTexture(radiance);
                const auto hitTex = ctx.GetTexture(hitData);
                if (!depthTex.IsValid() || !nrTex.IsValid() || !envTex.IsValid() ||
                    !radTex.IsValid() || !hitTex.IsValid())
                    return;

                DescriptorSetUpdate tlasUpd{};
                tlasUpd.binding = 0u;
                tlasUpd.type = DescriptorType::AccelerationStructure;
                tlasUpd.accelerationStructures = {tlasSlot};
                device->UpdateDescriptorSet(set, tlasUpd);
                device->UpdateCombinedImageSamplers(
                    set, 1u, std::vector<Rendering::TextureHandle>{depthTex},
                    std::vector<Rendering::SamplerHandle>{m_PointSampler});
                device->UpdateCombinedImageSamplers(
                    set, 2u, std::vector<Rendering::TextureHandle>{nrTex},
                    std::vector<Rendering::SamplerHandle>{m_PointSampler});
                device->UpdateCombinedImageSamplers(
                    set, 3u, std::vector<Rendering::TextureHandle>{envTex},
                    std::vector<Rendering::SamplerHandle>{m_LinearSampler});
                device->UpdateStorageImageBinding(set, 4u, radTex);
                device->UpdateStorageImageBinding(set, 5u, hitTex);
                device->UpdateStorageBufferBinding(set, 6u, matBuf, 0u, matBytes);
                device->UpdateBufferBinding(set, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                device->UpdateStorageBufferBinding(set, 8u, exposure.Buffer, exposure.Offset, exposure.Size);
                device->UpdateCombinedImageSamplers(set, 9u, std::vector<Rendering::TextureHandle>{m_BlueNoiseTexture},
                                                    std::vector<Rendering::SamplerHandle>{m_PointSampler});
                device->UpdateCombinedImageSamplers(
                    set, 10u, std::vector<Rendering::TextureHandle>{ctx.GetTexture(specularRadiance)},
                    std::vector<Rendering::SamplerHandle>{m_PointSampler});

                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetPushConstants(rtPc);
                ctx.Cmd->BindDescriptorSet(0u, set, pipe);
                ctx.Cmd->Dispatch(gx, gy, 1u);
            });
    }
    else
    {
        d.Frame.AddPass(
            d.PassName("Intersect").c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_Programs[Intersect].Pipeline);
                p.Read(input, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(motionVectors, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(hzb, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(specularWeight, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(specularRadiance, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(sceneHistoryRead, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
                p.Read(rayList, RenderGraph::RGBufferRead::Storage);
                // Two accesses on one buffer: the dispatch grid as indirect args, and
                // the ray count the shader gates its lanes on as an SSBO. The graph ORs
                // both into the barrier scope; declaring only the indirect access would
                // leave the shader read unsynchronized.
                p.Read(indirectArgs, RenderGraph::RGBufferRead::Indirect);
                p.Read(indirectArgs, RenderGraph::RGBufferRead::Storage);
                p.Write(radiance, RenderGraph::RGTextureWrite::Storage);
                p.Write(hitData, RenderGraph::RGTextureWrite::Storage);
            },
            [=, this](RenderGraph::RGContext& ctx)
            {
                auto* device = ctx.GetDevice();
                if (!device || !ctx.Cmd) return;
                auto set = NewSet(device, Intersect, "SSSR.Intersect.Set0");
                const auto& meta = *m_Programs[Intersect].Meta;
                NamedDescriptorWriter writer(device, set, meta, 0);
                writer.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(input), m_LinearSampler);
                writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
                writer.AddCombinedImageSampler("uHZB", ctx.GetTexture(hzb), m_PointSampler);
                writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                               m_PointSampler);
                writer.AddCombinedImageSampler("uBlueNoise", m_BlueNoiseTexture, m_PointSampler);
                writer.AddCombinedImageSampler("uSpecularWeight", ctx.GetTexture(specularWeight), m_PointSampler);
                writer.AddCombinedImageSampler("uSpecularRadiance", ctx.GetTexture(specularRadiance), m_PointSampler);
                writer.AddCombinedImageSampler("uPrevScene", ctx.GetTexture(sceneHistoryRead),
                                               m_LinearSampler);
                writer.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
                writer.AddStorageBuffer("RayList", ctx.GetBuffer(rayList), 0, rayBytes);
                writer.AddStorageBuffer("Args", ctx.GetBuffer(indirectArgs), 0, kArgsBytes);
                writer.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(motionVectors),
                                               m_PointSampler);
                writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                        viewParams.Size);
                writer.Flush();
                Detail::BindStorageImageByName(device, set, meta, "uRadiance",
                                               ctx.GetTexture(radiance));
                Detail::BindStorageImageByName(device, set, meta, "uHitData",
                                               ctx.GetTexture(hitData));
                if (BeginProgram(ctx, Intersect, set, settings, frameIndex, historyValid, viewportRect, false)
                        .IsValid())
                    ctx.Cmd->DispatchIndirect(ctx.GetBuffer(indirectArgs), 0);
            });
    }

    d.Frame.AddPass(
        d.PassName("Reproject").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Reproject].Pipeline);
            p.Read(radiance, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(hitData, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(motionVectors, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(historyRead, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(momentsRead, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(surfaceRead, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(reprojected, RenderGraph::RGTextureWrite::Storage);
            p.Write(reprojectedMoments, RenderGraph::RGTextureWrite::Storage);
            // Full-screen, so every average-radiance texel is defined. The
            // prefilter's apron reads blocks outside its own denoise tile, and
            // that read is only safe while this producer covers the whole frame.
            p.Write(avgRadiance, RenderGraph::RGTextureWrite::Storage);
        },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice(); if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, Reproject, "SSSR.Reproject.Set0");
            const auto& meta = *m_Programs[Reproject].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddCombinedImageSampler("uCurrent", ctx.GetTexture(radiance), m_PointSampler);
            writer.AddCombinedImageSampler("uHitData", ctx.GetTexture(hitData), m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                           m_PointSampler);
            writer.AddCombinedImageSampler("uHistory", ctx.GetTexture(historyRead), m_LinearSampler);
            writer.AddCombinedImageSampler("uMoments", ctx.GetTexture(momentsRead), m_PointSampler);
            writer.AddCombinedImageSampler("uSurfaceHistory", ctx.GetTexture(surfaceRead),
                                           m_PointSampler);
            writer.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(motionVectors),
                                           m_PointSampler);
            writer.AddUniformBuffer("SssrReprojection", reprojectionParams.Buffer,
                                    reprojectionParams.Offset, sizeof(ReprojectionParams));
            writer.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                    viewParams.Size);
            writer.Flush();
            Detail::BindStorageImageByName(device, set, meta, "uReprojected",
                                           ctx.GetTexture(reprojected));
            Detail::BindStorageImageByName(device, set, meta, "uReprojectedMoments",
                                           ctx.GetTexture(reprojectedMoments));
            Detail::BindStorageImageByName(device, set, meta, "uAvgRadiance",
                                           ctx.GetTexture(avgRadiance));
            if (BeginProgram(ctx, Reproject, set, settings, frameIndex, historyValid, viewportRect, false).IsValid())
                ctx.Cmd->Dispatch(gx, gy, 1);
        });

    d.Frame.AddPass(
        d.PassName("Prefilter").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Prefilter].Pipeline);
            p.Read(radiance, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(avgRadiance, RenderGraph::RGTextureRead::SampledCompute);
            // The temporal half of the drive signal. Zero on a converged static
            // pose by construction, which is why the spatial half exists.
            p.Read(reprojectedMoments, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Read(tileList, RenderGraph::RGBufferRead::Storage);
            // As for Intersect: indirect args plus an SSBO read of the tile count
            // the workgroup gate gets its bound from.
            p.Read(indirectArgs, RenderGraph::RGBufferRead::Indirect);
            p.Read(indirectArgs, RenderGraph::RGBufferRead::Storage);
            p.Write(prefiltered, RenderGraph::RGTextureWrite::Storage);
        },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice(); if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, Prefilter, "SSSR.Prefilter.Set0");
            const auto& meta = *m_Programs[Prefilter].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddCombinedImageSampler("uRadiance", ctx.GetTexture(radiance), m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                           m_PointSampler);
            // Linear: a pixel reads a blend of its own block's average and its
            // neighbours', so the reference varies smoothly across a block edge.
            writer.AddCombinedImageSampler("uAvgRadiance", ctx.GetTexture(avgRadiance),
                                           m_LinearSampler);
            writer.AddCombinedImageSampler("uReprojectedMoments",
                                           ctx.GetTexture(reprojectedMoments), m_PointSampler);
            writer.AddStorageBuffer("TileList", ctx.GetBuffer(tileList), 0, tileBytes);
            writer.AddStorageBuffer("Args", ctx.GetBuffer(indirectArgs), 0, kArgsBytes);
            writer.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                    viewParams.Size);
            writer.Flush();
            Detail::BindStorageImageByName(device, set, meta, "uFiltered",
                                           ctx.GetTexture(prefiltered));
            // One workgroup per denoise tile. Tiles with no reflective pixel are
            // never launched, so the cost tracks the reflective share of the frame
            // instead of its resolution.
            if (BeginProgram(ctx, Prefilter, set, settings, frameIndex, historyValid, viewportRect, false).IsValid())
                ctx.Cmd->DispatchIndirect(ctx.GetBuffer(indirectArgs), kTileArgsOffset);
        });

    // History resources are persistent exports. Record the compute dispatch on
    // the graphics queue so their final ownership is export-safe even when no
    // later graphics pass samples them this frame.
    d.Frame.AddPass(
        d.PassName("TemporalResolve").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Temporal].Pipeline);
            p.Read(prefiltered, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(reprojected, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(reprojectedMoments, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(historyWrite, RenderGraph::RGTextureWrite::Storage);
            p.Write(momentsWrite, RenderGraph::RGTextureWrite::Storage);
            p.Write(surfaceWrite, RenderGraph::RGTextureWrite::Storage);
            p.Read(hitData, RenderGraph::RGTextureRead::SampledCompute);
        },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice(); if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, Temporal, "SSSR.Temporal.Set0");
            const auto& meta = *m_Programs[Temporal].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddCombinedImageSampler("uCurrent", ctx.GetTexture(prefiltered), m_PointSampler);
            writer.AddCombinedImageSampler("uHitData", ctx.GetTexture(hitData), m_PointSampler);
            writer.AddCombinedImageSampler("uReprojected", ctx.GetTexture(reprojected), m_PointSampler);
            writer.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            writer.AddCombinedImageSampler("uReprojectedMoments",
                                           ctx.GetTexture(reprojectedMoments), m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                           m_PointSampler);
            writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                    viewParams.Size);
            writer.Flush();
            Detail::BindStorageImageByName(device, set, meta, "uHistoryOut",
                                           ctx.GetTexture(historyWrite));
            Detail::BindStorageImageByName(device, set, meta, "uMomentsOut",
                                           ctx.GetTexture(momentsWrite));
            Detail::BindStorageImageByName(device, set, meta, "uSurfaceOut",
                                           ctx.GetTexture(surfaceWrite));
            if (BeginProgram(ctx, Temporal, set, settings, frameIndex, historyValid, viewportRect, false).IsValid())
                ctx.Cmd->Dispatch(gx, gy, 1);
        });

    const auto planarMask = d.ResolveTexture(Names::View::PlanarReflectionMask);
    d.Frame.AddPass(
        d.PassName("Composite").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Composite].Pipeline);
            p.Read(input, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(historyWrite, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(depth, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(normalRoughness, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(specularWeight, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(specularRadiance, RenderGraph::RGTextureRead::SampledCompute);
            if (planarMask.IsValid())
                p.Read(planarMask, RenderGraph::RGTextureRead::SampledCompute);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
            p.Write(sceneHistoryWrite, RenderGraph::RGTextureWrite::Storage);
        },
        [=, this](RenderGraph::RGContext& ctx)
        {
            auto* device = ctx.GetDevice(); if (!device || !ctx.Cmd) return;
            auto set = NewSet(device, Composite, "SSSR.Composite.Set0");
            const auto& meta = *m_Programs[Composite].Meta;
            NamedDescriptorWriter writer(device, set, meta, 0);
            writer.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(input), m_PointSampler);
            writer.AddCombinedImageSampler("uReflections", ctx.GetTexture(historyWrite),
                                           wantsHalfRes ? m_LinearSampler : m_PointSampler);
            writer.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            writer.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness),
                                           m_PointSampler);
            writer.AddCombinedImageSampler("uSpecularWeight", ctx.GetTexture(specularWeight), m_PointSampler);
            writer.AddCombinedImageSampler("uSpecularRadiance", ctx.GetTexture(specularRadiance), m_PointSampler);
            writer.AddCombinedImageSampler("uPlanarMask", ctx.GetTexture(planarMask.IsValid() ? planarMask : depth), m_PointSampler);
            writer.AddUniformBuffer("ViewParams", viewParams.Buffer, viewParams.Offset,
                                    viewParams.Size);
            writer.Flush();
            Detail::BindStorageImageByName(device, set, meta, "uOutput", ctx.GetTexture(output));
            Detail::BindStorageImageByName(device, set, meta, "uSceneHistoryOut",
                                           ctx.GetTexture(sceneHistoryWrite));
            if (BeginProgram(ctx, Composite, set, settings, frameIndex, historyValid, viewportRect, planarMask.IsValid())
                    .IsValid())
                ctx.Cmd->Dispatch(outGx, outGy, 1);
        });

    // Mark only now that the passes declaring the full-surface writes exist:
    // marking before the early-outs above would discharge the pool's freshness
    // arm on a frame that never declared the rewrite, and the next frame would
    // blend against an undefined physical as "resident" history.
    d.Frame.MarkPersistentTextureInitialized(historyWrite);
    d.Frame.MarkPersistentTextureInitialized(momentsWrite);
    d.Frame.MarkPersistentTextureInitialized(surfaceWrite);
    d.Frame.MarkPersistentTextureInitialized(sceneHistoryWrite);

    d.PublishTexture(m_OutputKey, output);
    return true;
}

void ScreenSpaceReflectionsNode::LoadShaders(IDevice* device)
{
    if (m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;
    if (!device->GetCapabilities().supportsFilterableFloat32)
    {
        // The intersect/reproject taps sample R32F sources (HZB, resolved
        // depth) through filtering samplers; with reflected filterability the
        // layouts say Float, and binding an R32F view to a Float layout needs
        // WebGPU's float32-filterable feature. Without it the bind fails and
        // an invalid pass poisons the shared per-frame encoder — decline
        // instead (the effect stays a no-op; a persisted scene setting must
        // not black the screen).
        LOG_INFO("ScreenSpaceReflectionsNode: SSSR needs float32-filterable, which this "
                 "adapter lacks; the effect stays inactive.");
        return;
    }
    constexpr std::array<const char*, ProgramCount> paths = {
        "Shaders/sssr_classify.shaderpkg",  "Shaders/sssr_prepare_args.shaderpkg",
        "Shaders/sssr_intersect.shaderpkg", "Shaders/sssr_reproject.shaderpkg",
        "Shaders/sssr_prefilter.shaderpkg", "Shaders/sssr_temporal.shaderpkg",
        "Shaders/sssr_composite.shaderpkg"};
    constexpr std::array<const char*, ProgramCount> names = {
        "SSSR_Classify",  "SSSR_PrepareArgs", "SSSR_Intersect", "SSSR_Reproject",
        "SSSR_Prefilter", "SSSR_Temporal",    "SSSR_Composite"};

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage package{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device->PreferredShaderSource(), package, &error))
        {
            LOG_WARNING("ScreenSpaceReflectionsNode: failed to load {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        auto cs = package.stageBytes.find("cs");
        if (cs == package.stageBytes.end() || cs->second.empty())
        {
            LOG_WARNING("ScreenSpaceReflectionsNode: {} has no compute stage", paths[i]);
            ok = false;
            continue;
        }
        auto& out = m_Programs[i];
        out.Meta = std::make_unique<ShaderMeta>(std::move(package.meta));
        ComputePipelineDesc desc{};
        desc.ComputeShader =
            std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
        desc.DebugName = names[i];
        auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
        {
            if (setIndex != 0)
                return;
            // Combined-image bindings cook to WGSL `texture_2d<f32>` + filtering
            // `sampler`. A compute layout that leaves imageFilterableFloat unset
            // declares UnfilterableFloat, which cannot pair with a filtering
            // sampler — pipeline creation fails and the invalid pipeline poisons
            // the frame encoder (black canvas, including UI). Intersect/reproject
            // also filter R32F sources (HZB, resolved depth); that bind needs
            // float32-filterable, which LoadShaders already declines without.
            for (auto& b : layout.bindings)
            {
                if (b.type == DescriptorType::CombinedImageSampler ||
                    b.type == DescriptorType::Texture)
                    b.imageFilterableFloat = true;
            }
            out.Set0Layout = layout;
        };
        std::string applyError;
        MaterialHelper::ApplyShaderMetaToComputeDesc(
            *device, *out.Meta, desc, MaterialBuilder::MergeMode::Auto,
            {true, 128}, patchLayout, &applyError);
        out.Pipeline = device->InternComputePipeline(std::move(desc));
        ok &= out.Pipeline.IsValid();
    }
    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("SSSR.PointClamp"));
    if (!m_LinearSampler.IsValid())
        m_LinearSampler =
            device->CreateSampler(SamplerDesc::MaterialLinearClamp("SSSR.LinearClamp"));

    // Upload the precomputed blue-noise tile once. The intersect samples it with
    // GE_BlueNoise (wrap addressing via texelFetch mod, so PointClamp is fine).
    if (!m_BlueNoiseTexture.IsValid())
    {
        TextureDesc bnDesc{};
        bnDesc.width = kSssrBlueNoiseSize;
        bnDesc.height = kSssrBlueNoiseSize;
        bnDesc.mipLevels = 1;
        bnDesc.arrayLayers = 1;
        bnDesc.sampleCount = 1;
        bnDesc.format = static_cast<uint32_t>(TextureFormat::R8G8_UNORM);
        bnDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        bnDesc.debugName = "SSSR.BlueNoise";
        m_BlueNoiseTexture = device->CreateTexture(bnDesc);
        if (m_BlueNoiseTexture.IsValid())
            Rendering::UploadTexture2D(device, m_BlueNoiseTexture, kSssrBlueNoiseRG,
                                       kSssrBlueNoiseSize, kSssrBlueNoiseSize,
                                       static_cast<size_t>(kSssrBlueNoiseSize) * 2u,
                                       "SSSR.BlueNoiseStaging");
    }

    if (device->GetCapabilities().supportsRayQuery && !m_RtReflPipeline.IsValid())
    {
        std::vector<uint8_t> reflSpv = Utils::TryLoadShaderFile("Shaders/rt_reflections_trace.comp.spv");
        if (!reflSpv.empty())
        {
            DescriptorSetLayoutDesc set0{};
            set0.debugName = "RTReflections.Set0";
            auto mk = [](uint32_t slot, DescriptorType t, const char* name)
            {
                DescriptorBinding b{};
                b.binding = slot;
                b.type = t;
                b.count = 1u;
                b.shaderStages = kShaderStageCompute;
                b.debugName = name;
                return b;
            };
            set0.bindings = {
                mk(0u, DescriptorType::AccelerationStructure, "uTlas"),
                mk(1u, DescriptorType::CombinedImageSampler, "uDepth"),
                mk(2u, DescriptorType::CombinedImageSampler, "uNormalRoughness"),
                mk(3u, DescriptorType::CombinedImageSampler, "uSceneColor"),
                mk(4u, DescriptorType::StorageImage, "uRadianceOut"),
                mk(5u, DescriptorType::StorageImage, "uHitDataOut"),
                mk(6u, DescriptorType::StorageBuffer, "RtMaterialTable"),
                mk(7u, DescriptorType::UniformBuffer, "ViewParams"),
                mk(8u, DescriptorType::StorageBuffer, "uExposure"),
                mk(9u, DescriptorType::CombinedImageSampler, "uBlueNoise"),
                mk(10u, DescriptorType::CombinedImageSampler, "uSpecularRadiance"),
            };
            m_RtReflSet0.layout = set0;
            ComputePipelineDesc rtDesc{};
            rtDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(reflSpv));
            rtDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
            rtDesc.PushConstants.Size = sizeof(RtReflectPushConstantsCPU);
            rtDesc.PushConstants.StageMask = kShaderStageCompute;
            rtDesc.DebugName = "RTReflections.Trace";
            m_RtReflPipeline = device->InternComputePipeline(std::move(rtDesc));
        }
    }

    m_ShadersLoaded = ok && m_PointSampler.IsValid() && m_LinearSampler.IsValid() &&
                      m_BlueNoiseTexture.IsValid();
    if (!m_ShadersLoaded)
    {
        LOG_WARNING("ScreenSpaceReflectionsNode: SSSR shaders did not load "
                    "(programs={} pointSampler={} linearSampler={} blueNoise={})",
                    ok, m_PointSampler.IsValid(), m_LinearSampler.IsValid(),
                    m_BlueNoiseTexture.IsValid());
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
