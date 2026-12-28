#include "Engine/Rendering/Pipeline/Features/VisBufferDecalFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
struct alignas(16) VisBufferDecalParamsGPU
{
    Mathematics::Matrix4x4 InvViewProj{};
    Mathematics::Vector4 CameraPosAndNear{};
    glm::uvec4 ExtentAndCounts{};
};
static_assert(sizeof(VisBufferDecalParamsGPU) == 96u, "VisBufferDecalParamsGPU must match std140");
} // namespace

VisBufferDecalFeature::VisBufferDecalFeature() = default;
VisBufferDecalFeature::~VisBufferDecalFeature() = default;

void VisBufferDecalFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void VisBufferDecalFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_Pipeline = {};
    m_Meta.reset();
    m_Set0Layout = {};
    m_PointSampler = {};
}

bool VisBufferDecalFeature::EnsureResources(IDevice& device)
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
    if (!LoadShaderPkg("Shaders/visbuffer_decal.shaderpkg", device.PreferredShaderSource(), pkg, &error))
    {
        Logger::Log::Warning("VisBufferDecalFeature: failed to load visbuffer_decal.shaderpkg: {}", error);
        return false;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
        return false;

    m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "NextGen_VisBufferDecal";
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
        Logger::Log::Warning("VisBufferDecalFeature: layout failed: {}", error);
        return false;
    }

    m_Pipeline = device.InternComputePipeline(std::move(desc));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("VisDecal.PointClamp"));

    m_ShadersReady = m_Pipeline.IsValid() && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void VisBufferDecalFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    if (m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
}

void VisBufferDecalFeature::SetViewDecals(ViewId viewId, std::vector<VisBufferDecalGPU> decals)
{
    std::scoped_lock lock(m_Mutex);
    m_ViewDecals.InsertOrAssign(static_cast<uint64_t>(viewId), std::move(decals));
}

void VisBufferDecalFeature::ClearViewDecals(ViewId viewId)
{
    std::scoped_lock lock(m_Mutex);
    m_ViewDecals.Erase(static_cast<uint64_t>(viewId));
}

std::vector<VisBufferDecalGPU> VisBufferDecalFeature::GetViewDecals(ViewId viewId) const
{
    std::scoped_lock lock(m_Mutex);
    const auto* entry = m_ViewDecals.Find(static_cast<uint64_t>(viewId));
    return entry ? *entry : std::vector<VisBufferDecalGPU>{};
}

bool VisBufferDecalFeature::HasViewDecals(ViewId viewId) const
{
    std::scoped_lock lock(m_Mutex);
    const auto* entry = m_ViewDecals.Find(static_cast<uint64_t>(viewId));
    return entry != nullptr && !entry->empty();
}

VisBufferDecalOutputs VisBufferDecalFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const VisBufferDecalInputs& inputs,
    RenderGraph::RGTexture explicitOutput)
{
    if (inputs.Width == 0u || inputs.Height == 0u || !inputs.SceneColor.IsValid() || inputs.Decals.empty())
        return {};
    if (!EnsureResources(device))
        return {};

    TextureDesc outDesc{};
    outDesc.width = inputs.Width;
    outDesc.height = inputs.Height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "NextGen.VisBufferDecalOut";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("NextGen.VisBufferDecalOut", outDesc);
    if (!outTex.IsValid())
        return {};

    const bool hasWorldPos = inputs.WorldPosDepth.IsValid();
    const bool hasNormal = inputs.NormalRoughness.IsValid();
    const bool hasDepth = inputs.Depth.IsValid();
    const RenderGraph::RGTexture fallbackRgba = (!hasWorldPos || !hasNormal)
        ? Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "VisDecal.FallbackRgba",
                                                                TextureFormat::R16G16B16A16_FLOAT)
        : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture depthTex = hasDepth
        ? inputs.Depth
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "VisDecal.FallbackDepth",
                                                                TextureFormat::R32_FLOAT);
    const RenderGraph::RGTexture worldPosTex = hasWorldPos ? inputs.WorldPosDepth : fallbackRgba;
    const RenderGraph::RGTexture normalTex = hasNormal ? inputs.NormalRoughness : fallbackRgba;

    std::vector<VisBufferDecalGPU> sorted(inputs.Decals.begin(), inputs.Decals.end());
    SortVisBufferDecals(sorted);

    const uint32_t decalCount = static_cast<uint32_t>(sorted.size());
    const uint64_t decalBytes = static_cast<uint64_t>(decalCount) * sizeof(VisBufferDecalGPU);
    const auto decalsUpload = frame.AllocUpload(decalBytes, 16u);
    const auto paramsUpload = frame.AllocUpload<VisBufferDecalParamsGPU>();
    if (!decalsUpload.Valid() || !paramsUpload.Valid())
        return {};

    std::memcpy(decalsUpload.Ptr, sorted.data(), decalBytes);
    const uint32_t channelBits = (static_cast<uint32_t>(inputs.ActiveChannels) & 0x0Fu) << 4u;
    *paramsUpload.Ptr = VisBufferDecalParamsGPU{
        inputs.InvViewProj,
        Mathematics::Vector4(inputs.CameraPos.x, inputs.CameraPos.y, inputs.CameraPos.z, inputs.NearPlane),
        glm::uvec4(inputs.Width, inputs.Height, decalCount,
                   (hasWorldPos ? 1u : 0u) | (hasNormal ? 2u : 0u) | (hasDepth ? 4u : 0u) | channelBits),
    };

    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;
    const BufferHandle decalsBuf = decalsUpload.Buffer;
    const uint64_t decalsOffset = decalsUpload.Offset;
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor;
    const uint32_t groupsX = (inputs.Width + 7u) / 8u;
    const uint32_t groupsY = (inputs.Height + 7u) / 8u;

    frame.AddComputePass(
        "NextGen.VisBufferDecal", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Pipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldPosTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, depthTex, worldPosTex, normalTex, outTex, paramsBuf, paramsOffset, decalsBuf, decalsOffset,
         decalBytes, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl || !m_Meta)
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.VisBufferDecal.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *m_Meta, 0u);
            wd.AddUniformBuffer("ParamsBlock", paramsBuf, paramsOffset, sizeof(VisBufferDecalParamsGPU));
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depthTex), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosTex), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalTex), m_PointSampler);
            wd.AddStorageBuffer("uDecals", decalsBuf, decalsOffset, decalBytes);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *m_Meta, "oOutputColor", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    DBufferContract contract{};
    contract.Width = inputs.Width;
    contract.Height = inputs.Height;
    contract.ActiveChannels = inputs.ActiveChannels;
    contract.PreLightingPass = true;
    return {outTex, contract};
}

} // namespace GameEngine::Engine::Renderer
