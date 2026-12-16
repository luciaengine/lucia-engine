#include "Engine/Rendering/Pipeline/Nodes/LensDistortionNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct LensDistortionPushConstantsCPU
{
    float K1 = 0.0f;
    float K2 = 0.0f;
    float K3 = 0.0f;
    float P1 = 0.0f;
    float P2 = 0.0f;
    float PrincipalOffsetX = 0.0f;
    float PrincipalOffsetY = 0.0f;
    float AspectRatio = 16.0f / 9.0f;
    float TanHalfFovY = 0.57735027f;
    uint32_t Enabled = 0u;
};
static_assert(sizeof(LensDistortionPushConstantsCPU) == 40, "Must match LensDistortionPC in lens_distortion.frag");

bool HasNonTrivialDistortion(const LensDistortionParams& p)
{
    return p.Enabled &&
           (p.K1 != 0.0f || p.K2 != 0.0f || p.K3 != 0.0f || p.P1 != 0.0f || p.P2 != 0.0f ||
            p.PrincipalOffsetX != 0.0f || p.PrincipalOffsetY != 0.0f);
}

} // namespace

LensDistortionNode::~LensDistortionNode()
{
    if (m_Device && m_Sampler.IsValid())
        m_Device->DestroySampler(m_Sampler);
}

bool LensDistortionNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (!j.is_object())
            return true;
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        m_Params.Enabled = j.value("enabled", false);
        m_Params.K1 = j.value("k1", 0.0f);
        m_Params.K2 = j.value("k2", 0.0f);
        m_Params.K3 = j.value("k3", 0.0f);
        m_Params.P1 = j.value("p1", 0.0f);
        m_Params.P2 = j.value("p2", 0.0f);
        m_Params.PrincipalOffsetX = j.value("principalOffsetX", 0.0f);
        m_Params.PrincipalOffsetY = j.value("principalOffsetY", 0.0f);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid LensDistortion settings: ") + e.what();
        return false;
    }
    return true;
}

void LensDistortionNode::EnsureResources(IDevice* device)
{
    if (!device || m_LoadAttempted)
        return;
    m_LoadAttempted = true;
    m_Device = device;

    if (device->PreferredShaderSource() != ShaderSourceKind::SpirV)
        return;

    std::vector<uint8_t> vs = Utils::TryLoadShaderFile("Shaders/fullscreen_noinput.vert.spv");
    std::vector<uint8_t> fs = Utils::TryLoadShaderFile("Shaders/lens_distortion.frag.spv");
    if (vs.empty() || fs.empty())
        return;

    DescriptorSetLayoutDesc set0{};
    set0.debugName = "LensDistortion.Set0";
    DescriptorBinding sceneTex{};
    sceneTex.binding = 0u;
    sceneTex.type = DescriptorType::CombinedImageSampler;
    sceneTex.count = 1u;
    sceneTex.shaderStages = kShaderStageFragment;
    sceneTex.imageFilterableFloat = true;
    sceneTex.debugName = "uSceneColor";
    set0.bindings = {sceneTex};
    m_Set0.layout = set0;

    GraphicsPipelineDesc gd{};
    gd.Kind = GraphicsPipelineKind::VertexFragment;
    gd.VertexShader = std::make_shared<const std::vector<uint8_t>>(std::move(vs));
    gd.PixelShader = std::make_shared<const std::vector<uint8_t>>(std::move(fs));
    gd.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(set0));
    gd.Rasterization.cullMode = CullModeFlagBits::None;
    gd.DepthStencil.depthTestEnable = false;
    gd.DepthStencil.depthWriteEnable = false;
    gd.PushConstants.Size = sizeof(LensDistortionPushConstantsCPU);
    gd.PushConstants.StageMask = kShaderStageFragment;
    gd.DebugName = "LensDistortion";
    m_Pipeline = device->InternGraphicsPipeline(std::move(gd));

    if (!m_Sampler.IsValid())
        m_Sampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("LensDistortion.LinearClamp"));
}

void LensDistortionNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext&)
{
    if (auto* dev = instance.GetRenderServices().GetDevice())
        EnsureResources(dev);
}

void LensDistortionNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    LensDistortionParams activeParams = m_Params;
    if (const auto* camLens = d.Services.Views().FindCameraLensDistortion(d.View.cameraId);
        camLens && camLens->Enabled)
    {
        activeParams = *camLens;
    }

    if (!HasNonTrivialDistortion(activeParams) || !m_Pipeline.IsValid() || !m_Sampler.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    if (!output.IsValid() || output.Id == source.Id)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& outDesc = d.Frame.Graph().ResourceDesc(output.Id);
    const uint32_t width = outDesc.Width;
    const uint32_t height = outDesc.Height;
    if (width == 0u || height == 0u)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    LensDistortionPushConstantsCPU pc{};
    pc.K1 = activeParams.K1;
    pc.K2 = activeParams.K2;
    pc.K3 = activeParams.K3;
    pc.P1 = activeParams.P1;
    pc.P2 = activeParams.P2;
    pc.PrincipalOffsetX = activeParams.PrincipalOffsetX;
    pc.PrincipalOffsetY = activeParams.PrincipalOffsetY;
    pc.AspectRatio = static_cast<float>(width) / static_cast<float>(height);
    pc.TanHalfFovY = m_DefaultTanHalfFovY;
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const float p11 = std::abs(cam->proj[1][1]);
        if (p11 > 1.0e-4f)
            pc.TanHalfFovY = 1.0f / p11;
    }
    pc.Enabled = 1u;

    const GraphicsPipelineId pipeId = m_Pipeline;
    const DescriptorSetDesc set0Desc = m_Set0;
    const SamplerHandle sampler = m_Sampler;

    d.Frame.AddPass(
        d.PassName("LensDistortion").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipeId);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.AttachColor(0u, output,
                          {.Load = RenderGraph::RGLoadOp::DontCare,
                           .Store = RenderGraph::RGStoreOp::Store});
        },
        [source, pipeId, set0Desc, sampler, width, height, pc](RenderGraph::RGContext& ctx)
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
            const auto srcTex = ctx.GetTexture(source);
            if (!srcTex.IsValid())
                return;
            dev->UpdateCombinedImageSamplers(ds, 0u, std::vector<Rendering::TextureHandle>{srcTex},
                                             std::vector<Rendering::SamplerHandle>{sampler});
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
            cl->SetScissor(0, 0, width, height);
            cl->SetPipeline(pipe);
            cl->SetPushConstants(pc);
            cl->BindDescriptorSet(0, ds, pipe);
            cl->Draw(3u, 1u);
        });

    d.PublishTexture(m_OutputKey, output);
}

void LensDistortionNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    LensDistortionParams activeParams = m_Params;
    if (const auto* camLens = ahead.Services.Views().FindCameraLensDistortion(ahead.View.cameraId);
        camLens && camLens->Enabled)
    {
        activeParams = *camLens;
    }
    if (!HasNonTrivialDistortion(activeParams))
        return;
    EnsureResources(device);
    if (!m_Pipeline.IsValid())
        return;
    if (const std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputKey))
        device->RequestGraphicsPipeline(m_Pipeline, *key);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
