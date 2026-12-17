#include "Engine/Rendering/SubsurfaceScatteringFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

SubsurfaceScatteringFeature::SubsurfaceScatteringFeature() = default;
SubsurfaceScatteringFeature::~SubsurfaceScatteringFeature() = default;

void SubsurfaceScatteringFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void SubsurfaceScatteringFeature::ResetCachedResources()
{
    m_ShaderLoaded = false;
    m_LoadAttempted = false;
    m_Meta.reset();
    m_Set0Layout = {};
    m_Pipeline = {};
    m_PointSampler = {};
}

bool SubsurfaceScatteringFeature::EnsureResources(IDevice& device)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    if (m_ShaderLoaded)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg("Shaders/ssss_blur.shaderpkg", device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("SubsurfaceScatteringFeature: failed to load ssss_blur.shaderpkg: {}", error);
        return false;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
    {
        Logger::Log::Warning("SubsurfaceScatteringFeature: ssss_blur.shaderpkg has no compute stage");
        return false;
    }

    m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "SSSS_Blur";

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

    std::string applyError;
    MaterialHelper::ApplyShaderMetaToComputeDesc(
        device, *m_Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &applyError);
    m_Pipeline = device.InternComputePipeline(std::move(desc));
    m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("SSSS.PointClamp"));

    m_ShaderLoaded = m_Pipeline.IsValid() && m_PointSampler.IsValid();
    return m_ShaderLoaded;
}

void SubsurfaceScatteringFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    if (m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
}

RenderGraph::RGTexture SubsurfaceScatteringFeature::DeclareSeparablePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture sceneColor,
    RenderGraph::RGTexture depth,
    RenderGraph::RGTexture sssMask,
    uint32_t width,
    uint32_t height,
    float projScaleX,
    float projScaleY,
    float nearPlane,
    float farPlane,
    const SubsurfaceScatteringSettings& settings,
    RenderGraph::RGTexture explicitOutput)
{
    if (!settings.Enabled || width == 0u || height == 0u || !sceneColor.IsValid() || !depth.IsValid())
        return sceneColor;
    if (!EnsureResources(device))
        return sceneColor;

    TextureDesc interDesc{};
    interDesc.width = width;
    interDesc.height = height;
    interDesc.mipLevels = 1u;
    interDesc.arrayLayers = 1u;
    interDesc.sampleCount = 1u;
    interDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    interDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                            TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    interDesc.debugName = "SSSS.Horizontal";

    const RenderGraph::RGTexture horizontal = frame.CreateTexture("SSSS.Horizontal", interDesc);
    const RenderGraph::RGTexture output =
        explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("SSSS.Output", interDesc);

    const bool hasMask = sssMask.IsValid();
    RenderGraph::RGTexture effectiveMask = sssMask;
    if (!hasMask)
    {
        RenderGraph::RGClearValue whiteClear{};
        whiteClear.Color = ColorLinear{1.0f, 1.0f, 1.0f, 1.0f};
        effectiveMask = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
            frame, "SSSS.FullMask", TextureFormat::RGBA8_UNORM, whiteClear);
    }
    const uint32_t halfTaps = std::clamp(settings.HalfKernelTaps, 2u, 12u);
    const SubsurfaceProfile& p = settings.Profile;
    const float mfpR = p.MeanFreePathMeters[0];
    const float mfpG = p.MeanFreePathMeters[1];
    const float mfpB = p.MeanFreePathMeters[2];
    const float scatterScale = std::max(0.01f, p.ScatterScale);
    const float depthFalloff = std::max(0.0f, p.DepthFalloff);
    const float maxDepthDelta = std::max(1e-4f, p.MaxDepthDeltaMeters);
    const float maxRadiusPx = std::max(1.0f, p.MaxScreenRadiusPixels);
    const float safeNear = std::max(1e-4f, nearPlane);
    const float safeFar = farPlane;
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    auto declareAxisPass = [&](const char* passName, uint32_t axis, RenderGraph::RGTexture inColor,
                               RenderGraph::RGTexture outColor, float projScale)
    {
        frame.AddComputePass(
            passName, PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Pipeline);
                builder.Read(inColor, RenderGraph::RGTextureRead::Sampled);
                builder.Read(depth, RenderGraph::RGTextureRead::Sampled);
                builder.Read(effectiveMask, RenderGraph::RGTextureRead::Sampled);
                builder.Write(outColor, RenderGraph::RGTextureWrite::Storage);
            },
            [this, inColor, depth, effectiveMask, outColor, hasMask, width, height, axis, halfTaps, mfpR, mfpG, mfpB,
             scatterScale, projScale, safeNear, safeFar, depthFalloff, maxDepthDelta, maxRadiusPx, groupsX,
             groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* ctxDevice = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!ctxDevice || !cl || !m_Meta || !m_Pipeline.IsValid())
                    return;

                const TextureHandle inTex = ctx.GetTexture(inColor);
                const TextureHandle depthTex = ctx.GetTexture(depth);
                const TextureHandle maskTex = ctx.GetTexture(effectiveMask);
                const TextureHandle outTex = ctx.GetTexture(outColor);
                if (!inTex.IsValid() || !depthTex.IsValid() || !maskTex.IsValid() || !outTex.IsValid())
                    return;

                DescriptorSetDesc dsDesc{};
                dsDesc.layout = m_Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "SSSS.Blur.Set0";
                const DescriptorSetHandle ds = ctxDevice->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter writer(ctxDevice, ds, *m_Meta, 0u);
                writer.AddCombinedImageSampler("uSceneColor", inTex, m_PointSampler);
                writer.AddCombinedImageSampler("uDepth", depthTex, m_PointSampler);
                writer.AddCombinedImageSampler("uSubsurfaceMask", maskTex, m_PointSampler);
                writer.Flush();

                Pipeline::Nodes::Detail::BindStorageImageByName(ctxDevice, ds, *m_Meta, "uOutColor", outTex);

                const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_Pipeline);
                if (!pipeline.IsValid())
                    return;

                cl->SetPipeline(pipeline);
                if (!m_Meta->PushConstants.empty())
                {
                    NamedPushConstantWriter pc(*m_Meta, m_Meta->PushConstants[0].Name);
                    if (pc.IsValid())
                    {
                        pc.Add("width", width);
                        pc.Add("height", height);
                        pc.Add("axis", axis);
                        pc.Add("halfTaps", halfTaps);
                        pc.Add("mfpR", mfpR);
                        pc.Add("mfpG", mfpG);
                        pc.Add("mfpB", mfpB);
                        pc.Add("scatterScale", scatterScale);
                        pc.Add("projScale", std::max(0.01f, projScale));
                        pc.Add("nearPlane", safeNear);
                        pc.Add("farPlane", safeFar);
                        pc.Add("depthFalloff", depthFalloff);
                        pc.Add("maxDepthDelta", maxDepthDelta);
                        pc.Add("maxRadiusPx", maxRadiusPx);
                        pc.Add("hasMask", hasMask ? 1u : 0u);
                        pc.Add("_pad0", 0u);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipeline);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
    };

    declareAxisPass("SSSS.BlurH", 0u, sceneColor, horizontal, projScaleX);
    declareAxisPass("SSSS.BlurV", 1u, horizontal, output, projScaleY);
    return output;
}

} // namespace GameEngine::Engine::Renderer
