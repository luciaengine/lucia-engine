#include "Engine/Rendering/SceneReflectionProbeEnvironmentSource.h"

#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/IrradianceReadbackFeature.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PipelineVariantCache.h"
#include "Engine/Rendering/ProbeCaptureWorldPass.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "EnvironmentCubeFaces.h"
#include "RenderServicesDetail.h"

#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Camera/CameraDerivation.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Core/SpecializationConstants.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace GameEngine
{
namespace Engine::Renderer
{
using namespace GameEngine::Rendering;

namespace
{
// Probe-prefixed to stay distinct from SkyEnvironmentSource.cpp's anonymous-namespace
// twins when a unity build merges both files into one translation unit.
constexpr uint32_t kProbeConvolveGroup = 8;
constexpr float kFallbackDeltaTimeSeconds = 1.0f / 60.0f;
constexpr float kCaptureNearPlane = 0.005f;
static_assert(ImageBasedLightingFeature::kNumCaptureFaces == CubeFaceCapture::kFaceCount,
              "the probe captures the IBL feature's cube");

void HashBytes(uint64_t& h, const void* data, size_t bytes)
{
    h = Hashing::Fnv1a64(data, bytes, h);
}

uint64_t MixDigest(uint64_t base, uint32_t generation)
{
    uint64_t h = base != 0 ? base : Hashing::kFnv1a64OffsetBasis;
    HashBytes(h, &generation, sizeof(generation));
    return h != 0 ? h : 1;
}
} // namespace

SceneReflectionProbeEnvironmentSource::SceneReflectionProbeEnvironmentSource(RenderServices& services)
    : m_Services(&services),
      m_Capture(services)
{
}

SceneReflectionProbeEnvironmentSource::~SceneReflectionProbeEnvironmentSource() = default;

void SceneReflectionProbeEnvironmentSource::SetProbe(const SceneReflectionProbeEnvironmentDesc& desc)
{
    const bool worldChanged = desc.WorldId != m_Desc.WorldId;
    m_Desc = desc;
    // Keep the sky background's probe overrides current from frame one:
    // BaseDigest() hashes the capture sky's InputDigest(), whose effective
    // settings fold these in — pushing them only at capture time would shift
    // the digest after the first bake and schedule one spurious rebake.
    SkyEnvironmentProbeOverrides skyOverrides{};
    skyOverrides.Intensity = 1.0f;
    skyOverrides.ExposureEV = CaptureDesc().ExposureEV;
    skyOverrides.RotationRadians = CaptureDesc().RotationRadians;
    skyOverrides.LowerHemisphereDarkness = CaptureDesc().LowerHemisphereDarkness;
    m_Capture.Sky().SetProbeOverrides(skyOverrides);
    EnsureViews();

    // A world retarget cancels the old cycle. A new arm must precede capture
    // so extraction and culling are fed by the correct world's entities.
    if (worldChanged && IsBaking())
    {
        m_CaptureState = CaptureState::Idle;
        m_Capture.Disarm();
        m_LastBaseDigest = 0;
    }
}

void SceneReflectionProbeEnvironmentSource::EnsureViews()
{
    m_Capture.EnsureView("Probe." + std::to_string(m_Desc.SourceKey));
}

void SceneReflectionProbeEnvironmentSource::ArmFaces(uint32_t faceMask)
{
    CubeFaceCaptureDesc capture{};
    capture.Position = CaptureDesc().Position;
    capture.Ranges = MakeFaceRanges();
    capture.Layers = CaptureDesc().CapturedLayers;
    capture.WorldId = CaptureDesc().WorldId;
    m_Capture.Arm(capture, faceMask);
}

uint64_t SceneReflectionProbeEnvironmentSource::BaseDigest() const
{
    if (!HasActiveContent())
        return 0;

    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    constexpr char kTag[] = "SceneReflectionProbeEnvironmentSource";
    HashBytes(h, kTag, sizeof(kTag) - 1);
    HashBytes(h, &m_Desc.SourceKey, sizeof(m_Desc.SourceKey));
    HashBytes(h, &m_ManualRevision, sizeof(m_ManualRevision));
    HashBytes(h, &m_Desc.SceneEditDigest, sizeof(m_Desc.SceneEditDigest));
    // A Once capture can finish while its materials are still compiling.
    // Revisit it when pass variants actually publish, including cache hits.
    HashBytes(h, &m_MaterialReadyGeneration, sizeof(m_MaterialReadyGeneration));
    const uint64_t materialContent = m_Desc.SceneEditDigest == 0 ? Material::GetGlobalContentEpoch() : 0;
    HashBytes(h, &materialContent, sizeof(materialContent));
    HashBytes(h, &m_Desc.WorldId, sizeof(m_Desc.WorldId));
    HashBytes(h, &m_Desc.Position, sizeof(m_Desc.Position));
    HashBytes(h, &m_Desc.InfluenceRadius, sizeof(m_Desc.InfluenceRadius));
    HashBytes(h, &m_Desc.MaxDistance, sizeof(m_Desc.MaxDistance));
    HashBytes(h, &m_Desc.CaptureEnvironment, sizeof(m_Desc.CaptureEnvironment));
    HashBytes(h, &m_Desc.CapturedLayers.Bits, sizeof(m_Desc.CapturedLayers.Bits));
    HashBytes(h, &m_Desc.ExposureEV, sizeof(m_Desc.ExposureEV));
    HashBytes(h, &m_Desc.RotationRadians, sizeof(m_Desc.RotationRadians));
    HashBytes(h, &m_Desc.CaptureResolution, sizeof(m_Desc.CaptureResolution));
    HashBytes(h, &m_Desc.UpdateMode, sizeof(m_Desc.UpdateMode));
    HashBytes(h, &m_Desc.RealtimeUpdateInterval, sizeof(m_Desc.RealtimeUpdateInterval));
    // The capture's background is the live sky rendered through the capture's sky,
    // so the sky's bake inputs are this probe's bake inputs too: a time-of-day or
    // atmosphere edit invalidates the captured cube. Without this, a probe keeps
    // serving the old sky's lighting until some probe field happens to change
    // ("Once" means not continuous, not immune to a changed environment).
    const uint64_t skyDigest = m_Capture.Sky().InputDigest();
    HashBytes(h, &skyDigest, sizeof(skyDigest));
    // ALSO hash the sky state the sky-view LUT actually CONTAINS: a bake fired
    // on the change frame can sample the not-yet-recomputed LUT (the recompute
    // may land a frame later or in another window's stream) and silently keep
    // the previous sky. When the LUT catches up this digest moves again and
    // the corrective rebake fires — convergence instead of a stale capture.
    const uint64_t lutDigest = m_Capture.Sky().MaterializedLutDigest();
    HashBytes(h, &lutDigest, sizeof(lutDigest));
    // ECS-owned probes supply a spatially scoped scene digest. Direct users
    // without that digest retain the conservative world-membership fallback.
    const uint64_t contentDigest = m_Services && m_Desc.SceneEditDigest == 0
        ? m_Services->GetWorldRenderContentDigest(m_Desc.WorldId)
        : 0;
    HashBytes(h, &contentDigest, sizeof(contentDigest));
    // A capture taken while a pipeline built is missing that draw. The epoch moves when the draw can draw.
    const SceneProbeWorldEpochs epochs = WorldEpochs();
    HashBytes(h, &epochs.Pipelines, sizeof(epochs.Pipelines));
    // A realtime probe also follows the world's epochs: every light, render content, shadow casters and
    // dynamic depth. BakeDue paces the recaptures to the interval while they move.
    if (m_Desc.UpdateMode == SceneReflectionProbeUpdateMode::Realtime)
    {
        HashBytes(h, &epochs.Lights, sizeof(epochs.Lights));
        HashBytes(h, &epochs.RenderContent, sizeof(epochs.RenderContent));
        HashBytes(h, &epochs.ShadowCasters, sizeof(epochs.ShadowCasters));
        HashBytes(h, &epochs.DynamicDepth, sizeof(epochs.DynamicDepth));
    }
    return h != 0 ? h : 1;
}

uint64_t SceneReflectionProbeEnvironmentSource::InputDigest() const
{
    return MixDigest(BaseDigest(), m_CaptureGeneration);
}

SceneProbeWorldEpochs SceneReflectionProbeEnvironmentSource::WorldEpochs() const
{
    // World-scoped, not range-scoped: a change anywhere in the probe's world
    // counts (SceneProbeWorldEpochs lists what moves them and what does not).
    return m_Services ? SceneProbeWorldEpochs::Read(*m_Services, m_Desc.WorldId) : SceneProbeWorldEpochs{};
}

void SceneReflectionProbeEnvironmentSource::TickBakeClock(float deltaTimeSeconds)
{
    m_SecondsSinceSceneBake += deltaTimeSeconds > 0.0f ? deltaTimeSeconds : kFallbackDeltaTimeSeconds;
}

float SceneReflectionProbeEnvironmentSource::RealtimeInterval() const
{
    return m_Desc.UpdateMode == SceneReflectionProbeUpdateMode::Realtime
               ? std::max(0.0f, m_Desc.RealtimeUpdateInterval)
               : -1.0f;
}

bool SceneReflectionProbeEnvironmentSource::BakeDue() const
{
    const uint64_t base = BaseDigest();
    // A world at rest is not recaptured: only a changed digest (scene edits, lights, materials,
    // probe settings) makes a bake due.
    if (base == 0 || base == m_LastBaseDigest)
        return false;
    // A capture taken while material pipelines compile misses the materials still building.
    if (m_Services && m_Services->GetDevice() && m_Services->Materials().Variants().HasAnyPipelineBuildsInFlight())
        return false;
    // Realtime: a changing world recaptures no faster than the interval. The first bake waits for nothing.
    if (m_LastBaseDigest != 0 && m_Desc.UpdateMode == SceneReflectionProbeUpdateMode::Realtime)
        return m_SecondsSinceSceneBake >= std::max(0.0f, m_Desc.RealtimeUpdateInterval);
    return true;
}

uint64_t SceneReflectionProbeEnvironmentSource::NextBakeDigest()
{
    const uint64_t base = BaseDigest();
    if (base == 0)
        return 0;

    if (BakeDue())
    {
        m_LastBaseDigest = base;
        m_SecondsSinceSceneBake = 0.0f;
        ++m_CaptureGeneration;
        if (m_CaptureGeneration == 0)
            m_CaptureGeneration = 1;
    }

    return MixDigest(base, m_CaptureGeneration);
}

EnvironmentLocalReflectionData SceneReflectionProbeEnvironmentSource::LocalReflectionData() const
{
    EnvironmentLocalReflectionData data{};
    const bool validBox = m_Desc.BoxProjection &&
                          m_Desc.BoxHalfExtents.x > 0.0001f &&
                          m_Desc.BoxHalfExtents.y > 0.0001f &&
                          m_Desc.BoxHalfExtents.z > 0.0001f;
    if (!validBox)
        return data;

    data.BoxProjection = true;
    data.ProbePosition = m_Desc.Position;
    data.BoxCenter = m_Desc.BoxCenter;
    data.BoxHalfExtentsWS = m_Desc.BoxHalfExtents;
    data.BoxAxisXWS = m_Desc.BoxAxisX;
    data.BoxAxisYWS = m_Desc.BoxAxisY;
    data.BoxAxisZWS = m_Desc.BoxAxisZ;
    return data;
}

bool SceneReflectionProbeEnvironmentSource::EnsurePipelines(IDevice& device,
                                                            const ImageBasedLightingFeature& feature)
{
    const uint32_t captureResolution = feature.GetEnvCaptureSize();
    const uint32_t prefilterMipCount = feature.GetPrefilterMipCount();
    if (m_PipelinesReady &&
        m_PipelineCaptureResolution == captureResolution &&
        m_PipelinePrefilterMipCount == prefilterMipCount)
        return true;

    std::vector<uint8_t> csDownsample = Utils::LoadShaderFile("Shaders/sky_env_mip_downsample.comp.spv");
    std::vector<uint8_t> csDiffuse = Utils::LoadShaderFile("Shaders/sky_diffuse_convolve.comp.spv");
    std::vector<uint8_t> csSpecular = Utils::LoadShaderFile("Shaders/sky_specular_prefilter.comp.spv");
    if (csDownsample.empty() || csDiffuse.empty() || csSpecular.empty())
    {
        static bool warned = false;
        if (!warned)
        {
            warned = true;
            Logger::Log::Warning("SceneReflectionProbeEnvironmentSource: missing bake shader SPIR-V; IBL will keep the current fallback");
        }
        return false;
    }

    const DescriptorSetLayoutId convolveLayout = device.InternDescriptorSetLayout(ImageBasedLightingFeature::ConvolveSet0());

    ComputePipelineDesc md{};
    md.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(csDownsample));
    md.DescriptorSetLayouts.push_back(convolveLayout);
    md.DebugName = "IBL_SceneProbeEnvMipDownsample";
    m_MipDownsamplePipelineId = device.InternComputePipeline(md);

    ComputePipelineDesc dd{};
    dd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(csDiffuse));
    dd.DescriptorSetLayouts.push_back(convolveLayout);
    dd.DebugName = "IBL_SceneProbeDiffuseConvolve";
    SpecializationConstants diffuseSpecConstants;
    diffuseSpecConstants.AddConstant<uint32_t>(0u, captureResolution);
    dd.Specialization = std::move(diffuseSpecConstants);
    m_DiffusePipelineId = device.InternComputePipeline(dd);

    ComputePipelineDesc sd{};
    sd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(csSpecular));
    sd.DescriptorSetLayouts.push_back(convolveLayout);
    sd.DebugName = "IBL_SceneProbeSpecularPrefilter";
    SpecializationConstants specConstants;
    specConstants.AddConstant<uint32_t>(0u, feature.GetPrefilterSize());
    specConstants.AddConstant<uint32_t>(1u, prefilterMipCount);
    sd.Specialization = std::move(specConstants);
    m_SpecularPipelineId = device.InternComputePipeline(sd);

    m_PipelinesReady = m_MipDownsamplePipelineId.IsValid() && m_DiffusePipelineId.IsValid() &&
                       m_SpecularPipelineId.IsValid();
    if (m_PipelinesReady)
    {
        m_PipelineCaptureResolution = captureResolution;
        m_PipelinePrefilterMipCount = prefilterMipCount;
    }
    return m_PipelinesReady;
}

CameraRanges SceneReflectionProbeEnvironmentSource::MakeFaceRanges() const
{
    using GameEngine::Mathematics::Vector3;

    float fallbackFar = CaptureDesc().InfluenceRadius;
    if (CaptureDesc().BoxProjection)
    {
        const Vector3 rel = CaptureDesc().Position - CaptureDesc().BoxCenter;
        const Vector3 local(Vector3::Dot(rel, CaptureDesc().BoxAxisX), Vector3::Dot(rel, CaptureDesc().BoxAxisY),
                            Vector3::Dot(rel, CaptureDesc().BoxAxisZ));
        const Vector3 reach(CaptureDesc().BoxHalfExtents.x + std::fabs(local.x), CaptureDesc().BoxHalfExtents.y + std::fabs(local.y),
                            CaptureDesc().BoxHalfExtents.z + std::fabs(local.z));
        fallbackFar = std::max(fallbackFar, std::sqrt(reach.LengthSquared()));
    }
    const float requestedFar = CaptureDesc().MaxDistance > 0.0f ? CaptureDesc().MaxDistance : fallbackFar;
    return {kCaptureNearPlane, std::max(requestedFar, 1.0f)};
}

bool SceneReflectionProbeEnvironmentSource::RecordMipDownsample(RenderGraph::RGContext& ctx,
                                                                ImageBasedLightingFeature& feature,
                                                                uint32_t dstMip) const
{
    auto* cl = ctx.Cmd;
    auto* dev = ctx.GetDevice();
    if (!cl || !dev || dstMip == 0)
        return false;

    TextureViewHandle store = feature.GetEnvCaptureStoreView(dstMip);
    // Single-mip source view: the sampled descriptor's claim must cover ONLY
    // the RG-declared Read(mip dstMip-1) — the whole-chain view would claim
    // ShaderReadOnly for the GENERAL-resident destination mip too (VUID-00344).
    TextureViewHandle source = feature.GetEnvCaptureMipSampleView(dstMip - 1);
    if (!store.IsValid() || !source.IsValid())
        return false;

    PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_MipDownsamplePipelineId);
    if (!pipe.IsValid())
        return false;
    cl->SetPipeline(pipe);

    DescriptorSetDesc dsd{};
    dsd.layout = ImageBasedLightingFeature::ConvolveSet0();
    dsd.transient = true;
    dsd.debugName = "IBL_SceneProbeEnvMipDownsample_DS0";
    DescriptorSetHandle ds = dev->CreateDescriptorSet(dsd);
    dev->UpdateCombinedImageSamplerBinding(ds, 0, source, feature.GetCubeSampler());
    dev->UpdateStorageImageBinding(ds, 1, store);
    cl->BindDescriptorSet(0, ds, pipe);

    const uint32_t size = feature.GetEnvCaptureSize() >> dstMip;
    const uint32_t g = ((size > 0 ? size : 1u) + kProbeConvolveGroup - 1) / kProbeConvolveGroup;
    cl->Dispatch(g, g, ImageBasedLightingFeature::kNumCaptureFaces);
    return true;
}

bool SceneReflectionProbeEnvironmentSource::RecordDiffuseConvolve(RenderGraph::RGContext& ctx,
                                                                  ImageBasedLightingFeature& feature) const
{
    auto* cl = ctx.Cmd;
    auto* dev = ctx.GetDevice();
    if (!cl || !dev)
        return false;

    PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_DiffusePipelineId);
    if (!pipe.IsValid())
        return false;
    cl->SetPipeline(pipe);

    DescriptorSetDesc dsd{};
    dsd.layout = ImageBasedLightingFeature::ConvolveSet0();
    dsd.transient = true;
    dsd.debugName = "IBL_SceneProbeDiffuseConvolve_DS0";
    DescriptorSetHandle ds = dev->CreateDescriptorSet(dsd);
    dev->UpdateCombinedImageSamplerBinding(ds, 0, feature.GetEnvCaptureCubeView(), feature.GetCubeSampler());
    dev->UpdateStorageImageBinding(ds, 1, feature.GetIrradianceStoreView());
    cl->BindDescriptorSet(0, ds, pipe);

    const uint32_t g = (ImageBasedLightingFeature::kIrradianceSize + kProbeConvolveGroup - 1) / kProbeConvolveGroup;
    cl->Dispatch(g, g, ImageBasedLightingFeature::kNumCaptureFaces);
    return true;
}

bool SceneReflectionProbeEnvironmentSource::RecordSpecularPrefilter(RenderGraph::RGContext& ctx,
                                                                    ImageBasedLightingFeature& feature,
                                                                    uint32_t mip) const
{
    auto* cl = ctx.Cmd;
    auto* dev = ctx.GetDevice();
    if (!cl || !dev)
        return false;

    PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_SpecularPipelineId);
    if (!pipe.IsValid())
        return false;
    cl->SetPipeline(pipe);

    {
        TextureViewHandle store = feature.GetPrefilterStoreView(mip);
        if (!store.IsValid())
            return false;

        DescriptorSetDesc dsd{};
        dsd.layout = ImageBasedLightingFeature::ConvolveSet0();
        dsd.transient = true;
        dsd.debugName = "IBL_SceneProbeSpecularPrefilter_DS0";
        DescriptorSetHandle ds = dev->CreateDescriptorSet(dsd);
        dev->UpdateCombinedImageSamplerBinding(ds, 0, feature.GetEnvCaptureCubeView(), feature.GetCubeSampler());
        dev->UpdateStorageImageBinding(ds, 1, store);
        cl->BindDescriptorSet(0, ds, pipe);

        const uint32_t size = feature.GetPrefilterSize() >> mip;
        const uint32_t g = (size + kProbeConvolveGroup - 1) / kProbeConvolveGroup;
        cl->Dispatch(g, g, ImageBasedLightingFeature::kNumCaptureFaces);
    }


    return true;
}

void SceneReflectionProbeEnvironmentSource::TickPending(float deltaTimeSeconds)
{
    TickBakeClock(deltaTimeSeconds);
    const float dt = std::max(0.0f, deltaTimeSeconds);
    m_AgeSeconds += dt;
    if (NeedsBake()) m_WaitSeconds += dt;
    else m_WaitSeconds = 0;
}

SceneReflectionProbeEnvironmentSource::Diagnostics SceneReflectionProbeEnvironmentSource::GetDiagnostics() const
{
    return {m_CaptureState == CaptureState::Idle ? "Idle" :
            m_CaptureState == CaptureState::Slicing ? "Capturing face" : "Filtering",
            m_CaptureState == CaptureState::Slicing ? m_SliceFace : m_FilterStep,
            m_CompletedBakes, m_AgeSeconds, m_WaitSeconds, m_CaptureRecordMs, m_FilterRecordMs,
            m_LastCaptureGpuSpanMs, m_LastFilterGpuSpanMs, m_GpuSpansShared};
}

void SceneReflectionProbeEnvironmentSource::ObserveGpuTiming(const char* passName, double gpuSpanMs, bool shared)
{
    const std::string name(passName);
    const std::string key = std::to_string(m_Desc.SourceKey);
    if (name.starts_with("RenderEntities[Probe." + key + "#"))
        m_LastCaptureGpuSpanMs = gpuSpanMs;
    else if (name.starts_with("ReflectionProbe." + key + "."))
        m_LastFilterGpuSpanMs = gpuSpanMs;
    else return;
    m_GpuSpansShared = shared;
}

double SceneReflectionProbeEnvironmentSource::SchedulingScore() const
{
    bool visible = false;
    if (m_Services)
        for (const auto& view : m_Services->Views().GetViews())
        {
            if (!view.activeRenderPipeline || view.worldId != m_Desc.WorldId) continue;
            const auto* camera = m_Services->Views().FindCameraData(view.cameraId);
            if (!camera) continue;
            // The planes and the point share the camera's render origin frame, as the draw culling does.
            Rendering::Vector4 planes[6];
            Rendering::ExtractFrustumPlanes(camera->viewProjRel, planes);
            const Rendering::Vector3 position = ViewRelativePoint(*camera, m_Desc.BoxCenter);
            if (Rendering::TestSphereFrustum(position, m_Desc.InfluenceRadius, planes)) { visible = true; break; }
        }
    const bool changed = BaseDigest() != m_LastBaseDigest;
    return m_WaitSeconds + (visible ? 0.5 : 0.0) + (changed ? 0.5 : 0.0) +
           std::min(m_Desc.Priority, 100u) * 0.005 + (m_CompletedBakes == 0 ? 1.0 : 0.0);
}

void SceneReflectionProbeEnvironmentSource::ResetDevice(IDevice* device)
{
    if (m_Staging) m_Staging->OnDeviceRebuilt(device);
    m_CaptureState = CaptureState::Idle;
    m_Capture.Disarm();
    m_LastBaseDigest = 0;
    m_PipelinesReady = false;
}

void SceneReflectionProbeEnvironmentSource::ScheduleBake(const EnvironmentBakeContext& input)
{
    if (!input.Frame || !input.Feature || !input.Device || !m_Services || !HasActiveContent()) return;
    if (!m_VariantSubscribed)
    {
        m_VariantPublishedSub = m_Services->Materials().Variants().VariantPublished.Subscribe(
            [this](const GUID& key) {
                if (m_Desc.SceneEditDigest == 0 || std::find(m_Desc.MaterialKeys.begin(), m_Desc.MaterialKeys.end(), key) != m_Desc.MaterialKeys.end())
                    ++m_MaterialReadyGeneration;
            });
        m_VariantSubscribed = true;
    }
    EnsureViews();
    if (!m_Staging) m_Staging = std::make_unique<ImageBasedLightingFeature>();
    if (!m_Staging->Initialize(input.Device)) return;
    // An idle probe declares no bake this frame, so a readback that arrives between bakes copies
    // the published cube as it rests, once.
    if (m_CaptureState == CaptureState::Idle)
        if (auto* irradianceReadback = m_Services->GetFeature<IrradianceReadbackFeature>())
            irradianceReadback->DeclareRestingCopy(*input.Device, *input.Frame, *input.Feature);
    if (m_CaptureState == CaptureState::Idle)
    {
        if (!BakeDue()) return;
        if (!m_Staging->EnsureCaptureResolution(m_Desc.CaptureResolution)) return;
        // Hold capture position, range, masks and background overrides for the
        // full six-face cycle. Edits arriving mid-cycle remain queued for the
        // next bake rather than mixing different camera origins in one cube.
        m_CaptureDesc = m_Desc;
        m_SliceDigest = NextBakeDigest();
        m_SliceFace = 0;
        m_FilterStep = 0;
        m_CaptureRecordMs = m_FilterRecordMs = 0;
        m_CaptureState = CaptureState::Slicing;
        ArmFaces(1u);
        return;
    }
    auto ctx = input;
    ctx.Feature = m_Staging.get();
    auto& feature = *ctx.Feature;
    auto& frame = *ctx.Frame;
    // Keep the published cube while a repeat Once capture catches up with its inputs.
    if (m_CaptureState == CaptureState::Filtering && m_CompletedBakes != 0 &&
        input.Feature->GetLastBakedDigest() != 0 &&
        m_CaptureDesc.UpdateMode == SceneReflectionProbeUpdateMode::Once &&
        m_Desc.UpdateMode == SceneReflectionProbeUpdateMode::Once)
    {
        if (BaseDigest() != m_LastBaseDigest)
        {
            // A discarded target can become current again before the next capture.
            m_LastBaseDigest = 0;
            m_CaptureState = CaptureState::Idle;
            return;
        }
        if (m_Services->Materials().Variants().HasAnyPipelineBuildsInFlight())
            return;
    }
    if (!EnsurePipelines(*ctx.Device, feature))
    {
        if (m_CaptureState == CaptureState::Slicing) ArmFaces(1u << m_SliceFace);
        return;
    }
    const uint32_t mipSteps = feature.GetEnvCaptureMipCount() - 1;
    const uint32_t totalFilterSteps = mipSteps + 1 + feature.GetPrefilterMipCount();
    if (m_CaptureState == CaptureState::Filtering && m_FilterStep == totalFilterSteps)
    {
        input.Feature->PublishCaptureFrom(feature);
        input.Feature->SetLastBakedDigest(m_SliceDigest);
        input.Feature->MarkBaked();
        // The published cube lights the scene while the probe is active, so the readback follows it.
        if (auto* irradianceReadback = m_Services->GetFeature<IrradianceReadbackFeature>())
        {
            const auto published = frame.ImportExternalTexture("IBL_Irradiance", input.Feature->GetIrradianceCube(),
                ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT, 1,
                ImageBasedLightingFeature::kNumCaptureFaces);
            irradianceReadback->DeclareCopy(*input.Device, frame, published, ImageBasedLightingFeature::kIrradianceSize,
                                            input.Feature->GetSkyBakeEyeUp(), m_SliceDigest);
        }
        m_PublishedPosition = m_CaptureDesc.Position;
        ++m_CompletedBakes;
        m_AgeSeconds = m_WaitSeconds = 0;
        m_CaptureState = CaptureState::Idle;
        return;
    }
    const auto envCube = frame.ImportExternalTexture("IBL_ProbeStaging", feature.GetEnvCaptureTex(),
        ResourceState::ShaderResource, TextureFormat::R16G16B16A16_FLOAT,
        feature.GetEnvCaptureMipCount(), ImageBasedLightingFeature::kNumCaptureFaces);
    if (m_CaptureState == CaptureState::Slicing)
    {
        const auto begin = std::chrono::steady_clock::now();
        CubeFaceOptions options{};
        // Unless the probe opts in, the face shades with a zero environment, so it never samples the cube it bakes.
        options.ExcludeEnvironment = !CaptureDesc().CaptureEnvironment;
        if (!m_Capture.DeclareFrame(frame, 1u << m_SliceFace) ||
            !m_Capture.DeclareFace(frame, envCube, feature.GetEnvCaptureSize(), m_SliceFace, options))
        {
            frame.MarkOutput(envCube, RenderGraph::RGImageLayout::ShaderReadOnly);
            ArmFaces(1u << m_SliceFace);
            return;
        }
        m_CaptureRecordMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        frame.MarkOutput(envCube, RenderGraph::RGImageLayout::ShaderReadOnly);
        if (++m_SliceFace < ImageBasedLightingFeature::kNumCaptureFaces) ArmFaces(1u << m_SliceFace);
        else { m_Capture.Disarm(); m_CaptureState = CaptureState::Filtering; }
        return;
    }
    const uint32_t step = m_FilterStep;
    const bool downsample = step < mipSteps;
    const bool diffuse = step == mipSteps;
    const uint32_t mip = downsample ? step + 1 : (diffuse ? 0 : step - mipSteps - 1);
    RenderGraph::RGTexture output = envCube;
    if (!downsample)
        output = frame.ImportExternalTexture(diffuse ? "IBL_ProbeStagingDiffuse" : "IBL_ProbeStagingSpecular",
            diffuse ? feature.GetIrradianceCube() : feature.GetPrefilterCube(), ResourceState::ShaderResource,
            TextureFormat::R16G16B16A16_FLOAT, diffuse ? 1 : feature.GetPrefilterMipCount(),
            ImageBasedLightingFeature::kNumCaptureFaces);
    const std::string name = "ReflectionProbe." + std::to_string(m_Desc.SourceKey) +
        (downsample ? ".Downsample." : diffuse ? ".Diffuse." : ".Specular.") + std::to_string(mip);
    frame.AddComputePass(name.c_str(), PassPhase::kWorldRender + 1,
        [=, this](RenderGraph::RGPassBuilder& p) {
            p.UsePipeline(downsample ? m_MipDownsamplePipelineId :
                          diffuse ? m_DiffusePipelineId : m_SpecularPipelineId);
            auto sourceRange = RenderGraph::RGRange::All();
            if (downsample) { sourceRange.BaseMip = mip - 1; sourceRange.MipCount = 1; }
            auto targetRange = RenderGraph::RGRange::All();
            targetRange.BaseMip = mip; targetRange.MipCount = 1;
            p.Read(envCube, RenderGraph::RGTextureRead::Sampled, sourceRange);
            p.Write(output, RenderGraph::RGTextureWrite::Storage, targetRange);
            p.PreventCulling();
        },
        [this, feature = &feature, downsample, diffuse, mip](RenderGraph::RGContext& c) {
            const auto begin = std::chrono::steady_clock::now();
            const bool recorded = downsample ? RecordMipDownsample(c, *feature, mip) :
                diffuse ? RecordDiffuseConvolve(c, *feature) : RecordSpecularPrefilter(c, *feature, mip);
            m_FilterRecordMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            if (recorded) ++m_FilterStep;
        });
    frame.MarkOutput(envCube, RenderGraph::RGImageLayout::ShaderReadOnly);
    if (!downsample) frame.MarkOutput(output, RenderGraph::RGImageLayout::ShaderReadOnly);
}

} // namespace Engine::Renderer
} // namespace GameEngine
