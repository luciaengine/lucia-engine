#include "Engine/Rendering/Pipeline/Features/NextGenDebugOverlayFeature.h"

#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <bit>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

NextGenDebugOverlayFeature::NextGenDebugOverlayFeature() = default;
NextGenDebugOverlayFeature::~NextGenDebugOverlayFeature() = default;

void NextGenDebugOverlayFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void NextGenDebugOverlayFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_Pipeline = {};
    m_Meta.reset();
    m_Set0Layout = {};
    m_PointSampler = {};
}

bool NextGenDebugOverlayFeature::EnsureResources(IDevice& device)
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
    if (!LoadShaderPkg("Shaders/nextgen_debug_overlay.shaderpkg", device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("NextGenDebugOverlayFeature: failed to load nextgen_debug_overlay.shaderpkg: {}", error);
        return false;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
        return false;

    m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "NextGen_DebugOverlay";
    auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
    {
        if (setIndex != 0u)
            return;
        for (auto& binding : layout.bindings)
        {
            if ((binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture) &&
                binding.binding != 1u)
            {
                binding.imageFilterableFloat = true;
            }
        }
        m_Set0Layout = layout;
    };
    if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
            device, *m_Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
    {
        Logger::Log::Warning("NextGenDebugOverlayFeature: layout failed: {}", error);
        return false;
    }

    m_Pipeline = device.InternComputePipeline(std::move(desc));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("NextGenDebug.PointClamp"));

    m_ShadersReady = m_Pipeline.IsValid() && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void NextGenDebugOverlayFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    if (m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
}

RenderGraph::RGTexture NextGenDebugOverlayFeature::DeclarePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const NextGenDebugOverlayInputs& inputs,
    RenderGraph::RGTexture explicitOutput)
{
    if (inputs.Width == 0u || inputs.Height == 0u || !inputs.SceneColor.IsValid() ||
        inputs.Mode == Passes::NextGenDebugView::Off)
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    TextureDesc outDesc{};
    outDesc.width = inputs.Width;
    outDesc.height = inputs.Height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc);
    outDesc.debugName = "NextGen.DebugOverlayOut";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("NextGen.DebugOverlayOut", outDesc);
    if (!outTex.IsValid())
        return {};

    const bool hasVrs = inputs.VrsRateImage.IsValid();
    const bool useDepth = inputs.Depth.IsValid();
    const bool hasWorldPos = useDepth || inputs.WorldPosDepth.IsValid();
    const bool hasWorldNormal = inputs.WorldNormalRoughness.IsValid();
    const bool hasReactive = inputs.ReactiveMask.IsValid();
    const bool hasRestir = inputs.RestirDirect.IsValid();
    const bool hasClodVis = inputs.ClusterLodVisBuffer.IsValid() && inputs.ClusterLodVisBufferBytes > 0u;
    const bool hasClodVisible = inputs.ClusterLodVisibleBuffer.IsValid() && inputs.ClusterLodVisibleBufferBytes > 0u;

    const RenderGraph::RGTexture fallbackRgba = (!hasWorldPos || !hasWorldNormal || !hasReactive || !hasRestir)
        ? Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "NextGenDbg.FallbackRgba",
                                                                TextureFormat::R16G16B16A16_FLOAT)
        : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture vrsTex = hasVrs
        ? inputs.VrsRateImage
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "NextGenDbg.FallbackVrs", TextureFormat::R8_UINT);
    const RenderGraph::RGTexture worldPosTex =
        useDepth ? inputs.Depth : (hasWorldPos ? inputs.WorldPosDepth : fallbackRgba);
    const RenderGraph::RGTexture worldNormalTex = hasWorldNormal ? inputs.WorldNormalRoughness : fallbackRgba;
    const RenderGraph::RGTexture reactiveTex = hasReactive ? inputs.ReactiveMask : fallbackRgba;
    const RenderGraph::RGTexture restirTex = hasRestir ? inputs.RestirDirect : fallbackRgba;

    auto unprojUpload = frame.AllocUpload<WorldPosDepthUnprojGPU>();
    if (!unprojUpload.Valid())
        return {};
    unprojUpload.Ptr->InvViewProj = inputs.InvViewProj;
    unprojUpload.Ptr->PrevInvViewProj = inputs.InvViewProj;
    unprojUpload.Ptr->CameraPosAndFlags = Mathematics::Vector4(inputs.CameraPosRel, useDepth ? 1.0f : 0.0f);
    unprojUpload.Ptr->PrevCameraPosAndFlags = Mathematics::Vector4(inputs.CameraPosRel, useDepth ? 1.0f : 0.0f);
    const BufferHandle unprojBuf = unprojUpload.Buffer;
    const uint64_t unprojOffset = unprojUpload.Offset;

    RenderGraph::RGBuffer clodVisBuf = inputs.ClusterLodVisBuffer;
    uint64_t clodVisBytes = inputs.ClusterLodVisBufferBytes;
    if (!hasClodVis)
    {
        BufferDesc bd{};
        bd.size = 64u;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = "NextGenDbg.FallbackVis";
        clodVisBuf = frame.CreateBuffer("NextGenDbg.FallbackVis", bd);
        frame.AddBufferZeroInit(clodVisBuf, "NextGenDbg.ClearFallbackVis");
        clodVisBytes = 64u;
    }

    RenderGraph::RGBuffer clodVisibleBuf = inputs.ClusterLodVisibleBuffer;
    uint64_t clodVisibleBytes = inputs.ClusterLodVisibleBufferBytes;
    if (!hasClodVisible)
    {
        BufferDesc bd{};
        bd.size = 16u;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = "NextGenDbg.FallbackVisible";
        clodVisibleBuf = frame.CreateBuffer("NextGenDbg.FallbackVisible", bd);
        frame.AddBufferZeroInit(clodVisibleBuf, "NextGenDbg.ClearFallbackVisible");
        clodVisibleBytes = 16u;
    }

    const uint32_t availMask = (hasVrs ? 1u : 0u) | (hasWorldPos ? 2u : 0u) | (hasReactive ? 4u : 0u) |
                               (hasClodVis ? 8u : 0u) | (hasRestir ? 16u : 0u) | (hasWorldNormal ? 32u : 0u) |
                               (hasClodVisible ? 64u : 0u);
    const uint32_t modeVal = static_cast<uint32_t>(inputs.Mode);
    const float splitPos = Math::Clamp01(inputs.SplitPosition);
    const float isolatedBits = std::bit_cast<float>(inputs.IsolatedInstance);
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor;
    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    frame.AddComputePass(
        "NextGen.DebugOverlay", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Pipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(vrsTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldPosTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldNormalTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(reactiveTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(restirTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(clodVisBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(clodVisibleBuf, RenderGraph::RGBufferRead::Storage);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, vrsTex, worldPosTex, worldNormalTex, reactiveTex, restirTex, clodVisBuf, clodVisBytes,
         clodVisibleBuf, clodVisibleBytes, unprojBuf, unprojOffset, outTex, width, height, modeVal, availMask,
         splitPos, isolatedBits, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl || !m_Meta)
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.DebugOverlay.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *m_Meta, 0u);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uVrsRate", ctx.GetTexture(vrsTex), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosTex), m_PointSampler);
            wd.AddCombinedImageSampler("uReactiveMask", ctx.GetTexture(reactiveTex), m_PointSampler);
            wd.AddCombinedImageSampler("uRestirDirect", ctx.GetTexture(restirTex), m_PointSampler);
            wd.AddStorageBuffer("uClodVis", ctx.GetBuffer(clodVisBuf), 0u, clodVisBytes);
            wd.AddCombinedImageSampler("uWorldNormalRoughness", ctx.GetTexture(worldNormalTex), m_PointSampler);
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(WorldPosDepthUnprojGPU));
            wd.AddStorageBuffer("uClodVisible", ctx.GetBuffer(clodVisibleBuf), 0u, clodVisibleBytes);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_Meta, "oOutputColor", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (!m_Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*m_Meta, m_Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("extentAndMode", glm::uvec4(width, height, modeVal, availMask));
                    pc.Add("splitAndIsolate", glm::vec4(splitPos, 0.24f, isolatedBits, 0.0f));
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return outTex;
}

} // namespace GameEngine::Engine::Renderer
