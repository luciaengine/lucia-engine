#include "Engine/Rendering/WorldRadianceCacheFeature.h"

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

WorldRadianceCacheFeature::WorldRadianceCacheFeature() = default;
WorldRadianceCacheFeature::~WorldRadianceCacheFeature() = default;

void WorldRadianceCacheFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void WorldRadianceCacheFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_RtShadersReady = false;
    m_UsedRayQueryPath = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
}

bool WorldRadianceCacheFeature::EnsureResources(IDevice& device)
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
        "Shaders/gi_hashgrid_inject.shaderpkg",
        "Shaders/gi_hashgrid_resolve.shaderpkg",
        "Shaders/gi_screen_probes_trace.shaderpkg",
        "Shaders/gi_screen_probes_interpolate.shaderpkg",
        "Shaders/gi_screen_probes_trace_rt.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "GI_HashGrid_Inject",
        "GI_HashGrid_Resolve",
        "GI_ScreenProbes_Trace",
        "GI_ScreenProbes_Interpolate",
        "GI_ScreenProbes_TraceRT",
    };

    bool ok = true;
    bool rtOk = device.GetCapabilities().supportsRayQuery;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        const bool isRtVariant = (i == ScreenProbesTraceRT);
        if (isRtVariant && !device.GetCapabilities().supportsRayQuery)
            continue;

        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("WorldRadianceCacheFeature: failed to load {}: {}", paths[i], error);
            if (isRtVariant)
                rtOk = false;
            else
                ok = false;
            continue;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            if (isRtVariant)
                rtOk = false;
            else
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
            Logger::Log::Warning("WorldRadianceCacheFeature: layout failed for {}: {}", paths[i], error);
            if (isRtVariant)
                rtOk = false;
            else
                ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        if (!prog.Pipeline.IsValid())
        {
            if (isRtVariant)
                rtOk = false;
            else
                ok = false;
        }
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("GI.PointClamp"));

    m_RtShadersReady = rtOk;
    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void WorldRadianceCacheFeature::RequestPipelinesAhead(IDevice& device, bool enableRayQuery)
{
    if (!EnsureResources(device))
        return;
    const bool useRt = enableRayQuery && device.GetCapabilities().supportsRayQuery && m_RtShadersReady;
    const Program traceProg = useRt ? ScreenProbesTraceRT : ScreenProbesTrace;
    const Program selected[] = {HashGridInject, HashGridResolve, traceProg, ScreenProbesInterpolate};
    for (Program prog : selected)
    {
        if (m_Programs[prog].Pipeline.IsValid())
            device.RequestComputePipeline(m_Programs[prog].Pipeline);
    }
}

WorldRadianceCacheOutputs WorldRadianceCacheFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const WorldRadianceCacheInputs& inputs,
    const WorldRadianceCacheSettings& settings,
    RenderGraph::RGTexture explicitOutput)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        (!inputs.Depth.IsValid() && !inputs.WorldPosDepth.IsValid()) || !inputs.WorldNormal.IsValid() ||
        !inputs.AlbedoMetallic.IsValid() || !inputs.DirectLight.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint32_t tileSize = std::clamp(settings.TileSize, 8u, 8u);
    const uint32_t probeGridX = (width + tileSize - 1u) / tileSize;
    const uint32_t probeGridY = (height + tileSize - 1u) / tileSize;
    const uint32_t maxHashCells = std::max(1024u, settings.MaxHashCells);
    const uint64_t hashGridBytes = static_cast<uint64_t>(maxHashCells) * sizeof(RadianceGridCellGPU);
    const uint64_t probeBytes = static_cast<uint64_t>(probeGridX) * probeGridY * sizeof(ScreenProbeGPU);

    const bool providedHashGrid = inputs.HashGridBuffer.IsValid();
    const bool needsClear = settings.ResetCache || !providedHashGrid;

    RenderGraph::RGBuffer hashGrid = inputs.HashGridBuffer;
    if (!providedHashGrid)
    {
        BufferDesc hgDesc{};
        hgDesc.size = hashGridBytes;
        hgDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
        hgDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
        hgDesc.debugName = "GI.HashGrid";
        hashGrid = frame.CreateBuffer("GI.HashGrid", hgDesc);
    }

    BufferDesc probeDesc{};
    probeDesc.size = probeBytes;
    probeDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc);
    probeDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    probeDesc.debugName = "GI.ScreenProbes";
    const RenderGraph::RGBuffer probeBuffer = frame.CreateBuffer("GI.ScreenProbes", probeDesc);

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                          TextureUsage::TransferSrc);
    outDesc.debugName = "GI.IndirectLight";
    const RenderGraph::RGTexture indirectOut =
        explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("GI.IndirectLight", outDesc);

    const bool useDepth = inputs.Depth.IsValid();
    const RenderGraph::RGTexture worldPosDepth = useDepth ? inputs.Depth : inputs.WorldPosDepth;
    const RenderGraph::RGTexture worldNormal = inputs.WorldNormal;
    const RenderGraph::RGTexture albedoMetallic = inputs.AlbedoMetallic;
    const RenderGraph::RGTexture directLight = inputs.DirectLight;
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor.IsValid() ? inputs.SceneColor : inputs.DirectLight;
    const RenderGraph::RGTexture hzbTex = inputs.HZB;
    const RenderGraph::RGTexture prevIndirect = inputs.PrevIndirect;
    const bool hasPrevIndirect = prevIndirect.IsValid();
    const bool useHzb = settings.EnableScreenSpaceTrace && settings.EnableHzbTrace && hzbTex.IsValid();
    RenderGraph::RGTexture fallbackBlack;
    auto getFallbackBlack = [&]() -> RenderGraph::RGTexture
    {
        if (!fallbackBlack.IsValid())
            fallbackBlack = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "GI.FallbackBlack", TextureFormat::R16G16B16A16_FLOAT);
        return fallbackBlack;
    };
    const RenderGraph::RGTexture effectivePrevIndirect = hasPrevIndirect ? prevIndirect : getFallbackBlack();
    const RenderGraph::RGTexture effectiveHzb = useHzb ? hzbTex : getFallbackBlack();
    uint32_t hzbMipCount = 1u;
    uint32_t hzbWidth = width;
    uint32_t hzbHeight = height;
    if (useHzb)
    {
        const auto& hzbDesc = frame.Graph().ResourceDesc(hzbTex.Id);
        hzbMipCount = (inputs.HzbMipCount > 0u) ? inputs.HzbMipCount : std::max(1u, hzbDesc.MipLevels);
        hzbWidth = std::max(1u, hzbDesc.Width);
        hzbHeight = std::max(1u, hzbDesc.Height);
    }

    const glm::vec3 cameraPos = settings.CameraPos;
    const glm::vec3 skyRadiance = settings.SkyRadiance;
    const float baseCellSize = std::max(1e-4f, settings.BaseCellSize);
    const float temporalAlpha = std::clamp(settings.TemporalAlpha, 0.01f, 1.0f);
    const uint32_t maxAgeFrames = settings.MaxAgeFrames;
    const uint32_t raysPerProbe = std::max(1u, settings.RaysPerProbe);
    const float maxTraceDist = std::max(baseCellSize, settings.MaxTraceDistance);
    const uint32_t frameIndex = settings.FrameIndex;
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;
    const glm::uvec2 screenSize(width, height);
    const glm::uvec2 probeGridSize(probeGridX, probeGridY);

    auto traceUpload = frame.AllocUpload<GiScreenProbeTraceParamsGPU>();
    if (!traceUpload.Valid())
        return {};
    traceUpload.Ptr->ViewProj = settings.ViewProj;
    traceUpload.Ptr->CameraPosAndBaseCellSize = glm::vec4(cameraPos, baseCellSize);
    traceUpload.Ptr->SkyRadianceAndMaxDist = glm::vec4(skyRadiance, maxTraceDist);
    traceUpload.Ptr->ScreenTraceParams = glm::vec4(
        settings.EnableScreenSpaceTrace ? 1.0f : 0.0f,
        std::max(0.25f, settings.ScreenTraceMaxDistance),
        std::max(0.05f, settings.ScreenTraceThickness),
        static_cast<float>(std::clamp(settings.ScreenTraceSteps, 4u, 32u)));
    traceUpload.Ptr->ScreenAndProbeGrid = glm::uvec4(width, height, probeGridX, probeGridY);
    traceUpload.Ptr->Counts = glm::uvec4(tileSize, maxHashCells, raysPerProbe, frameIndex);
    traceUpload.Ptr->HzbParams = useHzb
        ? glm::vec4(1.0f, static_cast<float>(hzbMipCount - 1u), static_cast<float>(hzbWidth),
                    static_cast<float>(hzbHeight))
        : glm::vec4(0.0f);
    traceUpload.Ptr->InvViewProj = settings.InvViewProj;
    traceUpload.Ptr->DepthFlags = glm::vec4(useDepth ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    const BufferHandle traceParamsBuf = traceUpload.Buffer;
    const uint64_t traceParamsOffset = traceUpload.Offset;

    struct GiWorldPosUnprojGPU
    {
        glm::mat4 InvViewProj{1.0f};
        glm::mat4 PrevInvViewProj{1.0f};
        glm::vec4 CameraPosAndFlags{0.0f};
        glm::vec4 PrevCameraPosAndFlags{0.0f};
    };
    static_assert(sizeof(GiWorldPosUnprojGPU) == 160, "GiWorldPosUnprojGPU must stay 160 bytes for GLSL std140 parity");
    auto unprojUpload = frame.AllocUpload<GiWorldPosUnprojGPU>();
    if (!unprojUpload.Valid())
        return {};
    unprojUpload.Ptr->InvViewProj = settings.InvViewProj;
    unprojUpload.Ptr->PrevInvViewProj = settings.InvViewProj;
    unprojUpload.Ptr->CameraPosAndFlags = glm::vec4(cameraPos, useDepth ? 1.0f : 0.0f);
    unprojUpload.Ptr->PrevCameraPosAndFlags = glm::vec4(cameraPos, useDepth ? 1.0f : 0.0f);
    const BufferHandle unprojBuf = unprojUpload.Buffer;
    const uint64_t unprojOffset = unprojUpload.Offset;

    // 0. Optional hash-grid clear on first frame / reset
    if (needsClear)
    {
        frame.AddPass(
            "GI.HashGridClear", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.Write(hashGrid, RenderGraph::RGBufferWrite::CopyDst);
            },
            [hashGrid, hashGridBytes](RenderGraph::RGContext& ctx)
            {
                if (ctx.Cmd)
                    ctx.Cmd->FillBuffer(ctx.GetBuffer(hashGrid), 0u, hashGridBytes, 0u);
            });
    }

    // 1. Inject direct + multi-bounce indirect surface radiance into world hash grid
    frame.AddComputePass(
        "GI.HashGridInject", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[HashGridInject].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldNormal, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(directLight, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevIndirect, RenderGraph::RGTextureRead::Sampled);
            builder.Write(hashGrid, RenderGraph::RGBufferWrite::Storage);
        },
        [this, worldPosDepth, worldNormal, albedoMetallic, directLight, effectivePrevIndirect, hashGrid,
         hashGridBytes, unprojBuf, unprojOffset, cameraPos, baseCellSize, screenSize, maxHashCells, frameIndex,
         groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[HashGridInject];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "GI.HashGridInject.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosTex", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldNormalTex", ctx.GetTexture(worldNormal), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoTex", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddCombinedImageSampler("uDirectLightTex", ctx.GetTexture(directLight), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevIndirectTex", ctx.GetTexture(effectivePrevIndirect), m_PointSampler);
            wd.AddStorageBuffer("HashGridBuffer", ctx.GetBuffer(hashGrid), 0u, hashGridBytes);
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(GiWorldPosUnprojGPU));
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
                    pc.Add("cameraPos", cameraPos);
                    pc.Add("baseCellSize", baseCellSize);
                    pc.Add("screenSize", screenSize);
                    pc.Add("maxHashCells", maxHashCells);
                    pc.Add("frameIndex", frameIndex);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    // 2. Resolve hash-grid accumulators, blend temporal EMA, and evict stale cells
    const uint32_t resolveGroups = (maxHashCells + 63u) / 64u;
    frame.AddComputePass(
        "GI.HashGridResolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[HashGridResolve].Pipeline);
            builder.Write(hashGrid, RenderGraph::RGBufferWrite::Storage);
        },
        [this, hashGrid, hashGridBytes, maxHashCells, frameIndex, maxAgeFrames, temporalAlpha,
         resolveGroups](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[HashGridResolve];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "GI.HashGridResolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddStorageBuffer("HashGridBuffer", ctx.GetBuffer(hashGrid), 0u, hashGridBytes);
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
                    pc.Add("maxHashCells", maxHashCells);
                    pc.Add("frameIndex", frameIndex);
                    pc.Add("maxAgeFrames", maxAgeFrames);
                    pc.Add("temporalAlpha", temporalAlpha);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(resolveGroups, 1u, 1u);
        });

    const TlasSlotHandle tlasSlot = inputs.TlasSlot;
    const RenderGraph::RGAccelerationStructure tlasRG = inputs.TlasRG;
    const bool useRayQuery =
        settings.EnableRayQuery && tlasSlot.IsValid() && tlasRG.IsValid() &&
        device.GetCapabilities().supportsRayQuery && m_RtShadersReady;
    m_UsedRayQueryPath = useRayQuery;
    const Program traceProg = useRayQuery ? ScreenProbesTraceRT : ScreenProbesTrace;

    // 3. Place screen probes per 8x8 tile and trace stratified hemisphere rays (RT / screen-space + hash grid)
    frame.AddComputePass(
        "GI.ScreenProbesTrace", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[traceProg].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldNormal, RenderGraph::RGTextureRead::Sampled);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveHzb, RenderGraph::RGTextureRead::Sampled);
            builder.Read(hashGrid, RenderGraph::RGBufferRead::Storage);
            if (useRayQuery && tlasRG.IsValid())
                builder.Read(tlasRG);
            builder.Write(probeBuffer, RenderGraph::RGBufferWrite::Storage);
        },
        [this, traceProg, worldPosDepth, worldNormal, sceneColor, effectiveHzb, hashGrid, hashGridBytes, probeBuffer,
         probeBytes, traceParamsBuf, traceParamsOffset, useRayQuery, tlasSlot, probeGridX,
         probeGridY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[traceProg];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "GI.ScreenProbesTrace.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosTex", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldNormalTex", ctx.GetTexture(worldNormal), m_PointSampler);
            wd.AddStorageBuffer("HashGridBuffer", ctx.GetBuffer(hashGrid), 0u, hashGridBytes);
            wd.AddStorageBuffer("ScreenProbeBuffer", ctx.GetBuffer(probeBuffer), 0u, probeBytes);
            wd.AddCombinedImageSampler("uSceneColorTex", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddUniformBuffer("uTraceParams", traceParamsBuf, traceParamsOffset, sizeof(GiScreenProbeTraceParamsGPU));
            wd.AddCombinedImageSampler("uHzbTex", ctx.GetTexture(effectiveHzb), m_PointSampler);
            if (useRayQuery && !wd.TryAddAccelerationStructure("uTlas", tlasSlot))
                return;
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(probeGridX, probeGridY, 1u);
        });

    // 4. Spatially interpolate screen-probe L1 SH irradiance to full resolution
    frame.AddComputePass(
        "GI.ScreenProbesInterpolate", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[ScreenProbesInterpolate].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldNormal, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(probeBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Write(indirectOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, worldPosDepth, worldNormal, albedoMetallic, probeBuffer, probeBytes, unprojBuf, unprojOffset, indirectOut,
         screenSize, probeGridSize, tileSize, baseCellSize, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[ScreenProbesInterpolate];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "GI.ScreenProbesInterpolate.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosTex", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldNormalTex", ctx.GetTexture(worldNormal), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoTex", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddStorageBuffer("ScreenProbeBuffer", ctx.GetBuffer(probeBuffer), 0u, probeBytes);
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(GiWorldPosUnprojGPU));
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oIndirectOut",
                                                            ctx.GetTexture(indirectOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (prog.Meta && !prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("screenSize", screenSize);
                    pc.Add("probeGridSize", probeGridSize);
                    pc.Add("tileSize", tileSize);
                    pc.Add("baseCellSize", baseCellSize);
                    pc.Add("_pad", glm::vec2(0.0f));
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    WorldRadianceCacheOutputs out{};
    out.IndirectLight = indirectOut;
    out.HashGridBuffer = hashGrid;
    out.ScreenProbeBuffer = probeBuffer;
    out.ProbeGridWidth = probeGridX;
    out.ProbeGridHeight = probeGridY;
    return out;
}

} // namespace GameEngine::Engine::Renderer
