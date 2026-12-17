#include "Engine/Rendering/AdaptiveVoxelOitFeature.h"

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

AdaptiveVoxelOitFeature::AdaptiveVoxelOitFeature() = default;
AdaptiveVoxelOitFeature::~AdaptiveVoxelOitFeature() = default;

void AdaptiveVoxelOitFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void AdaptiveVoxelOitFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
}

bool AdaptiveVoxelOitFeature::EnsureResources(IDevice& device)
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

    constexpr std::array<const char*, ProgramCount> paths = {
        "Shaders/avboit_bounds.shaderpkg",
        "Shaders/avboit_accumulate.shaderpkg",
        "Shaders/avboit_resolve.shaderpkg",
        "Shaders/avboit_capture.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "AVBOIT_Bounds",
        "AVBOIT_Accumulate",
        "AVBOIT_Resolve",
        "AVBOIT_Capture",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("AdaptiveVoxelOitFeature: failed to load {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            ok = false;
            continue;
        }

        ComputeProgram& prog = m_Programs[i];
        prog.Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
        ComputePipelineDesc desc{};
        desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
        desc.DebugName = names[i];
        auto patchLayout = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
        {
            if (setIndex != 0u)
                return;
            for (auto& binding : layout.bindings)
            {
                if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                    binding.imageFilterableFloat = true;
            }
            prog.Set0Layout = layout;
        };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
                device, *prog.Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
        {
            Logger::Log::Warning("AdaptiveVoxelOitFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("AVBOIT.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void AdaptiveVoxelOitFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device.RequestComputePipeline(prog.Pipeline);
    }
}

RenderGraph::RGBuffer AdaptiveVoxelOitFeature::DeclareLayerCapturePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    std::span<const AvboitLayerInput> layers,
    RenderGraph::RGTexture opaqueDepth,
    uint32_t width,
    uint32_t height,
    float nearPlane,
    float farPlane,
    float minOpacity,
    uint32_t* outFragmentCount)
{
    if (outFragmentCount)
        *outFragmentCount = 0u;
    if (layers.empty() || width == 0u || height == 0u || !opaqueDepth.IsValid())
        return {};
    if (!EnsureResources(device))
        return {};

    const uint32_t pixelsPerLayer = width * height;
    const uint32_t totalFragments = pixelsPerLayer * static_cast<uint32_t>(layers.size());
    const uint64_t fragBytes = static_cast<uint64_t>(totalFragments) * sizeof(AvboitFragment);

    BufferDesc fragDesc{};
    fragDesc.size = fragBytes;
    fragDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    fragDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    fragDesc.debugName = "AVBOIT.CapturedFragments";
    const RenderGraph::RGBuffer capturedBuf = frame.CreateBuffer("AVBOIT.CapturedFragments", fragDesc);
    if (!capturedBuf.IsValid())
        return {};

    const float safeNear = std::max(1e-4f, nearPlane);
    const float safeFar = std::max(safeNear + 1.0f, farPlane);
    const float safeMinOpacity = std::max(1e-6f, minOpacity);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    for (size_t i = 0; i < layers.size(); ++i)
    {
        const AvboitLayerInput& layer = layers[i];
        if (!layer.Color.IsValid())
            continue;
        const bool hasLayerDepth = layer.Depth.IsValid();
        const RenderGraph::RGTexture layerColor = layer.Color;
        const RenderGraph::RGTexture layerDepth = hasLayerDepth ? layer.Depth : opaqueDepth;
        const uint32_t layerOffset = static_cast<uint32_t>(i) * pixelsPerLayer;
        const float fallbackDepthFactor = std::clamp(layer.FallbackDepthFactor, 0.01f, 0.9999f);

        frame.AddComputePass(
            "AVBOIT.Capture", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Capture].Pipeline);
                builder.Read(layerColor, RenderGraph::RGTextureRead::Sampled);
                builder.Read(layerDepth, RenderGraph::RGTextureRead::Sampled);
                builder.Read(opaqueDepth, RenderGraph::RGTextureRead::Sampled);
                builder.Write(capturedBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, layerColor, layerDepth, opaqueDepth, capturedBuf, fragBytes, width, height, layerOffset, hasLayerDepth,
             safeNear, safeFar, safeMinOpacity, fallbackDepthFactor, groupsX, groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Capture];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "AVBOIT.Capture.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uLayerColor", ctx.GetTexture(layerColor), m_PointSampler);
                wd.AddCombinedImageSampler("uLayerDepth", ctx.GetTexture(layerDepth), m_PointSampler);
                wd.AddCombinedImageSampler("uOpaqueDepth", ctx.GetTexture(opaqueDepth), m_PointSampler);
                wd.AddStorageBuffer("uFragments", ctx.GetBuffer(capturedBuf), 0u, fragBytes);
                wd.Flush();

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                if (prog.Meta && !prog.Meta->PushConstants.empty())
                {
                    NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                    if (pc.IsValid())
                    {
                        pc.Add("width", width);
                        pc.Add("height", height);
                        pc.Add("layerOffset", layerOffset);
                        pc.Add("hasLayerDepth", hasLayerDepth ? 1u : 0u);
                        pc.Add("nearPlane", safeNear);
                        pc.Add("farPlane", safeFar);
                        pc.Add("minOpacity", safeMinOpacity);
                        pc.Add("fallbackDepthFactor", fallbackDepthFactor);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
    }

    if (outFragmentCount)
        *outFragmentCount = totalFragments;
    return capturedBuf;
}

RenderGraph::RGTexture AdaptiveVoxelOitFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture opaqueColor,
    RenderGraph::RGTexture opaqueDepth,
    RenderGraph::RGBuffer fragmentBuffer,
    uint32_t fragmentCount,
    uint32_t width,
    uint32_t height,
    float nearPlane,
    float farPlane,
    const AvboitSettings& settings,
    RenderGraph::RGTexture explicitOutput)
{
    if (!settings.Enabled || fragmentCount == 0u || width == 0u || height == 0u ||
        !opaqueColor.IsValid() || !opaqueDepth.IsValid() || !fragmentBuffer.IsValid())
        return opaqueColor;
    if (!EnsureResources(device))
        return opaqueColor;

    const uint32_t slabCount = std::clamp(settings.SlabCount, 1u, 32u);
    const uint64_t pixelCount = static_cast<uint64_t>(width) * height;
    const uint64_t boundsBytes = pixelCount * sizeof(AvboitPixelBounds);
    const uint64_t voxelBytes = pixelCount * slabCount * sizeof(AvboitVoxel);
    const uint64_t fragBytes = static_cast<uint64_t>(fragmentCount) * sizeof(AvboitFragment);

    BufferDesc boundsDesc{};
    boundsDesc.size = boundsBytes;
    boundsDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    boundsDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    boundsDesc.debugName = "AVBOIT.Bounds";
    const RenderGraph::RGBuffer boundsRg = frame.CreateBuffer("AVBOIT.Bounds", boundsDesc);

    BufferDesc voxelsDesc{};
    voxelsDesc.size = voxelBytes;
    voxelsDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    voxelsDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    voxelsDesc.debugName = "AVBOIT.Voxels";
    const RenderGraph::RGBuffer voxelsRg = frame.CreateBuffer("AVBOIT.Voxels", voxelsDesc);

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "AVBOIT.Output";
    const RenderGraph::RGTexture output =
        explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("AVBOIT.Output", outDesc);

    const float safeNear = std::max(1e-4f, nearPlane);
    const float safeFar = farPlane;
    const float minOpacity = std::max(1e-6f, settings.MinOpacity);
    const uint32_t fragGroups = (fragmentCount + 63u) / 64u;
    const uint32_t resolveGroupsX = (width + 7u) / 8u;
    const uint32_t resolveGroupsY = (height + 7u) / 8u;

    // 1. Clear pixel bounds + voxel accumulation buffers
    frame.AddPass(
        "AVBOIT.Clear", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(boundsRg, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(voxelsRg, RenderGraph::RGBufferWrite::CopyDst);
        },
        [boundsRg, voxelsRg, boundsBytes, voxelBytes](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->FillBuffer(ctx.GetBuffer(boundsRg), 0u, boundsBytes, 0u);
            ctx.Cmd->FillBuffer(ctx.GetBuffer(voxelsRg), 0u, voxelBytes, 0u);
        });

    auto pushDispatchPC = [width, height, fragmentCount, slabCount, safeNear, safeFar, minOpacity](
                              const ComputeProgram& prog, CommandList* cl)
    {
        if (!prog.Meta || prog.Meta->PushConstants.empty())
            return;
        NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
        if (pc.IsValid())
        {
            pc.Add("width", width);
            pc.Add("height", height);
            pc.Add("fragmentCount", fragmentCount);
            pc.Add("slabCount", slabCount);
            pc.Add("nearPlane", safeNear);
            pc.Add("farPlane", safeFar);
            pc.Add("minOpacity", minOpacity);
            pc.Add("_pad0", 0u);
            pc.Flush(cl);
        }
    };

    // 2. Per-pixel depth bounds + visible fragment count
    frame.AddComputePass(
        "AVBOIT.Bounds", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Bounds].Pipeline);
            builder.Read(fragmentBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(opaqueDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Write(boundsRg, RenderGraph::RGBufferWrite::Storage);
        },
        [this, fragmentBuffer, opaqueDepth, boundsRg, fragBytes, boundsBytes, fragGroups,
         pushDispatchPC](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Bounds];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "AVBOIT.Bounds.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddStorageBuffer("uFragments", ctx.GetBuffer(fragmentBuffer), 0u, fragBytes);
            wd.AddCombinedImageSampler("uOpaqueDepth", ctx.GetTexture(opaqueDepth), m_PointSampler);
            wd.AddStorageBuffer("uBounds", ctx.GetBuffer(boundsRg), 0u, boundsBytes);
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            pushDispatchPC(prog, cl);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(fragGroups, 1u, 1u);
        });

    // 3. Accumulate fragments into adaptive depth slabs via fixed-point atomics
    frame.AddComputePass(
        "AVBOIT.Accumulate", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Accumulate].Pipeline);
            builder.Read(fragmentBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(opaqueDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(boundsRg, RenderGraph::RGBufferRead::Storage);
            builder.Write(voxelsRg, RenderGraph::RGBufferWrite::Storage);
        },
        [this, fragmentBuffer, opaqueDepth, boundsRg, voxelsRg, fragBytes, boundsBytes, voxelBytes, fragGroups,
         pushDispatchPC](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Accumulate];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "AVBOIT.Accumulate.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddStorageBuffer("uFragments", ctx.GetBuffer(fragmentBuffer), 0u, fragBytes);
            wd.AddCombinedImageSampler("uOpaqueDepth", ctx.GetTexture(opaqueDepth), m_PointSampler);
            wd.AddStorageBuffer("uBounds", ctx.GetBuffer(boundsRg), 0u, boundsBytes);
            wd.AddStorageBuffer("uVoxels", ctx.GetBuffer(voxelsRg), 0u, voxelBytes);
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            pushDispatchPC(prog, cl);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(fragGroups, 1u, 1u);
        });

    // 4. Front-to-back transmittance composite over opaque background
    frame.AddComputePass(
        "AVBOIT.Resolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Resolve].Pipeline);
            builder.Read(opaqueColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(boundsRg, RenderGraph::RGBufferRead::Storage);
            builder.Read(voxelsRg, RenderGraph::RGBufferRead::Storage);
            builder.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, opaqueColor, boundsRg, voxelsRg, output, boundsBytes, voxelBytes, width, height, slabCount,
         resolveGroupsX, resolveGroupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Resolve];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "AVBOIT.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uOpaqueColor", ctx.GetTexture(opaqueColor), m_PointSampler);
            wd.AddStorageBuffer("uBounds", ctx.GetBuffer(boundsRg), 0u, boundsBytes);
            wd.AddStorageBuffer("uVoxels", ctx.GetBuffer(voxelsRg), 0u, voxelBytes);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uOutColor", ctx.GetTexture(output));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (prog.Meta && !prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("width", width);
                    pc.Add("height", height);
                    pc.Add("slabCount", slabCount);
                    pc.Add("_pad0", 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(resolveGroupsX, resolveGroupsY, 1u);
        });

    return output;
}

} // namespace GameEngine::Engine::Renderer
