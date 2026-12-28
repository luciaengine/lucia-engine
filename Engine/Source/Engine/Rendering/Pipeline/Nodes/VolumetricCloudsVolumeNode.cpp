// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsVolumeNode.h"

#include "Core/Engine.h"
#include "Engine/Rendering/FogSunLightingResolver.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TailfinCloudNoise.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/TextureUploadHelpers.h"

#include <array>
#include <cmath>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct alignas(16) CloudCascadeBakeParamsBlock
{
    uint32_t side = 256u;
    uint32_t layers = 56u;
    float spacing = 160.0f;
    float isFar = 0.0f;
    float wrapX = 0.0f;
    float wrapZ = 0.0f;
    float pad0 = 0.0f;
    float pad1 = 0.0f;
    float keepMinU = 0.0f;
    float keepMinV = 0.0f;
    float keepMaxU = 0.0f;
    float keepMaxV = 0.0f;
};
static_assert(sizeof(CloudCascadeBakeParamsBlock) == 48);

DescriptorSetLayoutDesc BuildFieldBakeSet0Layout()
{
    DescriptorSetLayoutDesc layout{};
    layout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        {4u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
    };
    layout.bindings[0].storageTexelFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    layout.bindings[0].imageDim = 3; // 3D cloud field
    layout.bindings[1].imageDim = 3; // 3D shape noise
    layout.bindings[1].imageFilterableFloat = true;
    layout.bindings[2].imageDim = 2; // 2D weather map
    layout.bindings[2].imageFilterableFloat = true;
    layout.debugName = "VolumetricCloudsFieldBake.Set0";
    return layout;
}

DescriptorSetLayoutDesc BuildLightBakeSet0Layout()
{
    DescriptorSetLayoutDesc layout{};
    layout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
    };
    layout.bindings[0].storageTexelFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    layout.bindings[0].imageDim = 3; // 3D cloud light field
    layout.bindings[1].imageDim = 3; // 3D baked field
    layout.bindings[1].imageFilterableFloat = true;
    layout.debugName = "VolumetricCloudsLightBake.Set0";
    return layout;
}

DescriptorSetLayoutDesc BuildDiffuseBakeSet0Layout()
{
    DescriptorSetLayoutDesc layout{};
    layout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
    };
    layout.bindings[0].storageTexelFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    layout.bindings[0].imageDim = 3; // 3D cloud diffuse multi-scatter field
    layout.bindings[1].imageDim = 3; // 3D baked light field
    layout.bindings[1].imageFilterableFloat = true;
    layout.debugName = "VolumetricCloudsDiffuseBake.Set0";
    return layout;
}

} // namespace

VolumetricCloudsVolumeNode::~VolumetricCloudsVolumeNode()
{
    ReleaseStaticTextures();
}

void VolumetricCloudsVolumeNode::ReleaseStaticTextures()
{
    if (m_StaticDevice)
    {
        if (m_ShapeNoiseTex.IsValid())
            m_StaticDevice->DestroyTexture(m_ShapeNoiseTex);
        if (m_DetailNoiseTex.IsValid())
            m_StaticDevice->DestroyTexture(m_DetailNoiseTex);
        if (m_WeatherMapTex.IsValid())
            m_StaticDevice->DestroyTexture(m_WeatherMapTex);
        if (m_BlueNoiseTex.IsValid())
            m_StaticDevice->DestroyTexture(m_BlueNoiseTex);
    }
    m_ShapeNoiseTex = {};
    m_DetailNoiseTex = {};
    m_WeatherMapTex = {};
    m_BlueNoiseTex = {};
    m_StaticDevice = nullptr;
}

bool VolumetricCloudsVolumeNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_CloudParamsRef = Names::Res::CloudParams;
    m_ShapeNoiseRef = "CloudShapeNoise";
    m_DetailNoiseRef = "CloudDetailNoise";
    m_WeatherMapRef = "CloudWeatherMap";
    m_BlueNoiseRef = "CloudBlueNoise";
    m_NearFieldRef = "CloudNearField";
    m_NearLightRef = "CloudNearLight";
    m_NearDiffuseRef = "CloudNearDiffuse";
    m_FarFieldRef = "CloudFarField";
    m_FarLightRef = "CloudFarLight";
    m_FarDiffuseRef = "CloudFarDiffuse";

    if (!nodeJson.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(nodeJson);
            if (!j.is_object())
            {
                if (outError)
                    *outError = "VolumetricCloudsVolume node JSON must be an object";
                return false;
            }
            if (j.contains("cloudParams") && j["cloudParams"].is_string())
                m_CloudParamsRef = j["cloudParams"].get<std::string>();
            if (j.contains("shapeNoise") && j["shapeNoise"].is_string())
                m_ShapeNoiseRef = j["shapeNoise"].get<std::string>();
            if (j.contains("detailNoise") && j["detailNoise"].is_string())
                m_DetailNoiseRef = j["detailNoise"].get<std::string>();
            if (j.contains("weatherMap") && j["weatherMap"].is_string())
                m_WeatherMapRef = j["weatherMap"].get<std::string>();
            if (j.contains("blueNoise") && j["blueNoise"].is_string())
                m_BlueNoiseRef = j["blueNoise"].get<std::string>();
            if (j.contains("nearField") && j["nearField"].is_string())
                m_NearFieldRef = j["nearField"].get<std::string>();
            if (j.contains("nearLight") && j["nearLight"].is_string())
                m_NearLightRef = j["nearLight"].get<std::string>();
            if (j.contains("nearDiffuse") && j["nearDiffuse"].is_string())
                m_NearDiffuseRef = j["nearDiffuse"].get<std::string>();
            if (j.contains("farField") && j["farField"].is_string())
                m_FarFieldRef = j["farField"].get<std::string>();
            if (j.contains("farLight") && j["farLight"].is_string())
                m_FarLightRef = j["farLight"].get<std::string>();
            if (j.contains("farDiffuse") && j["farDiffuse"].is_string())
                m_FarDiffuseRef = j["farDiffuse"].get<std::string>();
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("VolumetricCloudsVolume node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

bool VolumetricCloudsVolumeNode::EnsurePipelines(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_FieldBakePipelineId = {};
        m_LightBakePipelineId = {};
        m_DiffuseBakePipelineId = {};
        m_PipelinesAttempted = false;
        m_PipelinesReady = false;
        m_DirtyByView.Clear();
    }
    if (m_PipelinesAttempted)
        return m_PipelinesReady;
    m_PipelinesAttempted = true;

    const ShaderSourceKind sourceKind = device.PreferredShaderSource();
    auto buildCompute = [&](const char* pkgPath, const DescriptorSetLayoutDesc& layout,
                            const char* pipeName) -> ComputePipelineId
    {
        ShaderPackage pkg{};
        std::string err;
        if (!LoadShaderPkg(pkgPath, sourceKind, pkg, &err))
        {
            Logger::Log::Warning("VolumetricCloudsVolumeNode: failed to load {}: {}", pkgPath, err);
            return {};
        }
        const auto itCs = pkg.stageBytes.find("cs");
        if (itCs == pkg.stageBytes.end() || itCs->second.empty())
        {
            Logger::Log::Warning("VolumetricCloudsVolumeNode: {} missing cs stage", pkgPath);
            return {};
        }
        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(itCs->second);
        cd.DescriptorSetLayouts.push_back(device.InternDescriptorSetLayout(layout));
        cd.DebugName = pipeName;
        return device.InternComputePipeline(std::move(cd));
    };

    m_FieldBakeSet0Layout = BuildFieldBakeSet0Layout();
    m_LightBakeSet0Layout = BuildLightBakeSet0Layout();
    m_DiffuseBakeSet0Layout = BuildDiffuseBakeSet0Layout();
    m_FieldBakePipelineId = buildCompute("Shaders/volumetric_clouds_field_bake.shaderpkg",
                                          m_FieldBakeSet0Layout, "VolumetricCloudsFieldBake_Pipe");
    m_LightBakePipelineId = buildCompute("Shaders/volumetric_clouds_light_bake.shaderpkg",
                                          m_LightBakeSet0Layout, "VolumetricCloudsLightBake_Pipe");
    m_DiffuseBakePipelineId = buildCompute("Shaders/volumetric_clouds_diffuse_bake.shaderpkg",
                                            m_DiffuseBakeSet0Layout, "VolumetricCloudsDiffuseBake_Pipe");

    m_PipelinesReady = m_FieldBakePipelineId.IsValid() && m_LightBakePipelineId.IsValid() &&
                       m_DiffuseBakePipelineId.IsValid();
    return m_PipelinesReady;
}

bool VolumetricCloudsVolumeNode::EnsureStaticTextures(IDevice& device)
{
    if (m_StaticDevice != &device)
        ReleaseStaticTextures();

    if (m_ShapeNoiseTex.IsValid() && m_DetailNoiseTex.IsValid() && m_WeatherMapTex.IsValid() &&
        m_BlueNoiseTex.IsValid())
    {
        return true;
    }

    m_StaticDevice = &device;

    auto prepare = [&](TextureHandle& tex, uint32_t side, uint32_t depth,
                       const std::vector<uint8_t>& bytes, const char* name)
    {
        TextureDesc td{};
        td.width = side;
        td.height = side;
        td.depth = depth;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        td.debugName = name;
        tex = device.CreateTexture(td);
        return TextureUploadEntry{tex, bytes.data(), side, side, depth, side * 4u, 0u};
    };

    const std::array uploads{
        prepare(m_ShapeNoiseTex, kTailfinShapeNoiseSize, kTailfinShapeNoiseSize,
                GetTailfinShapeNoise3D(), "Tailfin.ShapeNoise3D"),
        prepare(m_DetailNoiseTex, kTailfinDetailNoiseSize, kTailfinDetailNoiseSize,
                GetTailfinDetailNoise3D(), "Tailfin.DetailNoise3D"),
        prepare(m_WeatherMapTex, kTailfinWeatherMapSize, 1u, GetTailfinWeatherMap2D(), "Tailfin.WeatherMap"),
        prepare(m_BlueNoiseTex, kTailfinBlueNoiseSize, 1u, GetTailfinBlueNoise2D(), "Tailfin.BlueNoise")};
    if (!UploadTexturesBatched(&device, uploads.data(), uploads.size(), "Tailfin.CloudNoise"))
    {
        Logger::Log::Warning("VolumetricCloudsVolumeNode: failed to create or upload cloud noise textures");
        ReleaseStaticTextures();
        return false;
    }
    return true;
}

void VolumetricCloudsVolumeNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const PostProcessSettings& pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!device || !pp.IsVolumetricCloudsActive() || !EnsurePipelines(*device))
        return;
    device->RequestComputePipeline(m_FieldBakePipelineId);
    device->RequestComputePipeline(m_LightBakePipelineId);
    device->RequestComputePipeline(m_DiffuseBakePipelineId);
}

void VolumetricCloudsVolumeNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    const PostProcessSettings& pp = rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!device || !pp.IsVolumetricCloudsActive())
        return;

    const PipelineBufferBindingRG cloudParams = d.ResolveBuffer(m_CloudParamsRef);
    if (!cloudParams.IsValid() || !EnsurePipelines(*device))
        return;

    // A cold editor view must not mark the cascades clean before every bake can run.
    // Request all three together, before allocating the volume or updating dirty state.
    if (d.View.purpose == ViewPurpose::EditorScene && device->BuildsPipelineRequestsOffCallingThread())
    {
        const auto field = device->RequestComputePipeline(m_FieldBakePipelineId);
        const auto light = device->RequestComputePipeline(m_LightBakePipelineId);
        const auto diffuse = device->RequestComputePipeline(m_DiffuseBakePipelineId);
        // Start the CPU volumes alongside the pipelines only for an active, cold editor view.
        bool noiseReady = true;
        if (m_StaticDevice != device || !m_ShapeNoiseTex.IsValid())
        {
            auto* pool = EngineCore::GetInstance().FindJobSystem();
            if (pool && !pool->IsInlineMode())
            {
                static TailfinCloudNoisePreparation s_Noise;
                noiseReady = s_Noise.IsReadyOrRequest(*pool);
            }
        }
        if (!noiseReady || field == PipelineBuildState::Pending || light == PipelineBuildState::Pending ||
            diffuse == PipelineBuildState::Pending)
            rs.Views().RequestViewFrame(d.View.id);
        if (!noiseReady || field != PipelineBuildState::Warm || light != PipelineBuildState::Warm ||
            diffuse != PipelineBuildState::Warm)
            return;
    }

    if (!EnsureStaticTextures(*device))
        return;

    const RenderGraph::RGTexture shapeNoise = d.Frame.ImportExternalTexture(
        m_ShapeNoiseRef.c_str(), m_ShapeNoiseTex, ResourceState::ShaderResource, TextureFormat::RGBA8_UNORM);
    const RenderGraph::RGTexture detailNoise = d.Frame.ImportExternalTexture(
        m_DetailNoiseRef.c_str(), m_DetailNoiseTex, ResourceState::ShaderResource, TextureFormat::RGBA8_UNORM);
    const RenderGraph::RGTexture weatherMap = d.Frame.ImportExternalTexture(
        m_WeatherMapRef.c_str(), m_WeatherMapTex, ResourceState::ShaderResource, TextureFormat::RGBA8_UNORM);
    const RenderGraph::RGTexture blueNoise = d.Frame.ImportExternalTexture(
        m_BlueNoiseRef.c_str(), m_BlueNoiseTex, ResourceState::ShaderResource, TextureFormat::RGBA8_UNORM);

    auto makeCascadeDesc = [](uint32_t side, uint32_t layers, const char* name)
    {
        TextureDesc td{};
        td.width = side;
        td.height = side;
        td.depth = layers;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        td.debugName = name;
        return td;
    };

    bool nearFieldFresh = false;
    bool nearLightFresh = false;
    bool nearDiffuseFresh = false;
    bool farFieldFresh = false;
    bool farLightFresh = false;
    bool farDiffuseFresh = false;
    const RenderGraph::RGTexture nearField = d.Frame.ImportPersistentTexture(
        d.PassName("NearField").c_str(),
        makeCascadeDesc(kTailfinNearCascadeSide, kTailfinNearCascadeLayers, "CloudNearField"),
        &nearFieldFresh);
    const RenderGraph::RGTexture nearLight = d.Frame.ImportPersistentTexture(
        d.PassName("NearLight").c_str(),
        makeCascadeDesc(kTailfinNearCascadeSide, kTailfinNearCascadeLayers, "CloudNearLight"),
        &nearLightFresh);
    const RenderGraph::RGTexture nearDiffuse = d.Frame.ImportPersistentTexture(
        d.PassName("NearDiffuse").c_str(),
        makeCascadeDesc(kTailfinNearCascadeSide / kTailfinDiffuseDownsample,
                        kTailfinNearCascadeLayers / kTailfinDiffuseDownsample, "CloudNearDiffuse"),
        &nearDiffuseFresh);
    const RenderGraph::RGTexture farField = d.Frame.ImportPersistentTexture(
        d.PassName("FarField").c_str(),
        makeCascadeDesc(kTailfinFarCascadeSide, kTailfinFarCascadeLayers, "CloudFarField"),
        &farFieldFresh);
    const RenderGraph::RGTexture farLight = d.Frame.ImportPersistentTexture(
        d.PassName("FarLight").c_str(),
        makeCascadeDesc(kTailfinFarCascadeSide, kTailfinFarCascadeLayers, "CloudFarLight"),
        &farLightFresh);
    const RenderGraph::RGTexture farDiffuse = d.Frame.ImportPersistentTexture(
        d.PassName("FarDiffuse").c_str(),
        makeCascadeDesc(kTailfinFarCascadeSide / kTailfinDiffuseDownsample,
                        kTailfinFarCascadeLayers / kTailfinDiffuseDownsample, "CloudFarDiffuse"),
        &farDiffuseFresh);

    if (!shapeNoise.IsValid() || !detailNoise.IsValid() || !weatherMap.IsValid() || !blueNoise.IsValid() ||
        !nearField.IsValid() || !nearLight.IsValid() || !nearDiffuse.IsValid() ||
        !farField.IsValid() || !farLight.IsValid() || !farDiffuse.IsValid())
    {
        return;
    }

    // Recompute dirty-tracking keys identically to VolumetricCloudsParamsUploadNode.
    VolumetricCloudsParamsUBO uboPreview{};
    FillVolumetricCloudsParamsUBO(pp, uboPreview);

    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    const float animTime = rs.GetShaderAnimationTimeSeconds();
    float nearX = 0.0f;
    float nearZ = 0.0f;
    float farX = 0.0f;
    float farZ = 0.0f;
    int32_t effectiveNumStepsLight = uboPreview.numStepsLight;
    if (const auto* bakeState = rs.FindViewVolumetricCloudsBakeState(d.View.id);
        bakeState && bakeState->Valid)
    {
        nearX = bakeState->NearCenterRelX;
        nearZ = bakeState->NearCenterRelZ;
        farX = bakeState->FarCenterRelX;
        farZ = bakeState->FarCenterRelZ;
        effectiveNumStepsLight = bakeState->EffectiveNumStepsLight;
    }
    else
    {
        const auto* ww = rs.FindWorldWeatherWind(d.View.worldId);
        const bool hasWorldWind = ww && ww->Count[0] >= 1.0f;
        const float worldWindX = hasWorldWind ? ww->Volumes[0].VelocityWeight[0] : 0.0f;
        const float worldWindZ = hasWorldWind ? ww->Volumes[0].VelocityWeight[2] : 0.0f;
        const TailfinCloudAdvection advection = ComputeTailfinCloudAdvection(
            camera ? camera->Eye.X : 0.0, camera ? camera->Eye.Z : 0.0, animTime,
            pp.CloudsTimeScale * pp.CloudsBaseSpeed, hasWorldWind, worldWindX, worldWindZ);
        nearX = advection.NearCenterRelX;
        nearZ = advection.NearCenterRelZ;
        farX = advection.FarCenterRelX;
        farZ = advection.FarCenterRelZ;
    }

    const ResolvedFogSun fallback{Mathematics::Vector3(0.35f, 0.65f, 0.68f), ColorLinear(1, 1, 1), 1.0f};
    const ResolvedFogSun sun = ResolveFogSunLighting(rs, d.View.id, true, 1.0f, fallback);

    const float sigmaProduct = uboPreview.cloudDensityMult * uboPreview.cloudSigma;
    ViewCascadeDirtyState& state = m_DirtyByView.GetOrInsert(d.View.id);

    const bool shapeChanged =
        !state.Initialized ||
        std::abs(state.LastCoverage - uboPreview.cloudCoverage) > 1e-4f ||
        state.LastCloudBase != uboPreview.cloudBase ||
        std::abs(state.LastCloudTop - uboPreview.cloudTop) > 1.0f ||
        state.LastCloudScale != pp.CloudsScale ||
        state.LastOvercastMix != uboPreview.overcastMix ||
        state.LastStormDarkening != uboPreview.stormDarkening;

    const bool sunOrSigmaChanged =
        !state.Initialized ||
        (sun.Direction - state.LastSunDir).LengthSquared() > 1e-6f ||
        state.LastSigmaProduct != sigmaProduct ||
        state.LastNumStepsLight != effectiveNumStepsLight;

    const bool rebuildNearField = state.NearWindow.Move(
        nearX, nearZ, nearFieldFresh || shapeChanged, nearLightFresh || sunOrSigmaChanged,
        sun.Direction.x, sun.Direction.y, sun.Direction.z, uboPreview.cascadeHeightY);
    const bool rebuildFarField = state.FarWindow.Move(
        farX, farZ, farFieldFresh || shapeChanged, farLightFresh || sunOrSigmaChanged,
        sun.Direction.x, sun.Direction.y, sun.Direction.z, uboPreview.cascadeHeightY);
    const bool rebuildNearLight = nearLightFresh || rebuildNearField || sunOrSigmaChanged;
    const bool rebuildFarLight = farLightFresh || rebuildFarField || sunOrSigmaChanged;
    const bool rebuildNearDiffuse = nearDiffuseFresh || rebuildNearLight;
    const bool rebuildFarDiffuse = farDiffuseFresh || rebuildFarLight;

    const SamplerHandle linearRepeat = rs.Textures().GetSampler(SamplerPreset::LinearRepeat);

    auto scheduleFieldBake = [&](const char* passSuffix, RenderGraph::RGTexture outField,
                                 const TailfinCloudWindow& win, bool isFar)
    {
        auto bakeParams = d.Frame.AllocUpload<CloudCascadeBakeParamsBlock>();
        if (!bakeParams.Valid())
            return;
        const uint32_t side = win.Side;
        const uint32_t layers = isFar ? kTailfinFarCascadeLayers : kTailfinNearCascadeLayers;
        bakeParams.Ptr->side = side;
        bakeParams.Ptr->layers = layers;
        bakeParams.Ptr->spacing = win.Spacing;
        bakeParams.Ptr->isFar = isFar ? 1.0f : 0.0f;
        bakeParams.Ptr->wrapX = win.WrapX;
        bakeParams.Ptr->wrapZ = win.WrapZ;
        bakeParams.Ptr->keepMinU = win.KeepField[0];
        bakeParams.Ptr->keepMinV = win.KeepField[1];
        bakeParams.Ptr->keepMaxU = win.KeepField[2];
        bakeParams.Ptr->keepMaxV = win.KeepField[3];

        d.Frame.MarkPersistentTextureInitialized(outField);

        const ComputePipelineId pipeId = m_FieldBakePipelineId;
        const DescriptorSetLayoutDesc layout = m_FieldBakeSet0Layout;
        const uint32_t gx = (side + 7u) / 8u;
        const uint32_t gy = (side + 7u) / 8u;
        const uint32_t gz = (layers + 3u) / 4u;

        d.Frame.AddComputePass(
            d.PassName(passSuffix).c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Write(outField, RenderGraph::RGTextureWrite::Storage);
                p.Read(shapeNoise, RenderGraph::RGTextureRead::SampledCompute);
                p.Read(weatherMap, RenderGraph::RGTextureRead::SampledCompute);
                if (cloudParams.Graph.IsValid())
                    p.Read(cloudParams.Graph, RenderGraph::RGBufferRead::Uniform);
                p.PreventCulling();
            },
            [pipeId, layout, outField, shapeNoise, weatherMap, bakeParams, cloudParams,
             linearRepeat, gx, gy, gz](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                if (!pipe.IsValid())
                    return;
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = layout;
                dsDesc.transient = true;
                dsDesc.debugName = "VolumetricCloudsFieldBake.DS";
                DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                dev->UpdateStorageImageBinding(ds, 0u, ctx.GetTexture(outField));
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(shapeNoise), linearRepeat);
                dev->UpdateCombinedImageSamplerBinding(ds, 2u, ctx.GetTexture(weatherMap), linearRepeat);
                dev->UpdateBufferBinding(ds, 3u, bakeParams.Buffer, bakeParams.Offset,
                                         sizeof(CloudCascadeBakeParamsBlock));
                dev->UpdateBufferBinding(ds, 4u, cloudParams.Buffer, cloudParams.Offset, cloudParams.Size);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(gx, gy, gz);
            });
    };

    auto scheduleLightBake = [&](const char* passSuffix, RenderGraph::RGTexture outLight,
                                 RenderGraph::RGTexture inField, const TailfinCloudWindow& win,
                                 bool isFar)
    {
        auto bakeParams = d.Frame.AllocUpload<CloudCascadeBakeParamsBlock>();
        if (!bakeParams.Valid())
            return;
        const uint32_t side = win.Side;
        const uint32_t layers = isFar ? kTailfinFarCascadeLayers : kTailfinNearCascadeLayers;
        bakeParams.Ptr->side = side;
        bakeParams.Ptr->layers = layers;
        bakeParams.Ptr->spacing = win.Spacing;
        bakeParams.Ptr->isFar = isFar ? 1.0f : 0.0f;
        bakeParams.Ptr->wrapX = win.WrapX;
        bakeParams.Ptr->wrapZ = win.WrapZ;
        bakeParams.Ptr->keepMinU = win.KeepLight[0];
        bakeParams.Ptr->keepMinV = win.KeepLight[1];
        bakeParams.Ptr->keepMaxU = win.KeepLight[2];
        bakeParams.Ptr->keepMaxV = win.KeepLight[3];

        d.Frame.MarkPersistentTextureInitialized(outLight);

        const ComputePipelineId pipeId = m_LightBakePipelineId;
        const DescriptorSetLayoutDesc layout = m_LightBakeSet0Layout;
        const uint32_t gx = (side + 7u) / 8u;
        const uint32_t gy = (side + 7u) / 8u;
        const uint32_t gz = (layers + 3u) / 4u;

        d.Frame.AddComputePass(
            d.PassName(passSuffix).c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Write(outLight, RenderGraph::RGTextureWrite::Storage);
                p.Read(inField, RenderGraph::RGTextureRead::SampledCompute);
                if (cloudParams.Graph.IsValid())
                    p.Read(cloudParams.Graph, RenderGraph::RGBufferRead::Uniform);
                p.PreventCulling();
            },
            [pipeId, layout, outLight, inField, bakeParams, cloudParams, linearRepeat, gx, gy,
             gz](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                if (!pipe.IsValid())
                    return;
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = layout;
                dsDesc.transient = true;
                dsDesc.debugName = "VolumetricCloudsLightBake.DS";
                DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                dev->UpdateStorageImageBinding(ds, 0u, ctx.GetTexture(outLight));
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(inField), linearRepeat);
                dev->UpdateBufferBinding(ds, 2u, bakeParams.Buffer, bakeParams.Offset,
                                         sizeof(CloudCascadeBakeParamsBlock));
                dev->UpdateBufferBinding(ds, 3u, cloudParams.Buffer, cloudParams.Offset, cloudParams.Size);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(gx, gy, gz);
            });
    };

    auto scheduleDiffuseBake = [&](const char* passSuffix, RenderGraph::RGTexture outDiffuse,
                                   RenderGraph::RGTexture inLight, const TailfinCloudWindow& win,
                                   bool isFar)
    {
        auto bakeParams = d.Frame.AllocUpload<CloudCascadeBakeParamsBlock>();
        if (!bakeParams.Valid())
            return;
        const uint32_t side = win.Side;
        const uint32_t layers = isFar ? kTailfinFarCascadeLayers : kTailfinNearCascadeLayers;
        const uint32_t diffuseSide = side / kTailfinDiffuseDownsample;
        const uint32_t diffuseLayers = layers / kTailfinDiffuseDownsample;
        bakeParams.Ptr->side = side;
        bakeParams.Ptr->layers = layers;
        bakeParams.Ptr->spacing = win.Spacing;
        bakeParams.Ptr->isFar = isFar ? 1.0f : 0.0f;
        bakeParams.Ptr->wrapX = win.WrapX;
        bakeParams.Ptr->wrapZ = win.WrapZ;

        d.Frame.MarkPersistentTextureInitialized(outDiffuse);

        const ComputePipelineId pipeId = m_DiffuseBakePipelineId;
        const DescriptorSetLayoutDesc layout = m_DiffuseBakeSet0Layout;
        const uint32_t gx = (diffuseSide + 7u) / 8u;
        const uint32_t gy = (diffuseSide + 7u) / 8u;
        const uint32_t gz = (diffuseLayers + 3u) / 4u;

        d.Frame.AddComputePass(
            d.PassName(passSuffix).c_str(), PassPhase::kEarlySetup,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(pipeId);
                p.Write(outDiffuse, RenderGraph::RGTextureWrite::Storage);
                p.Read(inLight, RenderGraph::RGTextureRead::SampledCompute);
                if (cloudParams.Graph.IsValid())
                    p.Read(cloudParams.Graph, RenderGraph::RGBufferRead::Uniform);
                p.PreventCulling();
            },
            [pipeId, layout, outDiffuse, inLight, bakeParams, cloudParams, linearRepeat, gx, gy,
             gz](RenderGraph::RGContext& ctx)
            {
                CommandList* cl = ctx.Cmd;
                IDevice* dev = ctx.GetDevice();
                if (!cl || !dev)
                    return;
                PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(pipeId);
                if (!pipe.IsValid())
                    return;
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = layout;
                dsDesc.transient = true;
                dsDesc.debugName = "VolumetricCloudsDiffuseBake.DS";
                DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                dev->UpdateStorageImageBinding(ds, 0u, ctx.GetTexture(outDiffuse));
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(inLight), linearRepeat);
                dev->UpdateBufferBinding(ds, 2u, bakeParams.Buffer, bakeParams.Offset,
                                         sizeof(CloudCascadeBakeParamsBlock));
                dev->UpdateBufferBinding(ds, 3u, cloudParams.Buffer, cloudParams.Offset, cloudParams.Size);
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(gx, gy, gz);
            });
    };

    if (rebuildNearField)
        scheduleFieldBake("BakeNearField", nearField, state.NearWindow, false);
    if (rebuildFarField)
        scheduleFieldBake("BakeFarField", farField, state.FarWindow, true);
    if (rebuildNearLight)
        scheduleLightBake("BakeNearLight", nearLight, nearField, state.NearWindow, false);
    if (rebuildFarLight)
        scheduleLightBake("BakeFarLight", farLight, farField, state.FarWindow, true);
    if (rebuildNearDiffuse)
        scheduleDiffuseBake("BakeNearDiffuse", nearDiffuse, nearLight, state.NearWindow, false);
    if (rebuildFarDiffuse)
        scheduleDiffuseBake("BakeFarDiffuse", farDiffuse, farLight, state.FarWindow, true);

    d.Frame.MarkOutput(nearField, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(nearLight, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(nearDiffuse, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(farField, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(farLight, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(farDiffuse, RenderGraph::RGImageLayout::ShaderReadOnly);

    state.Initialized = true;
    state.LastCoverage = uboPreview.cloudCoverage;
    state.LastCloudBase = uboPreview.cloudBase;
    state.LastCloudTop = uboPreview.cloudTop;
    state.LastCloudScale = pp.CloudsScale;
    state.LastOvercastMix = uboPreview.overcastMix;
    state.LastStormDarkening = uboPreview.stormDarkening;
    state.LastSigmaProduct = sigmaProduct;
    state.LastNumStepsLight = effectiveNumStepsLight;
    state.LastSunDir = sun.Direction;

    d.PublishTexture(m_ShapeNoiseRef, shapeNoise);
    d.PublishTexture(m_DetailNoiseRef, detailNoise);
    d.PublishTexture(m_WeatherMapRef, weatherMap);
    d.PublishTexture(m_BlueNoiseRef, blueNoise);
    d.PublishTexture(m_NearFieldRef, nearField);
    d.PublishTexture(m_NearLightRef, nearLight);
    d.PublishTexture(m_NearDiffuseRef, nearDiffuse);
    d.PublishTexture(m_FarFieldRef, farField);
    d.PublishTexture(m_FarLightRef, farLight);
    d.PublishTexture(m_FarDiffuseRef, farDiffuse);
}

DescriptorSetLayoutDesc BuildDiffuseBakeSet0Layout()
{
    DescriptorSetLayoutDesc layout{};
    layout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        {3u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
    };
    layout.bindings[0].storageTexelFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    layout.bindings[0].imageDim = 3; // 3D cloud diffuse multi-scatter field
    layout.bindings[1].imageDim = 3; // 3D baked light field
    layout.bindings[1].imageFilterableFloat = true;
    layout.debugName = "VolumetricCloudsDiffuseBake.Set0";
    return layout;
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
