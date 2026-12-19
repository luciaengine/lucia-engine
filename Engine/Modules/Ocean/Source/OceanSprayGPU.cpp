#include "Ocean/OceanSprayGPU.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/FrameOrchestrator.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/VectorOps.h"
#include "Ocean/OceanAnchor.h"
#include "Ocean/OceanRenderFeature.h"
#include "Ocean/OceanFrameStamp.h"
#include "Ocean/OceanPreparedDispatch.h"
#include "Ocean/OceanShader/OceanShaderProgram.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "OceanShader/OceanShaderDirectory.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <memory>
namespace GameEngine::Ocean
{
using namespace Rendering;
namespace
{
struct alignas(16) SprayParamsGPU
{
    Mathematics::Matrix4x4 ViewProjection, View;
    Mathematics::Vector4 Camera, Right, Up, WindTime, Emission, Appearance, Controls, Light, Viewport;
    OceanCascadeLayoutGPU Layout{};
    Mathematics::Vector4 Interaction;
    uint32 ResourceFlags[4]{};
    // X and Z: the step in meters from the frame of the recorded particles to the frame of this simulation.
    Mathematics::Vector4 FrameShift;
    // xyz: unit vector toward the sun (world), w: raw wind speed (m/s).
    Mathematics::Vector4 SunDirection;
};
static_assert(sizeof(SprayParamsGPU) == 464);
constexpr uint64 kParticleBytes = 64;
// Image bindings 2..27 of the shape set, less the uniform blocks at 4 and 15.
constexpr uint32 kShapeTextureCount = 24;
constexpr float kDegreesToRadians = Mathematics::Pi / 180.0f;
// Wind speed (m/s) above SprayWindThreshold over which emission ramps to full.
constexpr float kWindRampMetersPerSecond = 5.0f;
// A droplet lives at most this multiple of SprayLifetime (ocean_spray_gpu_sim.comp).
constexpr float kMaxLifetimeScale = 1.4f;
// Lighting inputs and optional plume texture the simulation found bound (ocean_spray_gpu_common.glsl).
constexpr uint32 kSpraySunShadows = 1u;
constexpr uint32 kSprayIbl = 2u;
constexpr uint32 kSprayHasTexture = 4u;
struct ShapeTexture
{
    uint32 Binding;
    RenderGraph::RGTexture Texture;
};
// The shared samplers the shape functions read through (ocean_common.glsl, frame_samplers.glsl).
constexpr uint32 kShapeRepeatSamplerBinding = 31;
constexpr uint32 kFrameLinearClampSamplerBinding = 140;
constexpr uint32 kFrameShadowCompareSamplerBinding = 141;
constexpr uint32 kFramePointClampSamplerBinding = 142;
} // namespace

struct OceanSprayGPU::History
{
    float Time = 0, LastEmissionTime = 0;
    // The frame of the recorded particles.
    OceanAnchor Anchor{};
    std::string StateName, VisibleName, ArgsName;
    bool Active = false;
    BufferHandle State{};
    uint32 Capacity = 0;
    uint64 World = 0, ClaimedEpoch = ~uint64{0};
    RenderGraph::RGFrameStamp PlannedFrame, RecordedFrame;
    FramePlan* Plan = nullptr;
    std::chrono::steady_clock::time_point LastUsed{};
};

#if defined(_MSC_VER)
    #    pragma warning(push)
    #    pragma warning(disable: 4324) // the TypedUpload members carry a 16-byte alignment; the padding is the point
#endif
struct OceanSprayGPU::FramePlan
{
    std::shared_ptr<History> Lease;
    RenderGraph::RGFrameStamp Owner;
    uint64 World = 0;
    uint32 Capacity = 0, Width = 0, Height = 0;
    float Time = 0, LastEmissionTime = 0;
    // The frame the plan simulates and draws in.
    OceanAnchor Anchor{};
    bool Fresh = false, Simulated = false, Culled = false, Drawn = false;
    RenderGraph::RGBuffer State{}, Visible{}, Args{};
    RenderGraph::RGTexture Depth{}, ShadowArray{};
    Engine::Renderer::Pipeline::PipelineBufferBindingRG ShadowData{};
    // The view's ExposureHistory: the spray stores its radiance at the frame's pre-exposure P.
    Engine::Renderer::Pipeline::PipelineBufferBindingRG Exposure{};
    bool SunShadows = false;
    TextureHandle ShadowFallback{}, Irradiance{}, SprayTexture{};
    SamplerHandle ShadowSampler{}, CubeSampler{};
    BufferHandle Environment{}, StateBuffer{}, VisibleBuffer{}, ArgsBuffer{};
    RenderGraph::RGFrame::TypedUpload<SprayParamsGPU> Params;
    RenderGraph::RGFrame::TypedUpload<OceanParamsGPU> OceanParams;
    RenderGraph::RGFrame::TypedUpload<OceanSampledCascadeLayoutsGPU> CascadeLayouts;
    RenderGraph::RGFrame::TypedUpload<OceanCascadeLayoutGPU> CombineLayout;
    SprayParamsGPU Inputs{};
    std::array<ShapeTexture, kShapeTextureCount> ShapeTextures{};
    SamplerHandle RepeatSampler{}, LinearClampSampler{}, PointClampSampler{};
    OceanPreparedDispatch Simulation, Cull;
    DescriptorSetHandle ShapeSet{}, DrawSet{};
    PipelineHandle DrawPipeline{};
};
#if defined(_MSC_VER)
    #    pragma warning(pop)
#endif

OceanSprayGPU::OceanSprayGPU() = default;
OceanSprayGPU::~OceanSprayGPU()
{
    m_ViewReleased.Reset();
    if (m_Device && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}
void OceanSprayGPU::SetSettings(const Components::OceanSurface &surface, float windSpeed, float windDegrees)
{
    m_Surface = surface;
    m_WindSpeed = windSpeed;
    m_WindDegrees = windDegrees;
    if (!Enabled())
        m_History.Clear();
}
bool OceanSprayGPU::Initialize(IDevice *device)
{
    if (m_Draw.IsValid() && m_Simulate.IsValid() && m_Cull.IsValid())
        return true;
    // Programs that failed to load stay failed: logged once, no retry per frame.
    if (m_LoadFailed || !device)
        return false;
    m_LoadFailed = true;
    m_Device = device;
    const auto dir = OceanShaderDirectory("ocean_spray_gpu_sim.comp");
    m_SimLayout.debugName = "Ocean.Spray.Sim.Set0";
    m_SimLayout.bindings = {{0, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                            {1, DescriptorType::StorageBuffer, 1, kShaderStageCompute},
                            {4, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                            {5, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                            {6, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                            {7, DescriptorType::CombinedImageSampler, 1, kShaderStageCompute},
                            {8, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                            {kFrameLinearClampSamplerBinding, DescriptorType::Sampler, 1, kShaderStageCompute},
                            {kFrameShadowCompareSamplerBinding, DescriptorType::Sampler, 1, kShaderStageCompute},
                            {kFramePointClampSamplerBinding, DescriptorType::Sampler, 1, kShaderStageCompute}};
    // Share the surface's shape functions and resource contract. This includes
    // local spectra, shallow attenuation, wave masks and interactive waves.
    m_OceanLayout.debugName = "Ocean.Spray.Shape.Set2";
    m_OceanLayout.bindings = {{1, DescriptorType::StorageBuffer, 1, kShaderStageCompute},
                              {4, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                              {15, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                              {kShapeRepeatSamplerBinding, DescriptorType::Sampler, 1, kShaderStageCompute}};
    // Metal argument-buffer translation preserves even statically unused
    // declarations from ocean_common.glsl, so bind its complete resource layout.
    for (uint32 binding = 2; binding <= 27; ++binding)
        if (binding != 4 && binding != 15)
            m_OceanLayout.bindings.push_back(
                {binding, DescriptorType::Texture, 1, kShaderStageCompute});
    m_CullLayout.debugName = "Ocean.Spray.Cull.Set0";
    m_CullLayout.bindings = {{0, DescriptorType::UniformBuffer, 1, kShaderStageCompute},
                             {1, DescriptorType::StorageBuffer, 1, kShaderStageCompute},
                             {2, DescriptorType::StorageBuffer, 1, kShaderStageCompute},
                             {3, DescriptorType::StorageBuffer, 1, kShaderStageCompute}};
    m_DrawLayout.debugName = "Ocean.Spray.Draw.Set0";
    m_DrawLayout.bindings = {{0, DescriptorType::UniformBuffer, 1, kShaderStageVertex | kShaderStageFragment},
                             {1, DescriptorType::StorageBuffer, 1, kShaderStageVertex},
                             {2, DescriptorType::StorageBuffer, 1, kShaderStageVertex},
                             {3, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment},
                             {4, DescriptorType::StorageBuffer, 1, kShaderStageFragment},
                             {5, DescriptorType::CombinedImageSampler, 1, kShaderStageFragment}};
    auto compile = [&](const char *name, const std::vector<ShaderStageCompileSpec> &stages,
                       ShaderProgramCompileResult &result) {
        ShaderProgramCompileRequest req{};
        req.debugName = name;
        req.baseDirectory = dir;
        req.cacheRoot = ".Cache/Shaders";
        req.includeDirs = {dir.parent_path()};
        req.stages = stages;
        std::string error;
        if (!LoadOceanShaderProgram(req, device->PreferredShaderSource(), result, &error))
        {
            Logger::Log::Error("GPU ocean spray: {} failed to load, so spray stays off until restart: {}", name,
                               error);
            return false;
        }
        return true;
    };
    const std::vector<ShaderStageCompileSpec> simStages{{"cs", "ocean_spray_gpu_sim.comp", "main", {}}};
    const std::vector<ShaderStageCompileSpec> cullStages{{"cs", "ocean_spray_gpu_cull.comp", "main", {}}};
    const std::vector<ShaderStageCompileSpec> drawStages{{"vs", "ocean_spray_gpu.vert", "main", {}},
                                                         {"fs", "ocean_spray_gpu.frag", "main", {}}};
    ShaderProgramCompileResult sim{}, cull{}, draw{};
    if (!compile("ocean_spray_sim", simStages, sim) || !compile("ocean_spray_cull", cullStages, cull) ||
        !compile("ocean_spray_draw", drawStages, draw))
        return false;
    Rendering::ApplyMetaImageShapeToLayout(sim.meta, m_SimLayout);
    Rendering::ApplyMetaImageShapeToLayout(sim.meta, m_OceanLayout, 2);
    Rendering::ApplyMetaImageShapeToLayout(draw.meta, m_DrawLayout);
    const auto makeCompute = [&](ShaderProgramCompileResult &result, const DescriptorSetLayoutDesc &layout,
                                 const char *name) {
        ComputePipelineDesc desc{};
        desc.DebugName = name;
        desc.ComputeShader =
            std::make_shared<const std::vector<uint8_t>>(std::move(result.stageBytes.at("cs")));
        desc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
        if (std::string_view(name) == "Ocean.Spray.Sim")
        {
            DescriptorSetLayoutDesc empty{};
            empty.debugName = "Ocean.Spray.Unused.Set1";
            desc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(empty));
            desc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(m_OceanLayout));
        }
        return device->InternComputePipeline(desc);
    };
    m_Simulate = makeCompute(sim, m_SimLayout, "Ocean.Spray.Sim");
    m_Cull = makeCompute(cull, m_CullLayout, "Ocean.Spray.Cull");
    auto desc = RenderGraph::MakeFullscreenPipelineDesc("Ocean.Spray.Draw");
    desc.vertexShader = std::move(draw.stageBytes.at("vs"));
    desc.pixelShader = std::move(draw.stageBytes.at("fs"));
    desc.descriptorSetLayouts.push_back(m_DrawLayout);
    ColorBlendAttachmentState blend{};
    blend.blendEnable = true;
    blend.srcColorBlendFactor = BlendFactor::One;
    blend.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
    blend.srcAlphaBlendFactor = BlendFactor::One;
    blend.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    desc.colorBlendState.attachments = {blend};
    m_Draw = PipelineDescTranslator::InternGraphics(*device, desc);
    if (!m_Sampler.IsValid())
        m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("Ocean.Spray.Sampler"));
    m_LoadFailed = !m_Draw.IsValid() || !m_Simulate.IsValid() || !m_Cull.IsValid() || !m_Sampler.IsValid();
    return !m_LoadFailed;
}

void OceanSprayGPU::RequestPipelinesAhead(IDevice &device, const PipelineFormatKey *drawFormats)
{
    if (!Enabled() || !Initialize(&device))
        return;
    if (m_Simulate.IsValid())
        device.RequestComputePipeline(m_Simulate);
    if (m_Cull.IsValid())
        device.RequestComputePipeline(m_Cull);
    if (drawFormats && drawFormats->ColorCount > 0u && m_Draw.IsValid())
    {
        PipelineFormatKey key{};
        key.ColorFormats[0] = drawFormats->ColorFormats[0];
        key.ColorCount = 1u;
        key.RasterizationSamples = 1u;
        device.RequestGraphicsPipeline(m_Draw, key);
    }
}
OceanSprayGPU::History &OceanSprayGPU::HistoryForView(Engine::Renderer::ViewRegistry &views, ViewId view)
{
    if (!m_ViewReleased)
        m_ViewReleased = views.RegisterViewReleased([this](ViewId released) { ReleaseView(released); });
    auto &slot = m_History.GetOrInsert(view);
    if (!slot)
        slot = std::make_shared<History>();
    return *slot;
}
void OceanSprayGPU::ReleaseView(ViewId view)
{
    m_History.Erase(view);
}
bool OceanSprayGPU::DeclareForView(Engine::Renderer::Pipeline::ViewDeclare &d, OceanRenderFeature &ocean)
{
    auto *device = d.Services.GetDevice();
    if (!device || !Enabled() || !d.View.ActiveRenderLayerMask().Intersects(m_Surface.SprayRenderLayers))
        return false;
    // The slot selects per-slot ocean resources. The graph index is the birth
    // seed; simulation ownership below uses both the graph stream and world epoch.
    const uint32 slot = device->GetFrameIndex();
    const uint64 frame = d.Frame.FrameIndex();
    if (!ocean.IsFoamReady() || !Initialize(device))
        return false;
    const auto *camera = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!camera)
        return false;
    auto target = d.ResolveTexture(Engine::Renderer::Pipeline::Names::Res::SceneColor);
    auto depth = d.ResolveTexture(Engine::Renderer::Pipeline::Names::View::DepthResolved);
    if (!depth.IsValid())
        depth = d.ViewDepthResolved.IsValid() ? d.ViewDepthResolved : d.ViewDepth;
    if (!target.IsValid() || !depth.IsValid() || d.Frame.Graph().ResourceDesc(depth.Id).SampleCount > 1)
        return false;
    const uint32 capacity = std::clamp(m_Surface.SprayMaxParticles, 256u, 262144u);
    auto &h = HistoryForView(d.Services.Views(), d.View.id);
    std::shared_ptr<History> history = *m_History.Find(d.View.id);
    if (h.PlannedFrame.IsFor(d.Frame))
        return true;
    const uint64 epoch = d.Services.Spine().WorldFrameEpoch();
    if (h.ClaimedEpoch == epoch)
        return false;
    const auto params = ocean.GetParamsForView(d.View.id);
    const float ramp =
        Math::Clamp01((m_WindSpeed - m_Surface.SprayWindThreshold) / kWindRampMetersPerSecond);
    const float spawnRadius = std::max(m_Surface.SpraySpawnRadius, 1.0f);
    const float spawnArea = Mathematics::Pi * spawnRadius * spawnRadius;
    const float crestRate = std::max(m_Surface.SpraySpawnRate, 0.0f) * spawnArea * ramp;
    const float contactRate = m_Surface.SprayGeometryIntersections
                                  ? std::max(m_Surface.SprayIntersectionSpawnRate, 0.0f) * spawnArea * ramp
                                  : 0.0f;
    const float lifetime = std::max(m_Surface.SprayLifetime, 0.05f);
    const bool emitting = crestRate + contactRate > 0.0f;
    if (!emitting && (!h.Active || params.Time - h.LastEmissionTime > kMaxLifetimeScale * lifetime))
    {
        h.Active = false;
        return false;
    }
    if (h.StateName.empty())
    {
        const std::string prefix = "Ocean.Spray.View" + std::to_string(d.View.id);
        h.StateName = prefix + ".State";
        h.VisibleName = prefix + ".Visible";
        h.ArgsName = prefix + ".Args";
    }
    BufferDesc stateDesc{};
    stateDesc.size = capacity * kParticleBytes;
    stateDesc.usage = static_cast<uint32>(BufferUsage::Storage | BufferUsage::TransferDst);
    stateDesc.persistent = true;
    stateDesc.debugName = "Ocean.Spray.Particles";
    bool fresh = false;
    const auto state = d.Frame.ImportPersistentBuffer(h.StateName.c_str(), stateDesc, &fresh);
    if (fresh)
        d.Frame.AddBufferZeroInit(state, "OceanSprayInitialize");
    BufferDesc idsDesc = stateDesc;
    idsDesc.size = capacity * sizeof(uint32);
    idsDesc.debugName = "Ocean.Spray.Visible";
    const auto visible = d.Frame.ImportPersistentBuffer(h.VisibleName.c_str(), idsDesc);
    BufferDesc argsDesc = idsDesc;
    argsDesc.size = 16;
    argsDesc.usage |= static_cast<uint32>(BufferUsage::Indirect);
    argsDesc.debugName = "Ocean.Spray.Args";
    const auto args = d.Frame.ImportPersistentBuffer(h.ArgsName.c_str(), argsDesc);
    d.Frame.AddBufferZeroInit(args, "OceanSprayResetDraw");
    const auto upload = d.Frame.AllocUpload<SprayParamsGPU>();
    if (!upload.Valid())
        return false;
    // The spray simulates and draws in the frame of its view's sector, as the surface does: X and Z
    // relative to the sector origin, world Y. Every position, layout and matrix below is in this frame.
    const OceanAnchor sprayFrame = OceanCameraSector(*camera);
    const OceanSnapEye eye = OceanEyeInAnchor(*camera, sprayFrame);
    SprayParamsGPU u{};
    u.ViewProjection = OceanAnchorViewProjection(*camera, sprayFrame);
    u.View = OceanAnchorView(*camera, sprayFrame);
    u.Camera = camera->cameraPos;
    u.Camera[0] = eye.X;
    u.Camera[2] = eye.Z;
    u.Right[0] = camera->view[0][0];
    u.Right[1] = camera->view[1][0];
    u.Right[2] = camera->view[2][0];
    u.Up[0] = camera->view[0][1];
    u.Up[1] = camera->view[1][1];
    u.Up[2] = camera->view[2][1];
    const float rad = m_WindDegrees * kDegreesToRadians;
    u.WindTime[0] = std::cos(rad) * m_WindSpeed * m_Surface.SprayWindVelocityScale;
    u.WindTime[2] = std::sin(rad) * m_WindSpeed * m_Surface.SprayWindVelocityScale;
    u.Emission[0] = crestRate + contactRate;
    u.Interaction[2] = crestRate / std::max(crestRate + contactRate, 0.001f);
    u.Emission[1] = spawnRadius;
    u.Emission[2] = lifetime;
    u.Emission[3] = std::max(m_Surface.SprayUpVelocity, 0.0f);
    u.Appearance[0] = std::max(m_Surface.SprayStartSize, 0.005f);
    u.Appearance[1] = std::max(m_Surface.SprayEndSize, u.Appearance[0]);
    u.Appearance[2] = Math::Clamp01(m_Surface.SprayOpacity);
    u.Appearance[3] = params.SeaLevel;
    u.Controls[0] = static_cast<float>(capacity);
    u.Controls[3] = Math::Clamp01(m_Surface.SprayEmissionThreshold);
    u.Light[0] = params.SunColor.r / Mathematics::Pi;
    u.Light[1] = params.SunColor.g / Mathematics::Pi;
    u.Light[2] = params.SunColor.b / Mathematics::Pi;
    u.SunDirection = Mathematics::Vector4(params.SunDirection[0], params.SunDirection[1],
                                          params.SunDirection[2], m_WindSpeed);
    u.Viewport[0] = static_cast<float>(d.RenderWidth);
    u.Viewport[1] = static_cast<float>(d.RenderHeight);
    u.Viewport[2] = std::abs(camera->proj[3][2]);
    u.Viewport[3] = camera->proj[2][2];
    u.Layout = ocean.GetFoamSim().FoamLayoutInAnchor(d.Frame, sprayFrame);
    u.Interaction[0] = m_Surface.SprayGeometryIntersections ? 1.0f : 0.0f;
    u.Interaction[1] = std::max(m_Surface.SprayIntersectionBand, 0.05f);
    // Droplets receive the light the water surface does: the sun through the
    // engine cascaded shadow map and the environment irradiance. Missing inputs
    // bind the engine fallbacks and clear their flag.
    const auto shadowData = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ShadowData);
    const auto shadowArray = d.Services.GetShadowMapArrayRG(d.Frame, d.View.id);
    const bool sunShadows = shadowData.IsValid() && shadowArray.IsValid();
    auto &ibl = d.Services.EnsureFeature<Engine::Renderer::ImageBasedLightingFeature>();
    if (!ibl.IsInitialized())
        ibl.Initialize(device);
    const BufferHandle envBuffer = ibl.IsInitialized() ? ibl.UploadEnvData(device) : BufferHandle{};
    const TextureHandle irradiance = ibl.IsInitialized() ? ibl.GetIrradianceCube() : TextureHandle{};
    const SamplerHandle cubeSampler = ibl.IsInitialized() ? ibl.GetCubeSampler() : SamplerHandle{};
    const bool hasSprayTexture = ocean.HasUserSprayTexture();
    const TextureHandle sprayTex =
        hasSprayTexture ? ocean.GetUserSprayTexture() : d.Services.Textures().GetDefaultWhiteTexture();
    if (!envBuffer.IsValid() || !irradiance.IsValid() || !cubeSampler.IsValid() || !sprayTex.IsValid())
        return false;
    u.ResourceFlags[3] =
        (sunShadows ? kSpraySunShadows : 0u) | kSprayIbl | (hasSprayTexture ? kSprayHasTexture : 0u);
    u.ResourceFlags[0] =
        (ocean.IsClipReady() && ocean.IsClipEnabled() && ocean.GetClip().HasSources()) ? 1u : 0u;
    u.ResourceFlags[1] =
        (ocean.IsFlowReady() && ocean.IsFlowEnabled() && ocean.GetFlow().HasSources()) ? 1u : 0u;
    u.ResourceFlags[2] = static_cast<uint32>(frame);
    *upload.Ptr = u;
    const bool seabedReady = ocean.IsSeabedDepthReady() && ocean.GetSeabedDepth().HasSeabeds();
    const bool flowReady = ocean.IsFlowReady() && ocean.IsFlowEnabled() && ocean.GetFlow().HasSources();
    const bool dynReady =
        ocean.IsDynWavesReady() && ocean.IsDynWavesEnabled() && !ocean.GetDynWaves().IsQuiescent();
    const bool maskReady = ocean.IsWaveMaskReady() && ocean.GetWaveMask().HasSources();
    const bool clipReady = ocean.IsClipReady() && ocean.IsClipEnabled() && ocean.GetClip().HasSources();
    const auto oceanParams = d.Frame.AllocUpload<OceanParamsGPU>();
    const auto cascadeLayouts = d.Frame.AllocUpload<OceanSampledCascadeLayoutsGPU>();
    const auto combineLayout = d.Frame.AllocUpload<OceanCascadeLayoutGPU>();
    if (!oceanParams.Valid() || !cascadeLayouts.Valid() || !combineLayout.Valid())
        return false;
    ocean.FillViewParams(*oceanParams.Ptr, *camera, sprayFrame, d.View.id, slot, false, seabedReady, false,
                         flowReady, dynReady, maskReady, clipReady, false, false, false, false);
    OceanRenderFeature::SampledCascadeAvailability available{};
    available[OceanSampledCascade::Foam] = true;
    available[OceanSampledCascade::SeabedDepth] = seabedReady;
    available[OceanSampledCascade::Flow] = flowReady;
    available[OceanSampledCascade::DynWaves] = dynReady;
    available[OceanSampledCascade::WaveMask] = maskReady;
    available[OceanSampledCascade::Clip] = clipReady;
    *cascadeLayouts.Ptr = ocean.SampledCascadeLayouts(d.Frame, available, sprayFrame);
    *combineLayout.Ptr = ocean.GetCombineSim().LayoutInAnchor(sprayFrame);
    const auto foam = ocean.GetFoamSim().ImportWriteRG(d.Frame);
    std::array<ShapeTexture, kShapeTextureCount> shapeTextures{};
    uint32 shapeTextureCount = 0;
    const auto add = [&](uint32 binding, RenderGraph::RGTexture texture) {
        shapeTextures[shapeTextureCount++] = {binding, texture.IsValid() ? texture : foam};
    };
    add(2, ocean.IsFFTReady() ? ocean.GetFFT().ImportDisplacementRG(d.Frame) : foam);
    add(3, foam);
    for (uint32 binding : {5u, 7u, 12u, 13u, 27u})
        add(binding, depth); // inactive texture2D declarations
    add(11, foam);           // inactive albedo array

    add(6, seabedReady ? ocean.GetSeabedDepth().ImportRG(d.Frame) : foam);
    add(8, flowReady ? ocean.GetFlow().ImportRG(d.Frame) : foam);
    add(9, dynReady ? ocean.GetDynWaves().ImportWriteRG(d.Frame) : foam);
    add(10, clipReady ? ocean.GetClip().ImportRG(d.Frame) : foam);
    add(14, ocean.IsCombineReadyForFrame(slot) ? ocean.GetCombineSim().ImportRG(d.Frame) : foam);
    add(16, maskReady ? ocean.GetWaveMask().ImportMaskRG(d.Frame) : foam);
    const uint32 localMask = ocean.GetLocalFFTReadyMaskForFrame(slot);
    for (uint32 i = 0; i < kMaxOceanLocalFFTStreams; ++i)
        add(17u + i, (localMask & (1u << i)) ? ocean.GetLocalFFT(i).ImportDisplacementRG(d.Frame) : foam);
    for (uint32 page = 0; page < 2; ++page)
        add(25u + page, maskReady && localMask ? ocean.GetWaveMask().ImportLocalFFTMaskRG(d.Frame, page) : foam);
    assert(shapeTextureCount == kShapeTextureCount && "every shape-set image binding must be filled");
    const Engine::Renderer::Pipeline::PipelineBufferBindingRG exposure =
        Engine::Renderer::Pipeline::ResolveViewExposureHistory(d);
    if (!exposure.IsValid())
        return false;
    auto* plan = d.Frame.AllocatePassData<FramePlan>();
    plan->Lease = history;
    plan->Owner.Stamp(d.Frame);
    plan->World = d.View.worldId;
    plan->Capacity = capacity;
    plan->Width = d.RenderWidth;
    plan->Height = d.RenderHeight;
    plan->Time = params.Time;
    plan->LastEmissionTime = emitting ? params.Time : h.LastEmissionTime;
    plan->Anchor = sprayFrame;
    plan->Fresh = fresh;
    plan->State = state;
    plan->Visible = visible;
    plan->Args = args;
    plan->Depth = depth;
    plan->ShadowArray = shadowArray;
    plan->ShadowData = shadowData;
    plan->Exposure = exposure;
    plan->SunShadows = sunShadows;
    plan->ShadowFallback = d.Services.GetCascadeShadowFallbackTexture();
    plan->ShadowSampler = d.Services.GetCascadeShadowSampler();
    plan->Irradiance = irradiance;
    plan->CubeSampler = cubeSampler;
    plan->SprayTexture = sprayTex;
    plan->Environment = envBuffer;
    plan->Params = upload;
    plan->Inputs = u;
    plan->OceanParams = oceanParams;
    plan->CascadeLayouts = cascadeLayouts;
    plan->CombineLayout = combineLayout;
    plan->ShapeTextures = shapeTextures;
    plan->RepeatSampler = ocean.GetRepeatSampler();
    plan->LinearClampSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    plan->PointClampSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const auto view = d.View.id;
    d.Frame.AddPass(
        "OceanSpraySimulate", PassPhase::kPostProcess,
        [this, plan, view](RenderGraph::RGPassBuilder& p) {
            p.UsePipeline(m_Simulate);
            p.Read(plan->State, RenderGraph::RGBufferRead::Storage);
            p.Write(plan->State, RenderGraph::RGBufferWrite::Storage);
            p.Read(plan->Depth, RenderGraph::RGTextureRead::SampledCompute);
            for (const auto& source : plan->ShapeTextures)
                p.Read(source.Texture, RenderGraph::RGTextureRead::SampledCompute);
            if (plan->SunShadows)
            {
                p.Read(plan->ShadowArray, RenderGraph::RGTextureRead::SampledCompute);
                if (plan->ShadowData.Graph.IsValid())
                    p.Read(plan->ShadowData.Graph, RenderGraph::RGBufferRead::Uniform);
            }
            p.Prepare([this, plan, view](RenderGraph::RGPrepareContext& ctx) {
                return PrepareSimulation(view, *plan, ctx);
            });
        },
        [this, plan, view](RenderGraph::RGContext& ctx) { RecordSimulation(view, *plan, ctx); });
    d.Frame.AddPass(
        "OceanSprayCull", PassPhase::kPostProcess,
        [this, plan, view](RenderGraph::RGPassBuilder& p) {
            p.UsePipeline(m_Cull);
            p.Read(plan->State, RenderGraph::RGBufferRead::Storage);
            p.Read(plan->Args, RenderGraph::RGBufferRead::Storage);
            p.Write(plan->Args, RenderGraph::RGBufferWrite::Storage);
            p.Write(plan->Visible, RenderGraph::RGBufferWrite::Storage);
            p.Prepare([this, plan, view](RenderGraph::RGPrepareContext& ctx) {
                return PrepareCull(view, *plan, ctx);
            });
        },
        [this, plan, view](RenderGraph::RGContext& ctx) { RecordCull(view, *plan, ctx); });
    d.Frame.AddPass(
        "OceanSprayDraw", PassPhase::kPostProcess,
        [this, plan, view, target](RenderGraph::RGPassBuilder& p) {
            p.UsePipeline(m_Draw);
            p.AttachColor(0, target);
            p.Read(plan->Depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(plan->Exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Read(plan->State, RenderGraph::RGBufferRead::Storage);
            p.Read(plan->Visible, RenderGraph::RGBufferRead::Storage);
            p.Read(plan->Args, RenderGraph::RGBufferRead::Indirect);
            p.Prepare([this, plan, view](RenderGraph::RGPrepareContext& ctx) {
                return PrepareDraw(view, *plan, ctx);
            });
        },
        [this, plan, view](RenderGraph::RGContext& ctx) { RecordDraw(view, *plan, ctx); });
    d.Frame.MarkOutput(state);
    h.PlannedFrame = plan->Owner;
    h.Plan = plan;
    h.ClaimedEpoch = epoch;
    return true;
}

bool OceanSprayGPU::IsCurrentPlan(ViewId view, const FramePlan& plan) const
{
    const auto* history = m_History.Find(view);
    return history && *history && *history == plan.Lease && plan.Lease->Plan == &plan &&
        plan.Owner.Frame && plan.Owner.IsFor(*plan.Owner.Frame) &&
        plan.Lease->PlannedFrame.Frame == plan.Owner.Frame &&
        plan.Lease->PlannedFrame.FrameIndex == plan.Owner.FrameIndex;
}

bool OceanSprayGPU::PrepareSimulation(ViewId view, FramePlan& plan, RenderGraph::RGPrepareContext& ctx) const
{
    plan.Simulation = {};
    plan.ShapeSet = {};
    if (!IsCurrentPlan(view, plan) || plan.Simulated)
        return false;
    auto* device = ctx.GetDevice();
    if (!device || !plan.Params.Valid())
        return false;
    const auto pipeline = ctx.PreparePipeline(m_Simulate);
    const auto state = ctx.GetBuffer(plan.State);
    const auto depth = ctx.GetTexture(plan.Depth);
    if (!pipeline || !state.IsValid() || !depth.IsValid())
        return false;
    const auto& h = *plan.Lease;
    const float elapsed = plan.Time - h.Time;
    const bool reset = !h.Active || plan.Fresh || h.State != state || h.Capacity != plan.Capacity ||
        h.World != plan.World || elapsed < 0 || elapsed > 0.5f;
    auto params = plan.Inputs;
    params.WindTime[3] = reset ? 1.0f / 60.0f : std::clamp(elapsed, 0.0f, 1.0f / 15.0f);
    params.Controls[2] = reset ? 1.0f : 0.0f;
    // The step is a whole number of sectors: OceanPointInAnchor makes it in double and rounds it once.
    const Mathematics::Vector3 anchorOrigin(0, 0, 0);
    const Mathematics::Vector3 shift = reset ? anchorOrigin : OceanPointInAnchor(anchorOrigin, h.Anchor, plan.Anchor);
    params.FrameShift = Mathematics::Vector4(shift.x, 0.0f, shift.z, 0.0f);
    *plan.Params.Ptr = params;
    // Lazy environment setup can submit between allocation and Prepare. Re-arm
    // the mapped range after this final write, including on same-plan retries.
    device->FlushMappedRange(plan.Params.Buffer, plan.Params.Offset, sizeof(SprayParamsGPU));
    DescriptorSetDesc desc{};
    desc.layout = m_SimLayout;
    desc.transient = true;
    desc.debugName = "Ocean.Spray.Sim.DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return false;
    device->UpdateBufferBinding(set, 0, plan.Params.Buffer, plan.Params.Offset, sizeof(SprayParamsGPU));
    device->UpdateStorageBufferBinding(set, 1, state, 0, plan.Capacity * kParticleBytes);
    device->UpdateCombinedImageSamplerBinding(set, 4, depth, m_Sampler);
    if (plan.SunShadows)
    {
        const auto& data = plan.ShadowData;
        const auto buffer = data.Graph.IsValid() ? ctx.GetBuffer(data.Graph) : data.Buffer;
        const auto array = ctx.GetTexture(plan.ShadowArray);
        if (!buffer.IsValid() || !array.IsValid())
            return false;
        device->UpdateBufferBinding(set, 5, buffer, data.Offset, data.Size);
        device->UpdateCombinedImageSamplerBinding(set, 6, array, plan.ShadowSampler);
    }
    else
    {
        device->UpdateBufferBinding(set, 5, plan.Params.Buffer, plan.Params.Offset, sizeof(SprayParamsGPU));
        device->UpdateCombinedImageSamplerBinding(set, 6, plan.ShadowFallback, plan.ShadowSampler);
    }
    device->UpdateCombinedImageSamplerBinding(set, 7, plan.Irradiance, plan.CubeSampler);
    device->UpdateBufferBinding(set, 8, plan.Environment, 0, Engine::Renderer::ImageBasedLightingFeature::kEnvDataBytes);
    if (!plan.RepeatSampler.IsValid() || !plan.LinearClampSampler.IsValid() || !plan.PointClampSampler.IsValid())
        return false;
    device->UpdateSamplerBinding(set, kFrameLinearClampSamplerBinding, plan.LinearClampSampler);
    device->UpdateSamplerBinding(set, kFrameShadowCompareSamplerBinding, plan.ShadowSampler);
    device->UpdateSamplerBinding(set, kFramePointClampSamplerBinding, plan.PointClampSampler);
    desc.layout = m_OceanLayout;
    desc.debugName = "Ocean.Spray.Shape.DS";
    const auto shapeSet = device->CreateDescriptorSet(desc);
    if (!shapeSet.IsValid())
        return false;
    device->UpdateStorageBufferBinding(shapeSet, 1, plan.OceanParams.Buffer, plan.OceanParams.Offset,
                                      sizeof(OceanParamsGPU));
    device->UpdateBufferBinding(shapeSet, 4, plan.CascadeLayouts.Buffer, plan.CascadeLayouts.Offset,
                               sizeof(OceanSampledCascadeLayoutsGPU));
    device->UpdateBufferBinding(shapeSet, 15, plan.CombineLayout.Buffer, plan.CombineLayout.Offset,
                               sizeof(OceanCascadeLayoutGPU));
    for (const auto& source : plan.ShapeTextures)
    {
        const auto texture = ctx.GetTexture(source.Texture);
        if (!texture.IsValid())
            return false;
        device->UpdateImageBinding(shapeSet, source.Binding, texture);
    }
    device->UpdateSamplerBinding(shapeSet, kShapeRepeatSamplerBinding, plan.RepeatSampler);
    plan.StateBuffer = state;
    plan.ShapeSet = shapeSet;
    plan.Simulation = {pipeline, set, (plan.Capacity + 63u) / 64u, 1, 1};
    return true;
}

bool OceanSprayGPU::PrepareCull(ViewId view, FramePlan& plan, RenderGraph::RGPrepareContext& ctx) const
{
    plan.Cull = {};
    if (!IsCurrentPlan(view, plan) || plan.Simulated)
        return false;
    auto* device = ctx.GetDevice();
    if (!device)
        return false;
    const auto pipeline = ctx.PreparePipeline(m_Cull);
    const auto state = ctx.GetBuffer(plan.State), visible = ctx.GetBuffer(plan.Visible), args = ctx.GetBuffer(plan.Args);
    if (!pipeline || !state.IsValid() || !visible.IsValid() || !args.IsValid() || state != plan.StateBuffer)
        return false;
    DescriptorSetDesc desc{};
    desc.layout = m_CullLayout;
    desc.transient = true;
    desc.debugName = "Ocean.Spray.Cull.DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return false;
    device->UpdateBufferBinding(set, 0, plan.Params.Buffer, plan.Params.Offset, sizeof(SprayParamsGPU));
    device->UpdateStorageBufferBinding(set, 1, state, 0, plan.Capacity * kParticleBytes);
    device->UpdateStorageBufferBinding(set, 2, visible, 0, plan.Capacity * sizeof(uint32));
    device->UpdateStorageBufferBinding(set, 3, args, 0, 16);
    plan.VisibleBuffer = visible;
    plan.ArgsBuffer = args;
    plan.Cull = {pipeline, set, (plan.Capacity + 63u) / 64u, 1, 1};
    return true;
}

bool OceanSprayGPU::PrepareDraw(ViewId view, FramePlan& plan, RenderGraph::RGPrepareContext& ctx) const
{
    plan.DrawPipeline = {};
    plan.DrawSet = {};
    if (!IsCurrentPlan(view, plan) || plan.Simulated)
        return false;
    auto* device = ctx.GetDevice();
    if (!device)
        return false;
    const auto pipeline = ctx.PreparePipeline(m_Draw);
    const auto state = ctx.GetBuffer(plan.State), visible = ctx.GetBuffer(plan.Visible), args = ctx.GetBuffer(plan.Args);
    const auto depth = ctx.GetTexture(plan.Depth);
    if (!pipeline || !depth.IsValid() || !plan.SprayTexture.IsValid() || !plan.Exposure.IsValid() ||
        state != plan.StateBuffer || visible != plan.VisibleBuffer || args != plan.ArgsBuffer || !plan.Cull.IsValid())
        return false;
    DescriptorSetDesc desc{};
    desc.layout = m_DrawLayout;
    desc.transient = true;
    desc.debugName = "Ocean.Spray.Draw.DS";
    const auto set = device->CreateDescriptorSet(desc);
    if (!set.IsValid())
        return false;
    device->UpdateBufferBinding(set, 0, plan.Params.Buffer, plan.Params.Offset, sizeof(SprayParamsGPU));
    device->UpdateStorageBufferBinding(set, 1, state, 0, plan.Capacity * kParticleBytes);
    device->UpdateStorageBufferBinding(set, 2, visible, 0, plan.Capacity * sizeof(uint32));
    device->UpdateCombinedImageSamplerBinding(set, 3, depth, m_Sampler);
    device->UpdateStorageBufferBinding(set, 4, plan.Exposure.Buffer, plan.Exposure.Offset, plan.Exposure.Size);
    device->UpdateCombinedImageSamplerBinding(set, 5, plan.SprayTexture, m_Sampler);
    plan.DrawPipeline = pipeline;
    plan.DrawSet = set;
    return true;
}

void OceanSprayGPU::RecordSimulation(ViewId view, FramePlan& plan, RenderGraph::RGContext& ctx)
{
    if (!IsCurrentPlan(view, plan) || plan.Simulated || !ctx.Cmd || !plan.Simulation.IsValid() ||
        !plan.ShapeSet.IsValid())
        return;
    ctx.Cmd->SetPipeline(plan.Simulation.Pipeline);
    ctx.Cmd->BindDescriptorSet(0, plan.Simulation.Set, plan.Simulation.Pipeline);
    ctx.Cmd->BindDescriptorSet(2, plan.ShapeSet, plan.Simulation.Pipeline);
    ctx.Cmd->Dispatch(plan.Simulation.GroupsX, 1, 1);
    plan.Simulated = true;
    auto& h = *plan.Lease;
    h.Time = plan.Time;
    h.LastEmissionTime = plan.LastEmissionTime;
    h.Active = true;
    h.State = plan.StateBuffer;
    h.Capacity = plan.Capacity;
    h.World = plan.World;
    h.RecordedFrame = plan.Owner;
    h.Anchor = plan.Anchor;
}

void OceanSprayGPU::RecordCull(ViewId view, FramePlan& plan, RenderGraph::RGContext& ctx)
{
    if (IsCurrentPlan(view, plan) && plan.Simulated && !plan.Culled &&
        RecordOceanPreparedDispatch(ctx.Cmd, plan.Cull))
        plan.Culled = true;
}

void OceanSprayGPU::RecordDraw(ViewId view, FramePlan& plan, RenderGraph::RGContext& ctx)
{
    if (!IsCurrentPlan(view, plan) || !plan.Culled || plan.Drawn || !ctx.Cmd ||
        !plan.DrawPipeline.IsValid() || !plan.DrawSet.IsValid())
        return;
    ctx.Cmd->SetPipeline(plan.DrawPipeline);
    ctx.Cmd->SetViewport(0, 0, static_cast<float>(plan.Width), static_cast<float>(plan.Height));
    ctx.Cmd->SetScissor(0, 0, plan.Width, plan.Height);
    ctx.Cmd->BindDescriptorSet(0, plan.DrawSet, plan.DrawPipeline);
    ctx.Cmd->DrawIndirect(plan.ArgsBuffer, 1, 16);
    plan.Drawn = true;
}

void OceanSprayGPU::ForgetFrame(const RenderGraph::RGFrame& frame)
{
    for (auto& [view, history] : m_History)
    {
        if (history->PlannedFrame.Frame == &frame)
        {
            history->PlannedFrame = {};
            history->Plan = nullptr;
        }
        if (history->RecordedFrame.Frame == &frame)
        {
            history->RecordedFrame = {};
            history->Active = false;
            history->State = {};
        }
    }
}

} // namespace GameEngine::Ocean
