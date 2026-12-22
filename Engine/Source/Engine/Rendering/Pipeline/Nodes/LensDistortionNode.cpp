#include "Engine/Rendering/Pipeline/Nodes/LensDistortionNode.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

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
    uint32_t FisheyeEnabled = 0u;
    uint32_t FisheyeModel = 0u;
    float FisheyeStrength = 0.0f;
    uint32_t FisheyeCircular = 0u;
    float Pad0 = 0.0f;
    float Pad1 = 0.0f;
};
static_assert(sizeof(LensDistortionPushConstantsCPU) == 64, "Must match LensDistortionPC in lens_distortion.frag");

bool HasNonTrivialDistortion(const LensDistortionParams& p)
{
    return HasActiveOpticsDistortion(p);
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
        m_Params.FisheyeEnabled = j.value("fisheyeEnabled", false);
        m_Params.FisheyeModel = static_cast<FisheyeProjection>(
            std::min<uint32_t>(j.value("fisheyeModel", 0u), static_cast<uint32_t>(FisheyeProjection::Orthographic)));
        m_Params.FisheyeStrength = Math::Clamp01(j.value("fisheyeStrength", 1.0f));
        m_Params.FisheyeCircular = j.value("fisheyeCircular", false);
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
    if (!device)
        return;
    if (m_Device != device)
    {
        m_Device = device;
        m_Pipeline = {};
        m_Sampler = {};
        m_LoadAttempted = false;
    }
    if (m_LoadAttempted)
        return;
    m_LoadAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/lens_distortion.shaderpkg", device->PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("LensDistortionNode: failed to load Shaders/lens_distortion.shaderpkg: {}", err);
        return;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
    {
        return;
    }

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

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "LensDistortion_Pipe";
    m_Pipeline = PipelineDescTranslator::InternGraphics(*device, pipe);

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
        camLens && HasActiveOpticsDistortion(*camLens))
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
    pc.Enabled = activeParams.Enabled ? 1u : 0u;
    pc.FisheyeEnabled = activeParams.FisheyeEnabled ? 1u : 0u;
    pc.FisheyeModel = static_cast<uint32_t>(activeParams.FisheyeModel);
    pc.FisheyeStrength = Math::Clamp01(activeParams.FisheyeStrength);
    pc.FisheyeCircular = activeParams.FisheyeCircular ? 1u : 0u;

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
        camLens && HasActiveOpticsDistortion(*camLens))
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
