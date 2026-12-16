#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"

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

ClusterLODVisPipelineFeature::ClusterLODVisPipelineFeature() = default;
ClusterLODVisPipelineFeature::~ClusterLODVisPipelineFeature() = default;

void ClusterLODVisPipelineFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_MaterialShade.OnDeviceRebuilt(device);
    m_Device = device;
}

void ClusterLODVisPipelineFeature::ResetCachedResources()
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

bool ClusterLODVisPipelineFeature::EnsureResources(IDevice& device)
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
        "Shaders/cluster_lod_cull.shaderpkg",
        "Shaders/cluster_lod_raster_sw.shaderpkg",
        "Shaders/cluster_lod_raster_hw.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "ClusterLOD_Cull",
        "ClusterLOD_RasterSW",
        "ClusterLOD_RasterHW",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("ClusterLODVisPipelineFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("ClusterLODVisPipelineFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("CLODPipe.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void ClusterLODVisPipelineFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device.RequestComputePipeline(prog.Pipeline);
    }
    m_MaterialShade.RequestPipelinesAhead(device);
}

ClusterLODVisPipelineOutputs ClusterLODVisPipelineFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const ClusterLODVisPipelineInputs& inputs,
    const ClusterLODVisShadeSettings& shadeSettings)
{
    if (inputs.Width == 0u || inputs.Height == 0u || inputs.CandidateCount == 0u ||
        !inputs.ViewBuffer.IsValid() || !inputs.InstancesBuffer.IsValid() || !inputs.ClustersBuffer.IsValid() ||
        !inputs.CandidatesBuffer.IsValid() || !inputs.VerticesBuffer.IsValid() || !inputs.IndicesBuffer.IsValid() ||
        !inputs.MaterialsBuffer.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint32_t candidateCount = inputs.CandidateCount;
    const uint32_t visibleCapacity = std::max(candidateCount, std::max(1u, inputs.VisibleCapacity));
    const uint64_t visBufferBytes = static_cast<uint64_t>(width) * height * 2u * sizeof(uint32_t);
    const uint64_t visibleBytes = static_cast<uint64_t>(visibleCapacity) * sizeof(ClusterLODVisibleClusterGPU);
    const uint64_t stateBytes = sizeof(ClusterLODCullStateGPU);
    const uint64_t retryBytes = static_cast<uint64_t>(candidateCount) * sizeof(ClusterLODVisibleClusterGPU);
    const uint64_t pageReqBytes = 256u * sizeof(uint32_t);

    auto makeSsboDesc = [](uint64_t size, const char* name)
    {
        BufferDesc bd{};
        bd.size = size;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = name;
        return bd;
    };

    const RenderGraph::RGBuffer cullState = frame.CreateBuffer("CLODPipe.CullState", makeSsboDesc(stateBytes, "CLODPipe.CullState"));
    const RenderGraph::RGBuffer visibleBuf = frame.CreateBuffer("CLODPipe.Visible", makeSsboDesc(visibleBytes, "CLODPipe.Visible"));
    const RenderGraph::RGBuffer visBuf = frame.CreateBuffer("CLODPipe.VisBuffer", makeSsboDesc(visBufferBytes, "CLODPipe.VisBuffer"));
    const RenderGraph::RGBuffer retryBuf = frame.CreateBuffer("CLODPipe.Retry", makeSsboDesc(retryBytes, "CLODPipe.Retry"));
    const RenderGraph::RGBuffer pageReqBuf = frame.CreateBuffer("CLODPipe.PageReq", makeSsboDesc(pageReqBytes, "CLODPipe.PageReq"));

    auto stateUpload = frame.AllocUpload<ClusterLODCullStateGPU>();
    if (!stateUpload.Valid())
        return {};
    *stateUpload.Ptr = ClusterLODCullStateGPU{};
    stateUpload.Ptr->visibleCapacity = visibleCapacity;
    const BufferHandle stateInitBuf = stateUpload.Buffer;
    const uint64_t stateInitOffset = stateUpload.Offset;

    const RenderGraph::RGBuffer viewBuf = inputs.ViewBuffer;
    const uint64_t viewBytes = inputs.ViewBufferBytes;
    const RenderGraph::RGBuffer instancesBuf = inputs.InstancesBuffer;
    const uint64_t instancesBytes = inputs.InstancesBytes;
    const RenderGraph::RGBuffer clustersBuf = inputs.ClustersBuffer;
    const uint64_t clustersBytes = inputs.ClustersBytes;
    const RenderGraph::RGBuffer candidatesBuf = inputs.CandidatesBuffer;
    const uint64_t candidatesBytes = inputs.CandidatesBytes;
    const RenderGraph::RGBuffer verticesBuf = inputs.VerticesBuffer;
    const uint64_t verticesBytes = inputs.VerticesBytes;
    const RenderGraph::RGBuffer indicesBuf = inputs.IndicesBuffer;
    const uint64_t indicesBytes = inputs.IndicesBytes;
    const RenderGraph::RGBuffer srcCullStateBuf = inputs.CullStateBuffer;

    // 0. Clear VisBuffer & Retry/PageReq and initialize CullState.visibleCapacity (plus upstream gpuCandidateCount)
    frame.AddPass(
        "CLODPipe.ClearAndInit", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            if (srcCullStateBuf.IsValid())
                builder.Read(srcCullStateBuf, RenderGraph::RGBufferRead::CopySrc);
            builder.Write(visBuf, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(cullState, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(pageReqBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [visBuf, visBufferBytes, cullState, pageReqBuf, stateInitBuf, stateInitOffset,
         srcCullStateBuf](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->FillBuffer(ctx.GetBuffer(visBuf), 0u, visBufferBytes, 0u);
            ctx.Cmd->FillBuffer(ctx.GetBuffer(pageReqBuf), 0u, 256u * sizeof(uint32_t), 0u);
            ctx.Cmd->CopyBuffer(stateInitBuf, ctx.GetBuffer(cullState), sizeof(ClusterLODCullStateGPU), stateInitOffset,
                                0u);
            if (srcCullStateBuf.IsValid())
            {
                ctx.Cmd->CopyBuffer(ctx.GetBuffer(srcCullStateBuf), ctx.GetBuffer(cullState), sizeof(uint32_t),
                                    offsetof(ClusterLODCullStateGPU, gpuCandidateCount),
                                    offsetof(ClusterLODCullStateGPU, gpuCandidateCount));
            }
        });

    // 1. GPU ClusterLOD Frustum + LOD Error Cull + Dual-Ended SW/HW Split
    const RenderGraph::RGTexture fallbackHzbTex = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
        frame, "CLODPipe.FallbackHzb", TextureFormat::R32_FLOAT);
    const uint32_t cullGroups = (candidateCount + 63u) / 64u;
    frame.AddComputePass(
        "CLODPipe.Cull", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Cull].Pipeline);
            builder.Read(viewBuf, RenderGraph::RGBufferRead::Uniform);
            builder.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(candidatesBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(fallbackHzbTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(cullState, RenderGraph::RGBufferWrite::Storage);
            builder.Write(visibleBuf, RenderGraph::RGBufferWrite::Storage);
            builder.Write(retryBuf, RenderGraph::RGBufferWrite::Storage);
            builder.Write(pageReqBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, viewBuf, viewBytes, instancesBuf, instancesBytes, clustersBuf, clustersBytes, candidatesBuf,
         candidatesBytes, fallbackHzbTex, cullState, visibleBuf, visibleBytes, retryBuf, retryBytes, pageReqBuf,
         cullGroups](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Cull];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "CLODPipe.Cull.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("uView", ctx.GetBuffer(viewBuf), 0u, viewBytes);
            wd.AddStorageBuffer("InstancesBlock", ctx.GetBuffer(instancesBuf), 0u, instancesBytes);
            wd.AddStorageBuffer("ClustersBlock", ctx.GetBuffer(clustersBuf), 0u, clustersBytes);
            wd.AddStorageBuffer("CandidatesBlock", ctx.GetBuffer(candidatesBuf), 0u, candidatesBytes);
            wd.AddCombinedImageSampler("uHzb", ctx.GetTexture(fallbackHzbTex), m_PointSampler);
            wd.AddStorageBuffer("CullStateBlock", ctx.GetBuffer(cullState), 0u, sizeof(ClusterLODCullStateGPU));
            wd.AddStorageBuffer("VisibleOutBlock", ctx.GetBuffer(visibleBuf), 0u, visibleBytes);
            wd.AddStorageBuffer("RetryOutBlock", ctx.GetBuffer(retryBuf), 0u, retryBytes);
            wd.AddStorageBuffer("PageRequestsBlock", ctx.GetBuffer(pageReqBuf), 0u, 256u * sizeof(uint32_t));
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(cullGroups, 1u, 1u);
        });

    const uint32_t swGroups = std::min(candidateCount, visibleCapacity);
    const uint32_t hwGroupsX = (width + 7u) / 8u;
    const uint32_t hwGroupsY = (height + 7u) / 8u;

    auto addRasterPass = [&](Program progKind, const char* passName, uint32_t passMode, uint32_t gx, uint32_t gy)
    {
        frame.AddComputePass(
            passName, PassPhase::kDefault,
            [&, progKind](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[progKind].Pipeline);
                builder.Read(viewBuf, RenderGraph::RGBufferRead::Uniform);
                builder.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(verticesBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(indicesBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(cullState, RenderGraph::RGBufferRead::Storage);
                builder.Read(visibleBuf, RenderGraph::RGBufferRead::Storage);
                builder.Write(visBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, progKind, viewBuf, viewBytes, instancesBuf, instancesBytes, clustersBuf, clustersBytes, verticesBuf,
             verticesBytes, indicesBuf, indicesBytes, cullState, visibleBuf, visibleBytes, visBuf,
             visBufferBytes, passMode, gx, gy](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[progKind];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "CLODPipe.Raster.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddUniformBuffer("uView", ctx.GetBuffer(viewBuf), 0u, viewBytes);
                wd.AddStorageBuffer("InstancesBlock", ctx.GetBuffer(instancesBuf), 0u, instancesBytes);
                wd.AddStorageBuffer("ClustersBlock", ctx.GetBuffer(clustersBuf), 0u, clustersBytes);
                wd.AddStorageBuffer("VerticesBlock", ctx.GetBuffer(verticesBuf), 0u, verticesBytes);
                wd.AddStorageBuffer("IndicesBlock", ctx.GetBuffer(indicesBuf), 0u, indicesBytes);
                wd.AddStorageBuffer("CullStateBlock", ctx.GetBuffer(cullState), 0u, sizeof(ClusterLODCullStateGPU));
                wd.AddStorageBuffer("VisibleInBlock", ctx.GetBuffer(visibleBuf), 0u, visibleBytes);
                wd.AddStorageBuffer("VisBufferBlock", ctx.GetBuffer(visBuf), 0u, visBufferBytes);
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
                        pc.Add("passMode", passMode);
                        pc.Add("pad0", 0u);
                        pc.Add("pad1", 0u);
                        pc.Add("pad2", 0u);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(gx, gy, 1u);
            });
    };

    // 2. Depth atomicMax across SW micro-clusters and HW macro-clusters, then winning visibility ID stamp
    addRasterPass(RasterSw, "CLODPipe.RasterSwDepth", 0u, swGroups, 1u);
    addRasterPass(RasterHw, "CLODPipe.RasterHwDepth", 0u, hwGroupsX, hwGroupsY);
    addRasterPass(RasterSw, "CLODPipe.RasterSwStamp", 1u, swGroups, 1u);
    addRasterPass(RasterHw, "CLODPipe.RasterHwStamp", 1u, hwGroupsX, hwGroupsY);

    // 3. Tile classification + analytical derivative deferred PBR material shading
    ClusterLODVisShadeInputs shadeInputs{};
    shadeInputs.ViewBuffer = viewBuf;
    shadeInputs.ViewBufferBytes = viewBytes;
    shadeInputs.InstancesBuffer = instancesBuf;
    shadeInputs.InstancesBytes = instancesBytes;
    shadeInputs.ClustersBuffer = clustersBuf;
    shadeInputs.ClustersBytes = clustersBytes;
    shadeInputs.VerticesBuffer = verticesBuf;
    shadeInputs.VerticesBytes = verticesBytes;
    shadeInputs.IndicesBuffer = indicesBuf;
    shadeInputs.IndicesBytes = indicesBytes;
    shadeInputs.VisibleBuffer = visibleBuf;
    shadeInputs.VisibleBytes = visibleBytes;
    shadeInputs.VisBuffer = visBuf;
    shadeInputs.VisBufferBytes = visBufferBytes;
    shadeInputs.MaterialsBuffer = inputs.MaterialsBuffer;
    shadeInputs.MaterialsBytes = inputs.MaterialsBytes;
    shadeInputs.VirtualShadowMask = inputs.VirtualShadowMask;
    shadeInputs.BindlessSet = inputs.BindlessSet;
    shadeInputs.Width = width;
    shadeInputs.Height = height;
    shadeInputs.MaterialCount = inputs.MaterialCount;
    shadeInputs.Params = inputs.Params;

    const ClusterLODVisShadeOutputs shadeOut =
        m_MaterialShade.DeclarePasses(frame, device, shadeInputs, shadeSettings);

    ClusterLODVisPipelineOutputs out{};
    out.ShadedColor = shadeOut.ShadedColor;
    out.VisBuffer = visBuf;
    out.CullStateBuffer = cullState;
    out.VisibleBuffer = visibleBuf;
    return out;
}

} // namespace GameEngine::Engine::Renderer
