#include "Engine/Rendering/VariableRateShadingFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGGraph.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

VariableRateShadingFeature::VariableRateShadingFeature() = default;
VariableRateShadingFeature::~VariableRateShadingFeature() = default;

void VariableRateShadingFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void VariableRateShadingFeature::ResetCachedResources()
{
    m_ShaderLoaded = false;
    m_UnwarpLoaded = false;
    m_LoadAttempted = false;
    m_Meta.reset();
    m_Set0Layout = {};
    m_Pipeline = {};
    m_PointSampler = {};
    m_LinearSampler = {};
    m_UnwarpMeta.reset();
    m_UnwarpSet0Layout = {};
    m_UnwarpPipeline = {};
    m_CachedRateDesc = {};
    m_RateMap.reset();
    m_CachedLutMap = nullptr;
    m_CachedLutScreenW = 0u;
    m_CachedLutScreenH = 0u;
    m_CachedScreenToPhysicalLut.clear();
}

bool VariableRateShadingFeature::EnsureResources(IDevice& device)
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

    ShaderPackage package{};
    std::string error;
    if (!LoadShaderPkg("Shaders/vrs_generate.shaderpkg", device.PreferredShaderSource(), package, &error))
    {
        Logger::Log::Warning("VariableRateShadingFeature: failed to load vrs_generate.shaderpkg: {}", error);
        return false;
    }
    auto cs = package.stageBytes.find("cs");
    if (cs == package.stageBytes.end() || cs->second.empty())
    {
        Logger::Log::Warning("VariableRateShadingFeature: vrs_generate.shaderpkg has no compute stage");
        return false;
    }

    m_Meta = std::make_unique<ShaderMeta>(std::move(package.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "VRS_Generate";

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
    m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("VRS.PointClamp"));
    SamplerDesc linDesc = SamplerDesc::MaterialLinearClamp("VRS.LinearClamp");
    linDesc.maxAnisotropy = 1.0f;
    m_LinearSampler = device.CreateSampler(linDesc);

    m_ShaderLoaded = m_Pipeline.IsValid() && m_PointSampler.IsValid();
    if (!m_ShaderLoaded)
    {
        Logger::Log::Warning("VariableRateShadingFeature: incomplete GPU init (pipeline={} sampler={})",
                             m_Pipeline.IsValid(), m_PointSampler.IsValid());
    }

    ShaderPackage unwarpPkg{};
    std::string unwarpError;
    if (LoadShaderPkg("Shaders/vrr_unwarp.shaderpkg", device.PreferredShaderSource(), unwarpPkg, &unwarpError))
    {
        auto ucs = unwarpPkg.stageBytes.find("cs");
        if (ucs != unwarpPkg.stageBytes.end() && !ucs->second.empty())
        {
            m_UnwarpMeta = std::make_unique<ShaderMeta>(std::move(unwarpPkg.meta));
            ComputePipelineDesc udesc{};
            udesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(ucs->second));
            udesc.DebugName = "VRR_Unwarp";
            auto patchUnwarpLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
            {
                if (setIndex != 0u)
                    return;
                for (auto& binding : layout.bindings)
                {
                    if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                        binding.imageFilterableFloat = true;
                }
                m_UnwarpSet0Layout = layout;
            };
            std::string uApplyErr;
            if (MaterialHelper::ApplyShaderMetaToComputeDesc(
                    device, *m_UnwarpMeta, udesc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchUnwarpLayout,
                    &uApplyErr))
            {
                m_UnwarpPipeline = device.InternComputePipeline(std::move(udesc));
                m_UnwarpLoaded = m_UnwarpPipeline.IsValid() && m_PointSampler.IsValid() && m_LinearSampler.IsValid();
            }
            else
            {
                Logger::Log::Warning("VariableRateShadingFeature: unwarp layout failed: {}", uApplyErr);
            }
        }
    }
    else
    {
        Logger::Log::Warning("VariableRateShadingFeature: failed to load vrr_unwarp.shaderpkg: {}", unwarpError);
    }

    return m_ShaderLoaded || m_UnwarpLoaded;
}

bool VariableRateShadingFeature::EnsureUnwarpReady(IDevice& device)
{
    EnsureResources(device);
    return m_UnwarpLoaded;
}

void VariableRateShadingFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    if (m_Pipeline.IsValid())
        device.RequestComputePipeline(m_Pipeline);
    if (m_UnwarpPipeline.IsValid())
        device.RequestComputePipeline(m_UnwarpPipeline);
}

RenderGraph::RGTexture VariableRateShadingFeature::DeclareGeneratePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture prevColor,
    RenderGraph::RGTexture motionVectors,
    uint32_t width,
    uint32_t height,
    const VariableRateShadingSettings& settings)
{
    if (!settings.Enabled || width == 0u || height == 0u || !prevColor.IsValid())
        return {};
    if (!EnsureResources(device))
        return {};

    const auto& caps = device.GetCapabilities();
    const uint32_t tileWidth = std::max(1u, caps.vrsTileWidth > 0u ? caps.vrsTileWidth : settings.TileWidth);
    const uint32_t tileHeight = std::max(1u, caps.vrsTileHeight > 0u ? caps.vrsTileHeight : settings.TileHeight);
    const uint32_t cols = std::max(1u, (width + tileWidth - 1u) / tileWidth);
    const uint32_t rows = std::max(1u, (height + tileHeight - 1u) / tileHeight);

    TextureDesc rateDesc{};
    rateDesc.width = cols;
    rateDesc.height = rows;
    rateDesc.mipLevels = 1u;
    rateDesc.arrayLayers = 1u;
    rateDesc.sampleCount = 1u;
    rateDesc.format = static_cast<uint32_t>(TextureFormat::R8_UINT);
    rateDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess) |
                     static_cast<uint32_t>(TextureUsage::ShaderResource) |
                     static_cast<uint32_t>(TextureUsage::ShadingRateImage) |
                     static_cast<uint32_t>(TextureUsage::TransferSrc);
    rateDesc.debugName = "VRS.ShadingRateImage";
    const RenderGraph::RGTexture rateTexture = frame.CreateTexture("VRS.ShadingRateImage", rateDesc);

    const bool hasMotion = motionVectors.IsValid();
    const RenderGraph::RGTexture effectiveMotion = hasMotion
        ? motionVectors
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "VRS.ZeroMotion", TextureFormat::R16G16_FLOAT);
    uint32_t flags = 0u;
    if (hasMotion)
        flags |= 1u;
    if (settings.FoveationRadius > 0.0f)
        flags |= 2u;
    if (settings.Allow4x4)
        flags |= 4u;

    const float varianceThreshold = settings.VarianceThreshold;
    const float motionThreshold = settings.MotionThreshold;
    const float foveationRadius = settings.FoveationRadius;

    frame.AddComputePass(
        "VRS.Generate", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Pipeline);
            builder.Read(prevColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveMotion, RenderGraph::RGTextureRead::Sampled);
            builder.Write(rateTexture, RenderGraph::RGTextureWrite::Storage);
        },
        [this, prevColor, effectiveMotion, rateTexture, width, height, tileWidth, tileHeight, cols, rows,
         varianceThreshold, motionThreshold, foveationRadius, flags](RenderGraph::RGContext& ctx)
        {
            IDevice* ctxDevice = ctx.GetDevice();
            if (!ctxDevice || !ctx.Cmd || !m_Meta || !m_Pipeline.IsValid())
                return;

            const TextureHandle prevTex = ctx.GetTexture(prevColor);
            const TextureHandle motionTex = ctx.GetTexture(effectiveMotion);
            const TextureHandle rateTex = ctx.GetTexture(rateTexture);
            if (!prevTex.IsValid() || !motionTex.IsValid() || !rateTex.IsValid())
                return;

            DescriptorSetDesc setDesc{};
            setDesc.layout = m_Set0Layout;
            setDesc.transient = true;
            setDesc.debugName = "VRS.Generate.Set0";
            const DescriptorSetHandle set = ctxDevice->CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;

            NamedDescriptorWriter writer(ctxDevice, set, *m_Meta, 0u);
            writer.AddCombinedImageSampler("uPrevColor", prevTex, m_PointSampler);
            writer.AddCombinedImageSampler("uMotion", motionTex, m_PointSampler);
            writer.Flush();

            Pipeline::Nodes::Detail::BindStorageImageByName(ctxDevice, set, *m_Meta, "uShadingRate", rateTex);

            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipeline.IsValid())
                return;

            ctx.Cmd->SetPipeline(pipeline);
            if (!m_Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*m_Meta, m_Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("width", width);
                    pc.Add("height", height);
                    pc.Add("tileWidth", tileWidth);
                    pc.Add("tileHeight", tileHeight);
                    pc.Add("varianceThreshold", varianceThreshold);
                    pc.Add("motionThreshold", motionThreshold);
                    pc.Add("foveationRadius", foveationRadius);
                    pc.Add("flags", flags);
                    pc.Flush(ctx.Cmd);
                }
            }
            ctx.Cmd->BindDescriptorSet(0u, set, pipeline);
            ctx.Cmd->Dispatch(cols, rows, 1u);
        });

    return rateTexture;
}

IRasterizationRateMap* VariableRateShadingFeature::AcquireFoveatedRateMap(
    IDevice& device,
    uint32_t width,
    uint32_t height,
    const VariableRateShadingSettings& settings)
{
    if (m_Device != &device)
    {
        ResetCachedResources();
        m_Device = &device;
    }
    if (!settings.Enabled || settings.FoveationRadius <= 0.0f || width == 0u || height == 0u)
        return nullptr;
    if (!device.GetCapabilities().supportsRasterizationRateMap)
        return nullptr;

    const uint32_t tileSize = std::max(1u, device.GetCapabilities().vrsTileWidth > 0u
                                               ? device.GetCapabilities().vrsTileWidth
                                               : settings.TileWidth);
    const RasterizationRateMapDesc desc = RasterizationRateMapDesc::CreateFoveated(
        width, height, tileSize, settings.FoveationRadius, settings.FoveationPeripheryRate);
    if (!m_RateMap || !(m_CachedRateDesc == desc))
    {
        m_RateMap = device.CreateRasterizationRateMap(desc);
        m_CachedRateDesc = m_RateMap ? desc : RasterizationRateMapDesc{};
        m_CachedLutMap = nullptr;
        m_CachedScreenToPhysicalLut.clear();
    }
    return m_RateMap.get();
}

RenderGraph::RGTexture VariableRateShadingFeature::DeclareUnwarpPass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const IRasterizationRateMap& rateMap,
    RenderGraph::RGTexture vrrColor,
    RenderGraph::RGTexture vrrDepth,
    RenderGraph::RGTexture backdropColor,
    RenderGraph::RGTexture explicitOutput,
    const char* passName,
    const char* outputName)
{
    const char* resolvedPassName = (passName && passName[0] != '\0') ? passName : "VRR.Unwarp";
    const char* resolvedOutName = (outputName && outputName[0] != '\0') ? outputName : "VRR.UnwarpedColor";
    const uint32_t screenW = rateMap.ScreenWidth();
    const uint32_t screenH = rateMap.ScreenHeight();
    const uint32_t physW = rateMap.PhysicalWidth();
    const uint32_t physH = rateMap.PhysicalHeight();
    if (screenW == 0u || screenH == 0u || physW == 0u || physH == 0u || !vrrColor.IsValid())
        return {};
    if (!EnsureResources(device) || !m_UnwarpLoaded)
        return {};

    if (m_CachedLutMap != &rateMap || m_CachedLutScreenW != screenW || m_CachedLutScreenH != screenH ||
        m_CachedScreenToPhysicalLut.size() != size_t(screenW) + screenH)
    {
        std::vector<float> lutX;
        std::vector<float> lutY;
        if (!rateMap.BuildScreenToPhysicalLut(lutX, lutY) || lutX.size() != screenW || lutY.size() != screenH)
            return {};
        m_CachedScreenToPhysicalLut.resize(size_t(screenW) + screenH);
        std::memcpy(m_CachedScreenToPhysicalLut.data(), lutX.data(), size_t(screenW) * sizeof(float));
        std::memcpy(m_CachedScreenToPhysicalLut.data() + screenW, lutY.data(), size_t(screenH) * sizeof(float));
        m_CachedLutMap = &rateMap;
        m_CachedLutScreenW = screenW;
        m_CachedLutScreenH = screenH;
    }

    const size_t lutBytes = m_CachedScreenToPhysicalLut.size() * sizeof(float);
    const auto lutUpload = frame.AllocUpload(lutBytes, 16u);
    if (!lutUpload.Valid())
        return {};
    std::memcpy(lutUpload.Ptr, m_CachedScreenToPhysicalLut.data(), lutBytes);

    const bool hasBackdrop = backdropColor.IsValid();
    const bool hasDepth = vrrDepth.IsValid();
    const RenderGraph::RGTexture boundBackdrop = hasBackdrop
        ? backdropColor
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "VRR.FallbackBackdrop",
                                                                TextureFormat::R16G16B16A16_FLOAT);
    const RenderGraph::RGTexture boundDepth = hasDepth
        ? vrrDepth
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "VRR.FallbackDepth", TextureFormat::R32_FLOAT);

    RenderGraph::RGTexture outTex = explicitOutput;
    if (!outTex.IsValid())
    {
        TextureDesc outDesc{};
        outDesc.width = screenW;
        outDesc.height = screenH;
        outDesc.mipLevels = 1u;
        outDesc.arrayLayers = 1u;
        outDesc.sampleCount = 1u;
        outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        outDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                              TextureUsage::TransferSrc | TextureUsage::RenderTarget);
        outDesc.debugName = resolvedOutName;
        outTex = frame.CreateTexture(resolvedOutName, outDesc);
    }

    uint32_t flags = 0u;
    if (hasBackdrop)
        flags |= 1u;
    if (hasDepth)
        flags |= 2u;

    const uint32_t groupsX = (screenW + 7u) / 8u;
    const uint32_t groupsY = (screenH + 7u) / 8u;

    frame.AddComputePass(
        resolvedPassName, PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_UnwarpPipeline);
            builder.Read(vrrColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(boundDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(boundBackdrop, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, vrrColor, boundDepth, boundBackdrop, lutUpload, lutBytes, outTex, screenW, screenH, physW, physH,
         flags, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* ctxDevice = ctx.GetDevice();
            if (!ctxDevice || !ctx.Cmd || !m_UnwarpMeta || !m_UnwarpPipeline.IsValid())
                return;

            const TextureHandle vrrTex = ctx.GetTexture(vrrColor);
            const TextureHandle depthTex = ctx.GetTexture(boundDepth);
            const TextureHandle backdropTex = ctx.GetTexture(boundBackdrop);
            const TextureHandle dstTex = ctx.GetTexture(outTex);
            if (!vrrTex.IsValid() || !depthTex.IsValid() || !backdropTex.IsValid() || !dstTex.IsValid())
                return;

            DescriptorSetDesc setDesc{};
            setDesc.layout = m_UnwarpSet0Layout;
            setDesc.transient = true;
            setDesc.debugName = "VRR.Unwarp.Set0";
            const DescriptorSetHandle set = ctxDevice->CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;

            NamedDescriptorWriter writer(ctxDevice, set, *m_UnwarpMeta, 0u);
            writer.AddCombinedImageSampler("uVrrColor", vrrTex, m_LinearSampler);
            writer.AddCombinedImageSampler("uVrrDepth", depthTex, m_PointSampler);
            writer.AddCombinedImageSampler("uBackdropColor", backdropTex, m_PointSampler);
            writer.AddStorageBuffer("uVrrLut", lutUpload.Buffer, lutUpload.Offset, lutBytes);
            writer.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(ctxDevice, set, *m_UnwarpMeta, "oUnwarpedColor", dstTex);

            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_UnwarpPipeline);
            if (!pipeline.IsValid())
                return;

            ctx.Cmd->SetPipeline(pipeline);
            if (!m_UnwarpMeta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*m_UnwarpMeta, m_UnwarpMeta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("screenWidth", screenW);
                    pc.Add("screenHeight", screenH);
                    pc.Add("physicalWidth", physW);
                    pc.Add("physicalHeight", physH);
                    pc.Add("flags", flags);
                    pc.Add("_pad0", 0u);
                    pc.Add("_pad1", 0u);
                    pc.Add("_pad2", 0u);
                    pc.Flush(ctx.Cmd);
                }
            }
            ctx.Cmd->BindDescriptorSet(0u, set, pipeline);
            ctx.Cmd->Dispatch(groupsX, groupsY, 1u);
        });

    return outTex;
}

} // namespace GameEngine::Engine::Renderer
