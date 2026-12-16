#include "Engine/Rendering/Pipeline/Features/ReactiveMaskFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

ReactiveMaskFeature::ReactiveMaskFeature() = default;
ReactiveMaskFeature::~ReactiveMaskFeature() = default;

void ReactiveMaskFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void ReactiveMaskFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_Pipeline = {};
    m_Meta.reset();
    m_Set0Layout = {};
    m_PointSampler = {};
}

bool ReactiveMaskFeature::EnsureResources(IDevice& device)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    if (m_ShadersReady)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg("Shaders/reactive_mask_generate.shaderpkg", device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("ReactiveMaskFeature: failed to load reactive_mask_generate.shaderpkg: {}", error);
        return false;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
        return false;

    m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "NextGen_ReactiveMaskGenerate";
    auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
    {
        if (setIndex != 0u)
            return;
        for (auto& binding : layout.bindings)
        {
            if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                binding.imageFilterableFloat = true;
        }
        m_Set0Layout = layout;
    };
    if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
            device, *m_Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
    {
        Logger::Log::Warning("ReactiveMaskFeature: layout failed: {}", error);
        return false;
    }

    m_Pipeline = device.InternComputePipeline(std::move(desc));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("ReactiveMask.PointClamp"));

    m_ShadersReady = m_Pipeline.IsValid() && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void ReactiveMaskFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    if (m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
}

RenderGraph::RGTexture ReactiveMaskFeature::DeclarePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const ReactiveMaskInputs& inputs,
    RenderGraph::RGTexture explicitOutput)
{
    if (inputs.Width == 0u || inputs.Height == 0u || !inputs.CurrentColor.IsValid())
        return {};
    if (!EnsureResources(device))
        return {};

    TextureDesc outDesc{};
    outDesc.width = inputs.Width;
    outDesc.height = inputs.Height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R8_UNORM);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc);
    outDesc.debugName = "View.ReactiveMask";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("View.ReactiveMask", outDesc);
    if (!outTex.IsValid())
        return {};

    RenderGraph::RGTexture fallbackZero{};
    auto getFallback = [&]()
    {
        if (!fallbackZero.IsValid())
        {
            fallbackZero = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "ReactiveMask.Fallback", TextureFormat::R16G16B16A16_FLOAT);
        }
        return fallbackZero;
    };

    const bool hasOpaque = inputs.OpaqueColor.IsValid();
    const bool hasMotion = inputs.MotionVectors.IsValid();
    const RenderGraph::RGTexture currentColor = inputs.CurrentColor;
    const RenderGraph::RGTexture opaqueColor = hasOpaque ? inputs.OpaqueColor : getFallback();
    const RenderGraph::RGTexture motionVectors = hasMotion ? inputs.MotionVectors : getFallback();
    const RenderGraph::RGTexture depth = inputs.Depth.IsValid() ? inputs.Depth : getFallback();
    const uint32_t groupsX = (inputs.Width + 7u) / 8u;
    const uint32_t groupsY = (inputs.Height + 7u) / 8u;

    frame.AddComputePass(
        "NextGen.ReactiveMask", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Pipeline);
            builder.Read(currentColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(opaqueColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(motionVectors, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depth, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, currentColor, opaqueColor, motionVectors, depth, outTex, inputs, hasOpaque, hasMotion, groupsX,
         groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl || !m_Meta)
                return;
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.ReactiveMask.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *m_Meta, 0u);
            wd.AddCombinedImageSampler("uCurrentColor", ctx.GetTexture(currentColor), m_PointSampler);
            wd.AddCombinedImageSampler("uOpaqueColor", ctx.GetTexture(opaqueColor), m_PointSampler);
            wd.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(motionVectors), m_PointSampler);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_Meta, "oReactiveMask", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (!m_Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*m_Meta, m_Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("screenSize", glm::uvec2(inputs.Width, inputs.Height));
                    pc.Add("motionScale", inputs.MotionScale);
                    pc.Add("transWeight", inputs.TransWeight);
                    pc.Add("emissiveThreshold", inputs.EmissiveThreshold);
                    pc.Add("emissiveScale", inputs.EmissiveScale);
                    pc.Add("hasOpaque", hasOpaque ? 1u : 0u);
                    pc.Add("hasMotion", hasMotion ? 1u : 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return outTex;
}

} // namespace GameEngine::Engine::Renderer
