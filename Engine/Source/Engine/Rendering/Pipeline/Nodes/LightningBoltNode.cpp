#include "Engine/Rendering/Pipeline/Nodes/LightningBoltNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Weather/LightningFeature.h"
#include "Logger/Logger.h"
#include "Mathematics/Vector3.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
struct LightningPushConstants
{
    Mathematics::Vector3 colorTint{0.78f, 0.88f, 1.0f};
    float flashBrightness = 1.0f;
};
static_assert(sizeof(LightningPushConstants) == 16);
} // namespace

bool LightningBoltNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_OutputRef = "VolumetricClouds";
    m_DepthRef = Names::View::DepthResolved;
    m_ViewParamsRef = Names::Res::ViewParams;
    m_ExposureRef = Names::Res::ExposureHistory;

    if (!nodeJson.empty())
    {
        try
        {
            const auto j = nlohmann::json::parse(nodeJson);
            if (!j.is_object())
            {
                if (outError)
                    *outError = "LightningBolt node JSON must be an object";
                return false;
            }
            if (j.contains("output") && j["output"].is_string())
                m_OutputRef = j["output"].get<std::string>();
            if (j.contains("depth") && j["depth"].is_string())
                m_DepthRef = j["depth"].get<std::string>();
            if (j.contains("viewParams") && j["viewParams"].is_string())
                m_ViewParamsRef = j["viewParams"].get<std::string>();
            if (j.contains("exposure") && j["exposure"].is_string())
                m_ExposureRef = j["exposure"].get<std::string>();
        }
        catch (const std::exception& ex)
        {
            if (outError)
                *outError = std::string("LightningBolt node JSON parse failed: ") + ex.what();
            return false;
        }
    }
    return true;
}

LightningBoltNode::~LightningBoltNode()
{
    if (m_PipelineDevice && m_DepthSampler.IsValid())
        m_PipelineDevice->DestroySampler(m_DepthSampler);
}

bool LightningBoltNode::EnsurePipeline(IDevice& device)
{
    if (m_PipelineDevice != &device)
    {
        if (m_PipelineDevice && m_DepthSampler.IsValid())
            m_PipelineDevice->DestroySampler(m_DepthSampler);
        m_PipelineDevice = &device;
        m_PipelineId = {};
        m_DepthSampler = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
    }
    if (m_PipelineAttempted)
        return m_PipelineReady;
    m_PipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/lightning_bolt.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("LightningBoltNode: failed to load Shaders/lightning_bolt.shaderpkg: {}", err);
        return false;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() || itFs == pkg.stageBytes.end() ||
        itFs->second.empty())
    {
        Logger::Log::Warning("LightningBoltNode: lightning_bolt.shaderpkg missing vs or fs stage");
        return false;
    }

    m_Set0Layout = {};
    m_Set0Layout.bindings = {
        {0u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},
        {1u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex},
        {2u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},
    };
    m_Set0Layout.bindings[0].storageReadOnly = true;
    m_Set0Layout.bindings[2].storageReadOnly = true;
    m_Set0Layout.bindings[3].imageFilterableFloat = true;
    m_Set0Layout.debugName = "LightningBolt.Set0";

    m_Set0Desc = {};
    m_Set0Desc.layout = m_Set0Layout;
    m_Set0Desc.transient = true;
    m_Set0Desc.debugName = "LightningBolt.Set0.DS";

    if (!m_DepthSampler.IsValid())
        m_DepthSampler = device.CreateSampler(SamplerDesc::PointClamp("LightningBolt.DepthPointClamp"));

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(m_Set0Layout);
    pipe.pushConstantSize = sizeof(LightningPushConstants);
    pipe.pushConstantStagesMask = kShaderStageVertex | kShaderStageFragment;
    pipe.rasterizationSamples = 1;
    pipe.EnableDepthTest(false);
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::One, BlendFactor::One);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "LightningBolt_Pipe";

    m_PipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PipelineReady = m_PipelineId.IsValid() && m_DepthSampler.IsValid();
    return m_PipelineReady;
}

void LightningBoltNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    const ActiveWorldLightningGpu state =
        LightningFeature::Get().PackActiveSegmentsForGpu(ahead.View.worldId, {});
    if (!state.Flash.Active || state.Segments.empty())
        return;
    if (!EnsurePipeline(*device))
        return;
    if (std::optional<PipelineFormatKey> key = ahead.SingleColorTargetKey(m_OutputRef))
    {
        key->RasterizationSamples = 1;
        device->RequestGraphicsPipeline(m_PipelineId, *key);
    }
}

void LightningBoltNode::DeclareForView(ViewDeclare& d)
{
    auto& rs = d.Services;
    IDevice* device = rs.GetDevice();
    if (!device)
        return;

    const CameraData* camera = rs.Views().FindCameraData(d.View.cameraId);
    const Mathematics::Vector3 originOffset =
        camera ? SectorToWorld(CameraRenderOriginSector(*camera)) : Mathematics::Vector3{};
    const ActiveWorldLightningGpu lightning =
        LightningFeature::Get().PackActiveSegmentsForGpu(d.View.worldId, originOffset);
    if (!lightning.Flash.Active || lightning.Segments.empty())
        return;

    const RenderGraph::RGTexture outputTex = d.ResolveTexture(m_OutputRef);
    const RenderGraph::RGTexture depthTex = d.ResolveTexture(m_DepthRef);
    const PipelineBufferBindingRG viewParams = d.ResolveBuffer(m_ViewParamsRef);
    const PipelineBufferBindingRG exposure = d.ResolveBuffer(m_ExposureRef);
    if (!outputTex.IsValid() || !depthTex.IsValid() || !viewParams.IsValid() || !exposure.IsValid() ||
        !EnsurePipeline(*device) || !m_DepthSampler.IsValid())
        return;

    const uint64_t segmentBytes =
        static_cast<uint64_t>(lightning.Segments.size()) * sizeof(LightningSegmentGPU);
    const auto segUpload = d.Frame.AllocUpload(segmentBytes, 16u);
    if (!segUpload.Ptr)
        return;
    std::memcpy(segUpload.Ptr, lightning.Segments.data(), segmentBytes);

    LightningPushConstants pc{};
    pc.colorTint[0] = 0.78f;
    pc.colorTint[1] = 0.88f;
    pc.colorTint[2] = 1.0f;
    pc.flashBrightness = std::max(1.0f, lightning.Flash.IlluminanceLux * 0.05f);

    const uint32_t instanceCount = static_cast<uint32_t>(lightning.Segments.size());
    const std::string passName = m_Id.empty() ? "LightningBolt" : m_Id;
    d.Frame.AddPass(
        passName.c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_PipelineId);
            RenderGraph::RGAttachmentOps colorOps{};
            colorOps.Load = RenderGraph::RGLoadOp::Load;
            colorOps.Store = RenderGraph::RGStoreOp::Store;
            p.AttachColor(0u, outputTex, colorOps);

            // View.DepthResolved is R32_FLOAT (UnorderedAccess|ShaderResource), not DepthStencil;
            // sample it in the fragment shader to stay valid for both RG usage and MSAA depth.
            p.Read(depthTex, RenderGraph::RGTextureRead::Sampled);

            if (viewParams.Graph.IsValid())
                p.Read(viewParams.Graph, RenderGraph::RGBufferRead::Uniform);
            if (exposure.Graph.IsValid())
                p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
        },
        [this, depthTex, segUpload, segmentBytes, viewParams, exposure, pc, instanceCount,
         vpW = d.RenderWidth, vpH = d.RenderHeight](RenderGraph::RGContext& ctx)
        {
            CommandList* cl = ctx.Cmd;
            IDevice* dev = ctx.GetDevice();
            if (!cl || !dev)
                return;
            PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_PipelineId);
            if (!pipe.IsValid())
                return;

            const TextureHandle resolvedDepth = ctx.GetTexture(depthTex);
            if (!resolvedDepth.IsValid())
                return;

            DescriptorSetHandle ds = dev->CreateDescriptorSet(m_Set0Desc);
            dev->UpdateStorageBufferBinding(ds, 0u, segUpload.Buffer, segUpload.Offset, segmentBytes);
            dev->UpdateBufferBinding(ds, 1u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
            dev->UpdateStorageBufferBinding(ds, 2u, exposure.Buffer, exposure.Offset, exposure.Size);
            dev->UpdateCombinedImageSamplers(ds, 3u, std::vector<TextureHandle>{resolvedDepth},
                                             std::vector<SamplerHandle>{m_DepthSampler});

            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, static_cast<int32_t>(vpW), static_cast<int32_t>(vpH));
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->SetPushConstants(pc);
            cl->Draw(6u, instanceCount);
        });
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
