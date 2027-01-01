// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsWorldCouplingNode.h"

#include "Engine/Rendering/FogSunLightingResolver.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"
#include "Engine/Weather/LightningFeature.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Sky/ProgressiveSkyRefine.h"

#include <algorithm>
#include <cstdint>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
struct alignas(16) CloudShadowParamsBlock
{
    float cameraPosRel[3] = {0.0f, 0.0f, 0.0f};
    float shadowExtentMeters = 4000.0f;
    float renderOriginY = 0.0f;
    float shaderAnimationTime = 0.0f;
    float pad[2] = {0.0f, 0.0f};
};
static_assert(sizeof(CloudShadowParamsBlock) == 32);

struct alignas(16) CloudPanoramaParamsBlock
{
    float cameraPosRel[3] = {0.0f, 0.0f, 0.0f};
    float renderOriginY = 0.0f;
    float shaderAnimationTime = 0.0f;
    float pad[3] = {0.0f, 0.0f, 0.0f};
};
static_assert(sizeof(CloudPanoramaParamsBlock) == 32);

bool IsEligibleIblView(const ViewDesc& view)
{
    return view.purpose == ViewPurpose::Game || view.purpose == ViewPurpose::EditorScene;
}

SkyEnvironmentSource* EnsureSkyEnvironmentSource(RenderServices& rs, IDevice* device)
{
    auto& ibl = rs.EnsureFeature<ImageBasedLightingFeature>();
    if (!ibl.IsInitialized() && device)
        ibl.Initialize(device);
    if (!ibl.IsInitialized())
        return nullptr;
    if (!ibl.GetEnvironmentSource())
        ibl.SetEnvironmentSource(std::make_unique<SkyEnvironmentSource>(rs));
    return dynamic_cast<SkyEnvironmentSource*>(ibl.GetEnvironmentSource());
}

void ClearCloudPanoramaIfOwned(RenderServices& rs, const ViewDesc& view)
{
    if (!IsEligibleIblView(view))
        return;
    if (auto* ibl = rs.GetFeature<ImageBasedLightingFeature>())
    {
        if (auto* skySrc = dynamic_cast<SkyEnvironmentSource*>(ibl->GetEnvironmentSource()))
            skySrc->ClearCloudPanorama();
    }
}

uint64_t ComputeCloudPanoramaDigest(const PostProcessSettings& pp, const ResolvedFogSun& sun,
                                    float animTimeSeconds, float lightningLux)
{
    uint64_t h = 14695981039346656037ull;
    h = MixQuantizedSkyDigest(h, pp.CloudsDensityMultiplier, 1e-2f);
    h = MixQuantizedSkyDigest(h, pp.CloudsDensityOffset, 1e-2f);
    h = MixQuantizedSkyDigest(h, pp.CloudsAltitude, 5.0f);
    h = MixQuantizedSkyDigest(h, pp.CloudsThickness, 5.0f);
    h = MixQuantizedSkyDigest(h, pp.CloudsScale, 5e-3f);
    h = MixQuantizedSkyDigest(h, sun.Direction.x, 1e-3f);
    h = MixQuantizedSkyDigest(h, sun.Direction.y, 1e-3f);
    h = MixQuantizedSkyDigest(h, sun.Direction.z, 1e-3f);
    h = MixQuantizedSkyDigest(h, sun.Intensity, 5e-2f);
    // Quantize wind drift so dynamic sky IBL refreshes periodically without rebaking every frame.
    h = MixQuantizedSkyDigest(h, animTimeSeconds, 0.5f);
    h = MixQuantizedSkyDigest(h, lightningLux, 500.0f);
    return h != 0 ? h : 1ull;
}

DescriptorSetLayoutDesc BuildCouplingSet0Layout(TextureFormat outFormat, const char* debugName)
{
    DescriptorSetLayoutDesc layout{};
    layout.bindings = {
        {0u, DescriptorType::StorageImage, 1u, kShaderStageCompute},
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageCompute},
        {5u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
        {6u, DescriptorType::UniformBuffer, 1u, kShaderStageCompute},
    };
    layout.bindings[0].storageTexelFormat = static_cast<uint32_t>(outFormat);
    for (uint32_t b = 1u; b <= 4u; ++b)
    {
        layout.bindings[b].imageDim = 3; // sampler3D
        layout.bindings[b].imageFilterableFloat = true;
    }
    layout.debugName = debugName;
    return layout;
}
} // namespace

bool VolumetricCloudsWorldCouplingNode::Initialize(std::string nodeId, std::string nodeJson,
                                                   std::string* outError)
{
    m_Id = std::move(nodeId);
    m_CloudParamsRef = Names::Res::CloudParams;
    m_NearFieldRef = "CloudNearField";
    m_NearLightRef = "CloudNearLight";
    m_FarFieldRef = "CloudFarField";
    m_FarLightRef = "CloudFarLight";

    if (!nodeJson.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(nodeJson);
            if (!j.is_object())
            {
                if (outError)
                    *outError = "VolumetricCloudsWorldCoupling node JSON must be an object";
                return false;
            }
            if (j.contains("cloudParams") && j["cloudParams"].is_string())
                m_CloudParamsRef = j["cloudParams"].get<std::string>();
            if (j.contains("nearField") && j["nearField"].is_string())
                m_NearFieldRef = j["nearField"].get<std::string>();
            if (j.contains("nearLight") && j["nearLight"].is_string())
                m_NearLightRef = j["nearLight"].get<std::string>();
            if (j.contains("farField") && j["farField"].is_string())
                m_FarFieldRef = j["farField"].get<std::string>();
            if (j.contains("farLight") && j["farLight"].is_string())
                m_FarLightRef = j["farLight"].get<std::string>();
            if (j.contains("shadowResolution") && j["shadowResolution"].is_number_unsigned())
                m_ShadowResolution = std::clamp(j["shadowResolution"].get<uint32_t>(), 64u, 1024u);
            if (j.contains("shadowExtentMeters") && j["shadowExtentMeters"].is_number())
                m_ShadowExtentMeters = std::clamp(j["shadowExtentMeters"].get<float>(), 100.0f, 50000.0f);
            if (j.contains("shadowStrength") && j["shadowStrength"].is_number())
                m_ShadowStrength = Math::Clamp01(j["shadowStrength"].get<float>());
            if (j.contains("panoramaWidth") && j["panoramaWidth"].is_number_unsigned())
                m_PanoramaWidth = std::clamp(j["panoramaWidth"].get<uint32_t>(), 64u, 1024u);
            if (j.contains("panoramaHeight") && j["panoramaHeight"].is_number_unsigned())
                m_PanoramaHeight = std::clamp(j["panoramaHeight"].get<uint32_t>(), 16u, 512u);
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("VolumetricCloudsWorldCoupling node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

bool VolumetricCloudsWorldCouplingNode::EnsurePipelines(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_ShadowPipelineId = {};
        m_PanoramaPipelineId = {};
        m_PipelinesAttempted = false;
        m_PipelinesReady = false;
        m_ShadowBindlessByView.Clear();
    }
    if (m_PipelinesAttempted)
        return m_PipelinesReady;
    m_PipelinesAttempted = true;

    const ShaderSourceKind sourceKind = device.PreferredShaderSource();

    auto buildCompute = [&](const char* pkgPath, const char* outputName, const char* layoutName,
                            const char* pipeName, DescriptorSetLayoutDesc& outLayout) -> ComputePipelineId
    {
        ShaderPackage pkg{};
        std::string err;
        if (!LoadShaderPkg(pkgPath, sourceKind, pkg, &err))
        {
            Logger::Log::Warning("VolumetricCloudsWorldCouplingNode: failed to load {}: {}", pkgPath, err);
            return {};
        }
        const auto itCs = pkg.stageBytes.find("cs");
        if (itCs == pkg.stageBytes.end() || itCs->second.empty())
        {
            Logger::Log::Warning("VolumetricCloudsWorldCouplingNode: {} missing cs stage", pkgPath);
            return {};
        }
        const auto* output = Detail::FindSet0Binding(pkg.meta, outputName);
        if (!output || !output->Image || output->Binding != 0u)
        {
            Logger::Log::Warning("VolumetricCloudsWorldCouplingNode: {} missing output {}", pkgPath, outputName);
            return {};
        }
        // A stale R16F storage binding invalidates the entire WebGPU frame,
        // including the editor. The web cook widens it to filterable RGBA16F.
        const auto format = static_cast<TextureFormat>(output->Image->Format);
        if (device.GetAPI() == GraphicsAPI::WebGPU && format != TextureFormat::R16G16B16A16_FLOAT)
        {
            Logger::Log::Warning("VolumetricCloudsWorldCouplingNode: incompatible web storage format in {}", pkgPath);
            return {};
        }
        outLayout = BuildCouplingSet0Layout(format, layoutName);
        ComputePipelineDesc cd{};
        cd.ComputeShader = std::make_shared<const std::vector<uint8_t>>(itCs->second);
        cd.DescriptorSetLayouts.push_back(device.InternDescriptorSetLayout(outLayout));
        cd.DebugName = pipeName;
        return device.InternComputePipeline(std::move(cd));
    };

    m_ShadowPipelineId = buildCompute("Shaders/volumetric_clouds_shadow.shaderpkg", "uCloudShadowOut",
                                      "VolumetricCloudsShadow.Set0", "VolumetricCloudsShadow_Pipe",
                                      m_ShadowSet0Layout);
    m_PanoramaPipelineId =
        buildCompute("Shaders/volumetric_clouds_panorama.shaderpkg", "uCloudPanoramaOut",
                     "VolumetricCloudsPanorama.Set0", "VolumetricCloudsPanorama_Pipe", m_PanoramaSet0Layout);

    m_PipelinesReady = m_ShadowPipelineId.IsValid() && m_PanoramaPipelineId.IsValid();
    return m_PipelinesReady;
}

void VolumetricCloudsWorldCouplingNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const PostProcessSettings& pp =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!device || !pp.IsVolumetricCloudsActive() || pp.CloudsDensityMultiplier <= 0.0f ||
        pp.CloudsThickness <= 0.0f || !ahead.Services.Views().FindCameraData(ahead.View.cameraId) ||
        !EnsurePipelines(*device))
    {
        return;
    }
    device->RequestComputePipeline(m_ShadowPipelineId);
    device->RequestComputePipeline(m_PanoramaPipelineId);
}

void VolumetricCloudsWorldCouplingNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    const PostProcessSettings& pp = rs.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!device || !pp.IsVolumetricCloudsActive() || pp.CloudsDensityMultiplier <= 0.0f ||
        pp.CloudsThickness <= 0.0f)
    {
        ClearCloudPanoramaIfOwned(rs, d.View);
        return;
    }

    // Overlap both requests with the volume builds. Never sample a field that the volume
    // producer has not yet published, even if the graph describes a texture with that name.
    const bool editor = d.View.purpose == ViewPurpose::EditorScene && device->BuildsPipelineRequestsOffCallingThread();
    if (editor && EnsurePipelines(*device))
    {
        const auto shadow = device->RequestComputePipeline(m_ShadowPipelineId);
        const auto panorama = device->RequestComputePipeline(m_PanoramaPipelineId);
        if (shadow == PipelineBuildState::Pending || panorama == PipelineBuildState::Pending)
            rs.Views().RequestViewFrame(d.View.id);
        if (shadow != PipelineBuildState::Warm || panorama != PipelineBuildState::Warm)
        {
            ClearCloudPanoramaIfOwned(rs, d.View);
            return;
        }
    }
    const auto field = [&](const std::string& ref) {
        return editor ? d.FindPublishedViewTexture(d.View.id, ref) : d.ResolveTexture(ref);
    };
    const PipelineBufferBindingRG cloudParams = d.ResolveBuffer(m_CloudParamsRef);
    const RenderGraph::RGTexture nearField = field(m_NearFieldRef);
    const RenderGraph::RGTexture nearLight = field(m_NearLightRef);
    const RenderGraph::RGTexture farField = field(m_FarFieldRef);
    const RenderGraph::RGTexture farLight = field(m_FarLightRef);
    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    if (!cloudParams.IsValid() || !nearField.IsValid() || !nearLight.IsValid() ||
        !farField.IsValid() || !farLight.IsValid() || !camera || !EnsurePipelines(*device))
    {
        ClearCloudPanoramaIfOwned(rs, d.View);
        return;
    }

    auto makePersistentTexDesc = [](uint32_t w, uint32_t h, const DescriptorSetLayoutDesc& layout, const char* name)
    {
        TextureDesc td{};
        td.width = w;
        td.height = h;
        td.depth = 1u;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = layout.bindings[0].storageTexelFormat;
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        td.debugName = name;
        return td;
    };

    const RenderGraph::RGTexture shadowTex = d.Frame.ImportPersistentTexture(
        d.PassName("CloudShadowMap").c_str(),
        makePersistentTexDesc(m_ShadowResolution, m_ShadowResolution, m_ShadowSet0Layout, "CloudShadowMap"));
    const RenderGraph::RGTexture panoTex = d.Frame.ImportPersistentTexture(
        d.PassName("CloudPanorama").c_str(),
        makePersistentTexDesc(m_PanoramaWidth, m_PanoramaHeight, m_PanoramaSet0Layout, "CloudPanorama"));
    if (!shadowTex.IsValid() || !panoTex.IsValid())
    {
        ClearCloudPanoramaIfOwned(rs, d.View);
        return;
    }

    d.Frame.MarkOutput(shadowTex, RenderGraph::RGImageLayout::ShaderReadOnly);
    d.Frame.MarkOutput(panoTex, RenderGraph::RGImageLayout::ShaderReadOnly);

    const auto originSector = CameraRenderOriginSector(*camera);
    const double originX = static_cast<double>(originSector.X) * Mathematics::kWorldSectorSize;
    const double originY = static_cast<double>(originSector.Y) * Mathematics::kWorldSectorSize;
    const double originZ = static_cast<double>(originSector.Z) * Mathematics::kWorldSectorSize;
    const float camRelX = static_cast<float>(camera->Eye.X - originX);
    const float camRelY = static_cast<float>(camera->Eye.Y - originY);
    const float camRelZ = static_cast<float>(camera->Eye.Z - originZ);
    const float animTime = rs.GetShaderAnimationTimeSeconds();

    auto shadowParamsUpload = d.Frame.AllocUpload<CloudShadowParamsBlock>();
    auto panoParamsUpload = d.Frame.AllocUpload<CloudPanoramaParamsBlock>();
    if (!shadowParamsUpload.Valid() || !panoParamsUpload.Valid())
        return;

    {
        CloudShadowParamsBlock sp{};
        sp.cameraPosRel[0] = camRelX;
        sp.cameraPosRel[1] = camRelY;
        sp.cameraPosRel[2] = camRelZ;
        sp.shadowExtentMeters = m_ShadowExtentMeters;
        sp.renderOriginY = static_cast<float>(originY);
        sp.shaderAnimationTime = animTime;
        *shadowParamsUpload.Ptr = sp;

        CloudPanoramaParamsBlock ppBlock{};
        ppBlock.cameraPosRel[0] = camRelX;
        ppBlock.cameraPosRel[1] = camRelY;
        ppBlock.cameraPosRel[2] = camRelZ;
        ppBlock.renderOriginY = static_cast<float>(originY);
        ppBlock.shaderAnimationTime = animTime;
        *panoParamsUpload.Ptr = ppBlock;
    }

    const SamplerHandle linearRepeat = rs.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const DescriptorSetLayoutDesc shadowLayout = m_ShadowSet0Layout;
    const DescriptorSetLayoutDesc panoLayout = m_PanoramaSet0Layout;
    const ComputePipelineId shadowPipeId = m_ShadowPipelineId;
    const ComputePipelineId panoPipeId = m_PanoramaPipelineId;
    const uint32_t shadowGroupsX = (m_ShadowResolution + 7u) / 8u;
    const uint32_t shadowGroupsY = (m_ShadowResolution + 7u) / 8u;
    const uint32_t panoGroupsX = (m_PanoramaWidth + 7u) / 8u;
    const uint32_t panoGroupsY = (m_PanoramaHeight + 7u) / 8u;

    d.Frame.AddComputePass(
        d.PassName("Shadow").c_str(), PassPhase::kEarlySetup,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(shadowPipeId);
            p.Write(shadowTex, RenderGraph::RGTextureWrite::Storage);
            p.Read(nearField, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(nearLight, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(farField, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(farLight, RenderGraph::RGTextureRead::SampledCompute);
            if (cloudParams.Graph.IsValid())
                p.Read(cloudParams.Graph, RenderGraph::RGBufferRead::Uniform);
            p.PreventCulling();
        },
        [shadowPipeId, shadowLayout, shadowTex, nearField, nearLight, farField, farLight,
         shadowParamsUpload, cloudParams, linearRepeat, shadowGroupsX,
         shadowGroupsY](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(shadowPipeId);
            if (!pipe.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = shadowLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "VolumetricCloudsShadow.DS";
            DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            dev->UpdateStorageImageBinding(ds, 0u, ctx.GetTexture(shadowTex));
            dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(nearField), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 2u, ctx.GetTexture(nearLight), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 3u, ctx.GetTexture(farField), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 4u, ctx.GetTexture(farLight), linearRepeat);
            dev->UpdateBufferBinding(ds, 5u, shadowParamsUpload.Buffer, shadowParamsUpload.Offset,
                                     sizeof(CloudShadowParamsBlock));
            dev->UpdateBufferBinding(ds, 6u, cloudParams.Buffer, cloudParams.Offset, cloudParams.Size);
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(shadowGroupsX, shadowGroupsY, 1u);
        });

    uint32_t shadowBindlessIdx = 0u;
    const TextureHandle physShadow = d.Frame.PhysicalTexture(shadowTex);
    if (rs.Textures().IsBindlessEnabled() && physShadow.IsValid())
    {
        ViewBindlessShadow& cached = m_ShadowBindlessByView.GetOrInsert(d.View.id);
        if (cached.Physical != physShadow)
        {
            if (cached.Physical.IsValid())
                rs.Textures().InvalidateBindless(cached.Physical);
            BindlessTextureDesc btd{};
            btd.textureHandle = physShadow;
            btd.type = BindlessResourceType::Texture2D;
            btd.debugName = "CloudShadowMap";
            cached.Physical = physShadow;
            cached.BindlessIndex = rs.Textures().GetBindlessIndex(btd);
        }
        shadowBindlessIdx = cached.BindlessIndex;
    }

    auto& shadowFeature = rs.EnsureFeature<ShadowMapRenderFeature>();
    ShadowMapRenderFeature::CloudShadowMapInfo shadowInfo{};
    shadowInfo.CenterXRel = camRelX;
    shadowInfo.CenterZRel = camRelZ;
    shadowInfo.ExtentMeters = m_ShadowExtentMeters;
    shadowInfo.Strength = m_ShadowStrength;
    shadowInfo.CloudFloorRel = pp.CloudsAltitude - static_cast<float>(originY);
    shadowInfo.BindlessIndex = shadowBindlessIdx;
    shadowFeature.PublishCloudShadowMap(d.View.id, d.Frame.FrameIndex(), shadowInfo, rs);
    rs.PublishCloudShadowMapRG(d.Frame, d.View.id, shadowTex);

    d.Frame.AddComputePass(
        d.PassName("Panorama").c_str(), PassPhase::kEarlySetup,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(panoPipeId);
            p.Write(panoTex, RenderGraph::RGTextureWrite::Storage);
            p.Read(nearField, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(nearLight, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(farField, RenderGraph::RGTextureRead::SampledCompute);
            p.Read(farLight, RenderGraph::RGTextureRead::SampledCompute);
            if (cloudParams.Graph.IsValid())
                p.Read(cloudParams.Graph, RenderGraph::RGBufferRead::Uniform);
            p.PreventCulling();
        },
        [panoPipeId, panoLayout, panoTex, nearField, nearLight, farField, farLight,
         panoParamsUpload, cloudParams, linearRepeat, panoGroupsX, panoGroupsY](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(panoPipeId);
            if (!pipe.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = panoLayout;
            dsDesc.transient = true;
            dsDesc.debugName = "VolumetricCloudsPanorama.DS";
            DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            dev->UpdateStorageImageBinding(ds, 0u, ctx.GetTexture(panoTex));
            dev->UpdateCombinedImageSamplerBinding(ds, 1u, ctx.GetTexture(nearField), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 2u, ctx.GetTexture(nearLight), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 3u, ctx.GetTexture(farField), linearRepeat);
            dev->UpdateCombinedImageSamplerBinding(ds, 4u, ctx.GetTexture(farLight), linearRepeat);
            dev->UpdateBufferBinding(ds, 5u, panoParamsUpload.Buffer, panoParamsUpload.Offset,
                                     sizeof(CloudPanoramaParamsBlock));
            dev->UpdateBufferBinding(ds, 6u, cloudParams.Buffer, cloudParams.Offset, cloudParams.Size);
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(panoGroupsX, panoGroupsY, 1u);
        });

    // Reflections use the current view's animated field even between environment captures.
    d.PublishTexture(Names::Res::CloudPanorama, panoTex);
    if (IsEligibleIblView(d.View))
    {
        if (SkyEnvironmentSource* skySrc = EnsureSkyEnvironmentSource(rs, device))
        {
            const ResolvedFogSun fallback{Mathematics::Vector3(0.35f, 0.7f, 0.62f),
                                          ColorLinear(1.0f, 1.0f, 1.0f), 1.0f};
            const ResolvedFogSun sun = ResolveFogSunLighting(rs, d.View.id, true, 1.0f, fallback);
            const ActiveWorldLightning lightning = LightningFeature::Get().GetActiveState(d.View.worldId);
            const float lightningLux = lightning.Flash.Active ? lightning.Flash.IlluminanceLux : 0.0f;
            const uint64_t digest = ComputeCloudPanoramaDigest(pp, sun, animTime, lightningLux);
            skySrc->SetCloudPanorama(d.Frame.PhysicalTexture(panoTex), digest);
        }
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
