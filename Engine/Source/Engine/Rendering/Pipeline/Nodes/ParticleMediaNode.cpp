#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"

#include "Engine/Rendering/GroundFogSimulation.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct ParticleMediaParamsUBO
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Vector4 CameraPosMaxDist;
    Mathematics::Vector4 BoundsMinExt;
    Mathematics::Vector4 BoundsMaxScat;
    Mathematics::Vector4 DirToLightG;
    Mathematics::Vector4 LightColorSteps;
};
static_assert(sizeof(ParticleMediaParamsUBO) == 144u,
              "Must match ParticleMediaParams in particle_media_raymarch.frag");

} // namespace

ParticleMediaNode::~ParticleMediaNode()
{
    if (!m_Device)
        return;
    if (m_LinearSampler.IsValid())
        m_Device->DestroySampler(m_LinearSampler);
    if (m_PointSampler.IsValid())
        m_Device->DestroySampler(m_PointSampler);
}

bool ParticleMediaNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (!j.is_object())
            return true;
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        m_Enabled = j.value("enabled", false);

        Rendering::ParticleMediaParams params = m_Grid.Params();
        params.ExtinctionCoeff = std::max(j.value("extinction", params.ExtinctionCoeff), 0.0f);
        params.ScatteringAlbedo = Math::Clamp01(j.value("albedo", params.ScatteringAlbedo));
        params.HenyeyGreensteinG = std::clamp(j.value("anisotropy", params.HenyeyGreensteinG), -0.95f, 0.95f);
        params.RaymarchSteps = std::clamp(j.value("steps", params.RaymarchSteps), 4u, 128u);
        m_Grid.Configure(params);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid ParticleMedia settings: ") + e.what();
        return false;
    }
    return true;
}

void ParticleMediaNode::EnsureResources(IDevice* device)
{
    if (!device || m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;

    if (device->PreferredShaderSource() != ShaderSourceKind::SpirV)
        return;

    std::vector<uint8_t> vs = Utils::TryLoadShaderFile("Shaders/fullscreen_noinput.vert.spv");
    std::vector<uint8_t> fs = Utils::TryLoadShaderFile("Shaders/particle_media_raymarch.frag.spv");
    if (vs.empty() || fs.empty())
        return;

    auto mkBinding = [](uint32_t binding, DescriptorType type, bool filterable, const char* name)
    {
        DescriptorBinding b{};
        b.binding = binding;
        b.type = type;
        b.count = 1u;
        b.shaderStages = kShaderStageFragment;
        b.imageFilterableFloat = filterable;
        b.debugName = name;
        return b;
    };

    DescriptorSetLayoutDesc set0{};
    set0.debugName = "ParticleMedia.Set0";
    set0.bindings = {
        mkBinding(0u, DescriptorType::CombinedImageSampler, true, "uDensityAlbedoVolume"),
        mkBinding(1u, DescriptorType::CombinedImageSampler, true, "uSceneDepth"),
        mkBinding(2u, DescriptorType::UniformBuffer, false, "ParticleMediaParams"),
    };
    m_Set0.layout = set0;

    GraphicsPipelineDesc gp{};
    gp.Kind = GraphicsPipelineKind::VertexFragment;
    gp.VertexShader = std::make_shared<const std::vector<uint8_t>>(std::move(vs));
    gp.PixelShader = std::make_shared<const std::vector<uint8_t>>(std::move(fs));
    gp.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
    gp.Rasterization.cullMode = CullModeFlagBits::None;
    gp.DepthStencil.depthTestEnable = false;
    gp.DepthStencil.depthWriteEnable = false;
    // Shader outputs vec4(L, T) where L is in-scattered radiance and T is transmittance.
    ColorBlendAttachmentState blend{};
    blend.blendEnable = true;
    blend.srcColorBlendFactor = BlendFactor::One;
    blend.dstColorBlendFactor = BlendFactor::SrcAlpha;
    blend.colorBlendOp = BlendOp::Add;
    blend.srcAlphaBlendFactor = BlendFactor::Zero;
    blend.dstAlphaBlendFactor = BlendFactor::One;
    blend.alphaBlendOp = BlendOp::Add;
    gp.ColorBlend.attachments = {blend};
    gp.DebugName = "ParticleMedia";
    m_Pipeline = device->InternGraphicsPipeline(std::move(gp));

    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("ParticleMedia.LinearClamp"));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("ParticleMedia.PointClamp"));
}

void ParticleMediaNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* dev = instance.GetRenderServices().GetDevice())
        EnsureResources(dev);
}

void ParticleMediaNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    if (!m_Enabled)
        return;
    if (m_Grid.TotalDensity() <= 1.0e-6f &&
        ahead.Services.GetWorldParticleMediaStamps(ahead.View.worldId).empty())
    {
        return;
    }
    const ParticleMediaParams& mp = m_Grid.Params();
    if (mp.ResX < 2u || mp.ResY < 2u || mp.ResZ < 2u)
        return;
    if (!ahead.Services.Views().FindCameraData(ahead.View.cameraId))
        return;
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    EnsureResources(device);
    if (m_Pipeline.IsValid())
    {
        if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputKey))
            device->RequestGraphicsPipeline(m_Pipeline, *key);
    }
}

void ParticleMediaNode::DeclareForView(ViewDeclare& d)
{
    if (auto* gf = d.Services.GetFeature<GroundFogFeature>(); gf && gf->HasWorldData(d.View.worldId))
    {
        IDevice* dev = d.Services.GetDevice();
        const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
        RenderGraph::RGTexture fogDepth = d.ResolveTexture(Names::View::DepthResolved);
        if (!fogDepth.IsValid())
            fogDepth = d.ResolveTexture(Names::View::DepthResolvedPostOcean);
        const RenderGraph::RGTexture target = d.ResolveTexture(m_OutputKey);
        if (dev && cam && fogDepth.IsValid() && target.IsValid())
        {
            const auto& td = d.Frame.Graph().ResourceDesc(target.Id);
            if (td.Width > 0u && td.Height > 0u)
            {
                Mathematics::Vector3 sunDir{0.4f, 0.8f, 0.4f};
                if (const ExtractedLight* sun = SelectPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
                    sunDir = Mathematics::Vector3{-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]}
                                 .NormalizeOr(sunDir);
                const Mathematics::Vector3 camPos{cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z};
                WdfViewClipmapRG fogWdf{};
                if (auto* wdf = d.Services.GetFeature<WorldDistanceFieldFeature>(); wdf && wdf->HasWorldData(d.View.worldId))
                    fogWdf = wdf->EnsureViewClipmap(d.Frame, *dev, d.View.worldId, static_cast<uint32_t>(d.View.id),
                                                    camPos, 48.0f);
                gf->DeclareFrame(d.Frame, *dev, d.View.worldId, static_cast<uint32_t>(d.View.id), camPos,
                                 Mathematics::Inverse(cam->viewProj), sunDir, fogDepth, td.Width, td.Height,
                                 1.0f / 60.0f, nullptr, fogWdf.IsValid() ? &fogWdf : nullptr);
            }
        }
    }

    if (!m_Enabled || !m_Pipeline.IsValid() || !m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
        return;

    const auto worldStamps = d.Services.GetWorldParticleMediaStamps(d.View.worldId);
    if (!worldStamps.empty())
    {
        Rendering::ParticleMediaParams params = m_Grid.Params();
        const float r0 = std::max(worldStamps[0].RadiusMeters, 0.25f);
        Mathematics::Vector3 bMin = worldStamps[0].PositionWS - Mathematics::Vector3{r0, r0, r0};
        Mathematics::Vector3 bMax = worldStamps[0].PositionWS + Mathematics::Vector3{r0, r0, r0};
        for (size_t i = 1; i < worldStamps.size(); ++i)
        {
            const float ri = std::max(worldStamps[i].RadiusMeters, 0.25f);
            bMin.x = std::min(bMin.x, worldStamps[i].PositionWS.x - ri);
            bMin.y = std::min(bMin.y, worldStamps[i].PositionWS.y - ri);
            bMin.z = std::min(bMin.z, worldStamps[i].PositionWS.z - ri);
            bMax.x = std::max(bMax.x, worldStamps[i].PositionWS.x + ri);
            bMax.y = std::max(bMax.y, worldStamps[i].PositionWS.y + ri);
            bMax.z = std::max(bMax.z, worldStamps[i].PositionWS.z + ri);
        }
        params.BoundsMin = bMin - Mathematics::Vector3{0.25f, 0.25f, 0.25f};
        params.BoundsMax = bMax + Mathematics::Vector3{0.25f, 0.25f, 0.25f};
        m_Grid.Configure(params);
        for (const auto& stamp : worldStamps)
        {
            m_Grid.SplatParticle(stamp.PositionWS, stamp.RadiusMeters, stamp.Density,
                                 stamp.ScatteringAlbedo, stamp.TemperatureKelvin);
        }
        m_UsedWorldStamps = true;
    }
    else if (m_UsedWorldStamps)
    {
        m_Grid.Clear();
        m_UsedWorldStamps = false;
    }

    if (m_Grid.TotalDensity() <= 1.0e-6f)
        return;

    const ParticleMediaParams& mp = m_Grid.Params();
    if (mp.ResX < 2u || mp.ResY < 2u || mp.ResZ < 2u)
        return;

    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    const RenderGraph::RGTexture target = d.ResolveTexture(m_OutputKey);
    RenderGraph::RGTexture depth = d.ResolveTexture(Names::View::DepthResolved);
    if (!depth.IsValid())
        depth = d.ResolveTexture(Names::View::DepthResolvedPostOcean);
    if (!cam || !target.IsValid() || !depth.IsValid())
        return;

    const auto& td = d.Frame.Graph().ResourceDesc(target.Id);
    if (td.Width == 0u || td.Height == 0u)
        return;

    // Pack voxel densities + scattering albedo into RGBA16F 3D texture via RGUploadRing.
    const size_t voxelCount = static_cast<size_t>(mp.ResX) * mp.ResY * mp.ResZ;
    const size_t rowPitch = static_cast<size_t>(mp.ResX) * sizeof(uint64_t);
    const size_t slicePitch = rowPitch * static_cast<size_t>(mp.ResY);
    const auto volUpload = d.Frame.AllocUpload(voxelCount * sizeof(uint64_t), 16u);
    if (!volUpload.Valid())
        return;

    auto* dst = static_cast<uint64_t*>(volUpload.Ptr);
    const auto& densities = m_Grid.DensityVoxels();
    const auto& weightedAlbedo = m_Grid.WeightedAlbedoVoxels();
    for (size_t i = 0; i < voxelCount; ++i)
    {
        const float density = densities[i];
        const Mathematics::Vector3 alb =
            density > 1.0e-5f ? weightedAlbedo[i] * (1.0f / density) : Mathematics::Vector3{1.0f, 1.0f, 1.0f};
        dst[i] = glm::packHalf4x16(glm::vec4(alb.x, alb.y, alb.z, density));
    }

    TextureDesc volDesc{};
    volDesc.width = mp.ResX;
    volDesc.height = mp.ResY;
    volDesc.depth = mp.ResZ;
    volDesc.mipLevels = 1u;
    volDesc.arrayLayers = 1u;
    volDesc.sampleCount = 1u;
    volDesc.flags = TextureCreateFlags::Volume;
    volDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    volDesc.usage =
        static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    volDesc.debugName = "ParticleMedia.Volume3D";
    const auto volumeTex = d.Frame.CreateTexture(d.PassName("ParticleMediaVolume").c_str(), volDesc);
    if (!volumeTex.IsValid())
        return;

    d.Frame.AddPass(
        d.PassName("ParticleMediaUpload").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p) { p.Write(volumeTex, RenderGraph::RGTextureWrite::CopyDst); },
        [volUpload, volumeTex, mp, rowPitch, slicePitch](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->CopyBufferToTextureSubresource(
                volUpload.Buffer, ctx.GetTexture(volumeTex), 0u, 0u, mp.ResX, mp.ResY, volUpload.Offset,
                rowPitch, mp.ResZ, slicePitch, 0u, 0u, ResourceState::CopyDest);
        });

    Mathematics::Vector3 dirToLight{0.4f, 0.8f, 0.4f};
    Mathematics::Vector3 lightColor{1.0f, 0.96f, 0.90f};
    if (const ExtractedLight* sun = SelectPrimaryDirectional(d.Services.GetWorldLights(d.View.worldId)))
    {
        dirToLight = Mathematics::Vector3{-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]}
                         .NormalizeOr(dirToLight);
        lightColor =
            Mathematics::Vector3{sun->color[0], sun->color[1], sun->color[2]} * sun->intensity;
    }

    const auto paramsUpload = d.Frame.AllocUpload(sizeof(ParticleMediaParamsUBO), 256u);
    if (!paramsUpload.Valid())
        return;

    auto* pc = static_cast<ParticleMediaParamsUBO*>(paramsUpload.Ptr);
    pc->InvViewProj = Mathematics::Inverse(cam->viewProjRel);
    pc->CameraPosMaxDist =
        Mathematics::Vector4{cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z, 250.0f};
    pc->BoundsMinExt =
        Mathematics::Vector4{mp.BoundsMin.x, mp.BoundsMin.y, mp.BoundsMin.z, mp.ExtinctionCoeff};
    pc->BoundsMaxScat =
        Mathematics::Vector4{mp.BoundsMax.x, mp.BoundsMax.y, mp.BoundsMax.z, mp.ScatteringAlbedo};
    pc->DirToLightG =
        Mathematics::Vector4{dirToLight.x, dirToLight.y, dirToLight.z, mp.HenyeyGreensteinG};
    pc->LightColorSteps = Mathematics::Vector4{lightColor.x, lightColor.y, lightColor.z,
                                               static_cast<float>(mp.RaymarchSteps)};

    const GraphicsPipelineId pipeId = m_Pipeline;
    const DescriptorSetDesc set0Desc = m_Set0;
    const SamplerHandle linearSampler = m_LinearSampler;
    const SamplerHandle pointSampler = m_PointSampler;
    const uint32_t width = td.Width;
    const uint32_t height = td.Height;

    d.Frame.AddPass(
        d.PassName("ParticleMediaRaymarch").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipeId);
            p.Read(volumeTex, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.AttachColor(0u, target,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
        },
        [volumeTex, depth, pipeId, set0Desc, linearSampler, pointSampler, width, height, paramsUpload](
            RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
            if (!pipe.IsValid())
                return;
            auto ds = dev->CreateDescriptorSet(set0Desc);
            if (!ds.IsValid())
                return;
            const auto volHandle = ctx.GetTexture(volumeTex);
            const auto depthHandle = ctx.GetTexture(depth);
            if (!volHandle.IsValid() || !depthHandle.IsValid())
                return;
            dev->UpdateCombinedImageSamplers(ds, 0u, std::vector<Rendering::TextureHandle>{volHandle},
                                             std::vector<Rendering::SamplerHandle>{linearSampler});
            dev->UpdateCombinedImageSamplers(ds, 1u, std::vector<Rendering::TextureHandle>{depthHandle},
                                             std::vector<Rendering::SamplerHandle>{pointSampler});
            dev->UpdateBufferBinding(ds, 2u, paramsUpload.Buffer, paramsUpload.Offset,
                                     sizeof(ParticleMediaParamsUBO));
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            cl->SetScissor(0, 0, width, height);
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Draw(3u, 1u);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
