#include "Engine/Rendering/ClusterLOD/ClusterLODVisPipelineFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Common/Utils.h"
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
    m_MeshPipelineReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_MeshPipeline = {};
    m_MeshSet0Layout = {};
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
        "Shaders/cluster_lod_vis_merge_hw.shaderpkg",
        "Shaders/cluster_lod_vis_hzb_p2.shaderpkg",
        "Shaders/cluster_lod_vis_composite.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "ClusterLOD_Cull",
        "ClusterLOD_RasterSW",
        "ClusterLOD_RasterHW",
        "ClusterLOD_MergeHwVis",
        "ClusterLOD_HzbOcclusionP2",
        "ClusterLOD_Composite",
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

    m_MeshPipelineReady = false;
    if (device.GetCapabilities().supportsMeshShaders)
    {
        ShaderPackage meshPkg{};
        std::string meshErr;
        const std::vector<uint8_t> taskBytes =
            Utils::ReadFile(Utils::ResolveShaderPath("Shaders/cluster_lod_vis_mesh.task.spv"));
        if (!taskBytes.empty() &&
            LoadShaderPkg("Shaders/cluster_lod_vis_mesh.shaderpkg", device.PreferredShaderSource(), meshPkg, &meshErr))
        {
            const auto msIt = meshPkg.stageBytes.find("ms");
            const auto fsIt = meshPkg.stageBytes.find("fs");
            if (msIt != meshPkg.stageBytes.end() && !msIt->second.empty() &&
                fsIt != meshPkg.stageBytes.end() && !fsIt->second.empty())
            {
                DescriptorSetLayoutDesc meshLayout{};
                meshLayout.debugName = "ClusterLOD_MeshRasterHW_Set0";
                const uint32_t stages = kShaderStageTask | kShaderStageMesh;
                meshLayout.bindings.push_back(DescriptorBinding{0u, DescriptorType::UniformBuffer, 1u, stages,
                                                                "uView", 0u, false, false, false, false, false});
                auto addRoStorage = [&](uint32_t binding, const char* bname)
                {
                    meshLayout.bindings.push_back(DescriptorBinding{
                        binding, DescriptorType::StorageBuffer, 1u, stages, bname, kDescriptorBindingReadOnlyStorage,
                        false, false, false, false, false});
                };
                addRoStorage(1u, "InstancesBlock");
                addRoStorage(2u, "ClustersBlock");
                addRoStorage(3u, "VerticesBlock");
                addRoStorage(4u, "IndicesBlock");
                addRoStorage(5u, "CullStateBlock");
                addRoStorage(6u, "VisibleInBlock");
                meshLayout.bindings.push_back(DescriptorBinding{7u, DescriptorType::CombinedImageSampler, 1u, stages,
                                                                "uHzb", 0u, true, false, false, false, false});
                m_MeshSet0Layout = meshLayout;

                GraphicsPipelineDesc gd{};
                gd.Kind = GraphicsPipelineKind::MeshFragment;
                gd.AmplificationShader = std::make_shared<const std::vector<uint8_t>>(taskBytes);
                gd.MeshShader = std::make_shared<const std::vector<uint8_t>>(msIt->second);
                gd.PixelShader = std::make_shared<const std::vector<uint8_t>>(fsIt->second);
                gd.DescriptorSetLayouts = {device.InternDescriptorSetLayout(meshLayout)};
                gd.Rasterization.cullMode = CullModeFlagBits::None;
                gd.DepthStencil.depthTestEnable = true;
                gd.DepthStencil.depthWriteEnable = true;
                gd.DepthStencil.depthCompareOp = CompareOp::GreaterOrEqual;
                DynamicStateInfo dyn{};
                dyn.states = {DynamicState::Viewport, DynamicState::Scissor};
                gd.DynamicState = dyn;
                gd.DebugName = "ClusterLOD_MeshRasterHW";
                m_MeshPipeline = device.InternGraphicsPipeline(std::move(gd));
                m_MeshPipelineReady = m_MeshPipeline.IsValid();
            }
        }
    }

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
    if (m_MeshPipelineReady && m_MeshPipeline.IsValid())
    {
        PipelineFormatKey meshKey{};
        meshKey.ColorFormats[0] = TextureFormat::R32G32_UINT;
        meshKey.ColorCount = 1u;
        meshKey.DepthFormat = TextureFormat::D32_FLOAT;
        meshKey.RasterizationSamples = 1u;
        device.RequestGraphicsPipeline(m_MeshPipeline, meshKey);
    }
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
    const bool runHzbP2 = inputs.EnableTwoPassHzbOcclusion && inputs.HzbTexture.IsValid();
    const RenderGraph::RGBuffer occlusionStatsBuf =
        runHzbP2 ? frame.CreateBuffer("CLODPipe.OcclusionStats",
                                      makeSsboDesc(sizeof(ClusterLODOcclusionStatsGPU), "CLODPipe.OcclusionStats"))
                 : RenderGraph::RGBuffer{};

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

    // 0. Clear VisBuffer & Retry/PageReq/OcclusionStats and initialize CullState.visibleCapacity (plus upstream gpuCandidateCount)
    frame.AddPass(
        "CLODPipe.ClearAndInit", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            if (srcCullStateBuf.IsValid())
                builder.Read(srcCullStateBuf, RenderGraph::RGBufferRead::CopySrc);
            builder.Write(visBuf, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(cullState, RenderGraph::RGBufferWrite::CopyDst);
            builder.Write(pageReqBuf, RenderGraph::RGBufferWrite::CopyDst);
            if (occlusionStatsBuf.IsValid())
                builder.Write(occlusionStatsBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [visBuf, visBufferBytes, cullState, pageReqBuf, occlusionStatsBuf, stateInitBuf, stateInitOffset,
         srcCullStateBuf](RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            ctx.Cmd->FillBuffer(ctx.GetBuffer(visBuf), 0u, visBufferBytes, 0u);
            ctx.Cmd->FillBuffer(ctx.GetBuffer(pageReqBuf), 0u, 256u * sizeof(uint32_t), 0u);
            if (occlusionStatsBuf.IsValid())
                ctx.Cmd->FillBuffer(ctx.GetBuffer(occlusionStatsBuf), 0u, sizeof(ClusterLODOcclusionStatsGPU), 0u);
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
    const RenderGraph::RGTexture phase1HzbTex =
        inputs.Phase1HzbTexture.IsValid()
            ? inputs.Phase1HzbTexture
            : (inputs.HzbTexture.IsValid() ? inputs.HzbTexture : fallbackHzbTex);
    const RenderGraph::RGTexture phase2HzbTex = inputs.HzbTexture.IsValid() ? inputs.HzbTexture : fallbackHzbTex;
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
            builder.Read(phase1HzbTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(cullState, RenderGraph::RGBufferWrite::Storage);
            builder.Write(visibleBuf, RenderGraph::RGBufferWrite::Storage);
            builder.Write(retryBuf, RenderGraph::RGBufferWrite::Storage);
            builder.Write(pageReqBuf, RenderGraph::RGBufferWrite::Storage);
        },
        [this, viewBuf, viewBytes, instancesBuf, instancesBytes, clustersBuf, clustersBytes, candidatesBuf,
         candidatesBytes, phase1HzbTex, cullState, visibleBuf, visibleBytes, retryBuf, retryBytes, pageReqBuf,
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
            wd.AddCombinedImageSampler("uHzb", ctx.GetTexture(phase1HzbTex), m_PointSampler);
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

    if (runHzbP2)
    {
        frame.AddComputePass(
            "CLODPipe.HzbOcclusionP2", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[HzbP2].Pipeline);
                builder.Read(viewBuf, RenderGraph::RGBufferRead::Uniform);
                builder.Read(instancesBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(clustersBuf, RenderGraph::RGBufferRead::Storage);
                builder.Read(phase2HzbTex, RenderGraph::RGTextureRead::Sampled);
                builder.Read(retryBuf, RenderGraph::RGBufferRead::Storage);
                builder.Write(cullState, RenderGraph::RGBufferWrite::Storage);
                builder.Write(visibleBuf, RenderGraph::RGBufferWrite::Storage);
                builder.Write(occlusionStatsBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, viewBuf, viewBytes, instancesBuf, instancesBytes, clustersBuf, clustersBytes, phase2HzbTex,
             cullState, visibleBuf, visibleBytes, retryBuf, retryBytes, occlusionStatsBuf,
             cullGroups](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[HzbP2];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "CLODPipe.HzbP2.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddUniformBuffer("uView", ctx.GetBuffer(viewBuf), 0u, viewBytes);
                wd.AddStorageBuffer("InstancesBlock", ctx.GetBuffer(instancesBuf), 0u, instancesBytes);
                wd.AddStorageBuffer("ClustersBlock", ctx.GetBuffer(clustersBuf), 0u, clustersBytes);
                wd.AddCombinedImageSampler("uHzbP2", ctx.GetTexture(phase2HzbTex), m_PointSampler);
                wd.AddStorageBuffer("CullStateBlock", ctx.GetBuffer(cullState), 0u, sizeof(ClusterLODCullStateGPU));
                wd.AddStorageBuffer("VisibleOutBlock", ctx.GetBuffer(visibleBuf), 0u, visibleBytes);
                wd.AddStorageBuffer("RetryInBlock", ctx.GetBuffer(retryBuf), 0u, retryBytes);
                wd.AddStorageBuffer("stats", ctx.GetBuffer(occlusionStatsBuf), 0u,
                                    sizeof(ClusterLODOcclusionStatsGPU));
                wd.Flush();

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(cullGroups, 1u, 1u);
            });
    }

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

    // 2. Depth atomicMax across SW micro-clusters + HW macro-clusters (Mesh Shaders when supported, else compute)
    const bool useMeshShaderHw = device.GetCapabilities().supportsMeshShaders && inputs.PreferMeshShaders && m_MeshPipelineReady;
    addRasterPass(RasterSw, "CLODPipe.RasterSwDepth", 0u, swGroups, 1u);
    if (!useMeshShaderHw)
        addRasterPass(RasterHw, "CLODPipe.RasterHwDepth", 0u, hwGroupsX, hwGroupsY);
    addRasterPass(RasterSw, "CLODPipe.RasterSwStamp", 1u, swGroups, 1u);
    if (!useMeshShaderHw)
    {
        addRasterPass(RasterHw, "CLODPipe.RasterHwStamp", 1u, hwGroupsX, hwGroupsY);
    }
    else
    {
        TextureDesc hwVisDesc{};
        hwVisDesc.width = width;
        hwVisDesc.height = height;
        hwVisDesc.mipLevels = 1u;
        hwVisDesc.arrayLayers = 1u;
        hwVisDesc.sampleCount = 1u;
        hwVisDesc.format = static_cast<uint32_t>(TextureFormat::R32G32_UINT);
        hwVisDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
        hwVisDesc.debugName = "CLODPipe.HwVisTex";
        const RenderGraph::RGTexture hwVisTex = frame.CreateTexture("CLODPipe.HwVisTex", hwVisDesc);

        TextureDesc hwDepthDesc{};
        hwDepthDesc.width = width;
        hwDepthDesc.height = height;
        hwDepthDesc.mipLevels = 1u;
        hwDepthDesc.arrayLayers = 1u;
        hwDepthDesc.sampleCount = 1u;
        hwDepthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        hwDepthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
        hwDepthDesc.debugName = "CLODPipe.HwDepthTex";
        const RenderGraph::RGTexture hwDepthTex = frame.CreateTexture("CLODPipe.HwDepthTex", hwDepthDesc);

        const uint32_t taskGroups = (std::min(candidateCount, visibleCapacity) + 31u) / 32u;
        frame.AddPass(
            "CLODPipe.MeshRasterHw", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_MeshPipeline);
                RenderGraph::RGAttachmentOps colorOps{};
                colorOps.Load = RenderGraph::RGLoadOp::Clear;
                colorOps.Store = RenderGraph::RGStoreOp::Store;
                builder.AttachColor(0u, hwVisTex, colorOps);

                RenderGraph::RGAttachmentOps depthOps{};
                depthOps.Load = RenderGraph::RGLoadOp::Clear;
                depthOps.Store = RenderGraph::RGStoreOp::DontCare;
                builder.AttachDepth(hwDepthTex, depthOps);

                builder.Read(viewBuf, RenderGraph::RGBufferRead::Uniform);
                builder.Read(instancesBuf, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(clustersBuf, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(verticesBuf, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(indicesBuf, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(cullState, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(visibleBuf, RenderGraph::RGBufferRead::MeshStorage);
                builder.Read(phase2HzbTex, RenderGraph::RGTextureRead::SampledMesh);
            },
            [this, viewBuf, viewBytes, instancesBuf, instancesBytes, clustersBuf, clustersBytes, verticesBuf,
             verticesBytes, indicesBuf, indicesBytes, cullState, visibleBuf, visibleBytes, phase2HzbTex,
             width, height, taskGroups](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl || taskGroups == 0u)
                    return;
                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_MeshPipeline);
                if (!pipe.IsValid())
                    return;
                const DescriptorWrite bindings[] = {
                    {.Binding = 0u, .Type = DescriptorType::UniformBuffer,
                     .Buffer = ctx.GetBuffer(viewBuf), .Offset = 0u, .Range = viewBytes},
                    {.Binding = 1u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(instancesBuf), .Offset = 0u, .Range = instancesBytes},
                    {.Binding = 2u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(clustersBuf), .Offset = 0u, .Range = clustersBytes},
                    {.Binding = 3u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(verticesBuf), .Offset = 0u, .Range = verticesBytes},
                    {.Binding = 4u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(indicesBuf), .Offset = 0u, .Range = indicesBytes},
                    {.Binding = 5u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(cullState), .Offset = 0u, .Range = sizeof(ClusterLODCullStateGPU)},
                    {.Binding = 6u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = ctx.GetBuffer(visibleBuf), .Offset = 0u, .Range = visibleBytes},
                    {.Binding = 7u, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = ctx.GetTexture(phase2HzbTex), .Sampler = m_PointSampler},
                };
                const DescriptorSetHandle set =
                    dev->GetOrCreateDescriptorSet(m_MeshSet0Layout, bindings, "CLODPipe.MeshRasterHw.Set0");
                if (!set.IsValid())
                    return;
                cl->SetPipeline(pipe);
                cl->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
                cl->SetScissor(0u, 0u, width, height);
                cl->BindDescriptorSet(0u, set, pipe);
                cl->DrawMeshTasks(taskGroups);
            });

        frame.AddComputePass(
            "CLODPipe.MergeHwVis", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[MergeHw].Pipeline);
                builder.Read(hwVisTex, RenderGraph::RGTextureRead::Sampled);
                builder.Write(visBuf, RenderGraph::RGBufferWrite::Storage);
            },
            [this, hwVisTex, visBuf, visBufferBytes, width, height, hwGroupsX, hwGroupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[MergeHw];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "CLODPipe.MergeHwVis.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uHwVisTex", ctx.GetTexture(hwVisTex), m_PointSampler);
                wd.AddStorageBuffer("VisBufferBlock", ctx.GetBuffer(visBuf), 0u, visBufferBytes);
                wd.Flush();

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                struct MergePC
                {
                    uint32_t Width;
                    uint32_t Height;
                    uint32_t Pad0;
                    uint32_t Pad1;
                } pc{width, height, 0u, 0u};
                cl->SetPipeline(pipe);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->SetPushConstants(pc);
                cl->Dispatch(hwGroupsX, hwGroupsY, 1u);
            });
    }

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
    out.Depth = shadeOut.Depth;
    out.NormalRoughness = shadeOut.NormalRoughness;
    out.VisBuffer = visBuf;
    out.CullStateBuffer = cullState;
    out.VisibleBuffer = visibleBuf;
    out.OcclusionStatsBuffer = occlusionStatsBuf;
    out.UsedMeshShaderHwPath = useMeshShaderHw;
    return out;
}

ClusterLODVisCompositeOutputs ClusterLODVisPipelineFeature::DeclareCompositePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture sceneColor,
    RenderGraph::RGTexture sceneDepth,
    RenderGraph::RGTexture clodColor,
    RenderGraph::RGTexture clodDepth,
    uint32_t width,
    uint32_t height)
{
    if (width == 0u || height == 0u || !sceneColor.IsValid() || !clodColor.IsValid() || !clodDepth.IsValid())
        return {};
    if (!EnsureResources(device))
        return {};

    TextureDesc colorDesc{};
    colorDesc.width = width;
    colorDesc.height = height;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                            TextureUsage::TransferSrc | TextureUsage::RenderTarget);
    colorDesc.debugName = "CLODPipe.CompositeColor";
    const RenderGraph::RGTexture outColor = frame.CreateTexture("CLODPipe.CompositeColor", colorDesc);

    TextureDesc depthDesc = colorDesc;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    depthDesc.debugName = "CLODPipe.CompositeDepth";
    const RenderGraph::RGTexture outDepth = frame.CreateTexture("CLODPipe.CompositeDepth", depthDesc);

    const bool hasSceneDepth = sceneDepth.IsValid();
    const RenderGraph::RGTexture boundSceneDepth = hasSceneDepth
        ? sceneDepth
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "CLODPipe.FallbackSceneDepth",
                                                                TextureFormat::R32_FLOAT);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    frame.AddComputePass(
        "CLODPipe.Composite", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Composite].Pipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(boundSceneDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(clodColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(clodDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outColor, RenderGraph::RGTextureWrite::Storage);
            builder.Write(outDepth, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, boundSceneDepth, clodColor, clodDepth, outColor, outDepth, width, height, hasSceneDepth,
         groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Composite];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "CLODPipe.Composite.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uSceneDepth", ctx.GetTexture(boundSceneDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uClodColor", ctx.GetTexture(clodColor), m_PointSampler);
            wd.AddCombinedImageSampler("uClodDepth", ctx.GetTexture(clodDepth), m_PointSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oCompositeColor",
                                                            ctx.GetTexture(outColor));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oCompositeDepth",
                                                            ctx.GetTexture(outDepth));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            struct CompositePC
            {
                uint32_t Width;
                uint32_t Height;
                uint32_t HasSceneDepth;
                uint32_t Pad0;
            } pc{width, height, hasSceneDepth ? 1u : 0u, 0u};
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->SetPushConstants(pc);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return {outColor, outDepth};
}

} // namespace GameEngine::Engine::Renderer
