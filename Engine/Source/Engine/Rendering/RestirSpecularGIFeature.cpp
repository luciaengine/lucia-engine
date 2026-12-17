#include "Engine/Rendering/RestirSpecularGIFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/WorldRadianceCache.h"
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

RestirSpecularGIFeature::RestirSpecularGIFeature() = default;
RestirSpecularGIFeature::~RestirSpecularGIFeature() = default;

void RestirSpecularGIFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void RestirSpecularGIFeature::ResetCachedResources()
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

bool RestirSpecularGIFeature::EnsureResources(IDevice& device)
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
        "Shaders/restir_specular_trace.shaderpkg",
        "Shaders/restir_specular_reuse.shaderpkg",
        "Shaders/restir_specular_resolve.shaderpkg",
        "Shaders/restir_specular_trace_rt.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "ReSTIRSpec_Trace",
        "ReSTIRSpec_Reuse",
        "ReSTIRSpec_Resolve",
        "ReSTIRSpec_TraceRT",
    };

    bool ok = true;
    bool rtOk = device.GetCapabilities().supportsRayQuery;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        const bool isRtVariant = (i == TraceRT);
        if (isRtVariant && !device.GetCapabilities().supportsRayQuery)
            continue;

        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("RestirSpecularGIFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("RestirSpecularGIFeature: layout failed for {}: {}", paths[i], error);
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
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("ReSTIRSpec.PointClamp"));

    m_RtShadersReady = rtOk;
    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void RestirSpecularGIFeature::RequestPipelinesAhead(IDevice& device, bool enableSpatial, bool enableRayQuery)
{
    if (!EnsureResources(device))
        return;
    const bool useRt = enableRayQuery && device.GetCapabilities().supportsRayQuery && m_RtShadersReady;
    const Program traceProg = useRt ? TraceRT : Trace;
    if (m_Programs[traceProg].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[traceProg].Pipeline);
    if (enableSpatial && m_Programs[Reuse].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Reuse].Pipeline);
    if (m_Programs[Resolve].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Resolve].Pipeline);
}

RestirSpecularGIOutputs RestirSpecularGIFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const RestirSpecularGIInputs& inputs,
    const RestirSpecularSettings& settings,
    RenderGraph::RGTexture explicitOutput,
    RenderGraph::RGBuffer explicitReservoirsOut)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        (!inputs.Depth.IsValid() && !inputs.WorldPosDepth.IsValid()) || !inputs.NormalRoughness.IsValid() ||
        !inputs.AlbedoMetallic.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint64_t pixelCount = static_cast<uint64_t>(width) * height;
    const uint64_t reservoirBytes = pixelCount * sizeof(RestirSpecularReservoirGPU);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    BufferDesc resDesc{};
    resDesc.size = reservoirBytes;
    resDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    resDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    resDesc.debugName = "ReSTIRSpec.Reservoirs";

    const bool doSpatial = settings.EnableSpatialReuse && settings.SpatialNeighbors > 0u;
    const RenderGraph::RGBuffer traceRes = (!doSpatial && explicitReservoirsOut.IsValid())
        ? explicitReservoirsOut
        : frame.CreateBuffer("ReSTIRSpec.TraceReservoirs", resDesc);
    const RenderGraph::RGBuffer finalRes = doSpatial
        ? (explicitReservoirsOut.IsValid() ? explicitReservoirsOut : frame.CreateBuffer("ReSTIRSpec.FinalReservoirs", resDesc))
        : traceRes;

    TextureDesc colorDesc{};
    colorDesc.width = width;
    colorDesc.height = height;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                          TextureUsage::TransferSrc);
    colorDesc.debugName = "ReSTIRSpec.SpecularRadiance";
    const RenderGraph::RGTexture specularOut =
        explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("ReSTIRSpec.SpecularRadiance", colorDesc);

    const bool useDepth = inputs.Depth.IsValid();
    const bool usePrevDepth = inputs.PrevDepth.IsValid();
    const RenderGraph::RGTexture worldPosDepth = useDepth ? inputs.Depth : inputs.WorldPosDepth;
    const RenderGraph::RGTexture normalRoughness = inputs.NormalRoughness;
    const RenderGraph::RGTexture albedoMetallic = inputs.AlbedoMetallic;
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor;
    const RenderGraph::RGTexture motionVectors = inputs.MotionVectors;
    const RenderGraph::RGBuffer hashGrid = inputs.HashGridBuffer;
    const uint64_t hashGridBytes = inputs.HashGridBytes;
    const RenderGraph::RGBuffer prevReservoirs = inputs.PrevReservoirs;
    const RenderGraph::RGTexture prevWorldPosDepth = usePrevDepth ? inputs.PrevDepth : inputs.PrevWorldPosDepth;
    const RenderGraph::RGTexture prevNormalRoughness = inputs.PrevNormalRoughness;

    const bool hasSceneColor = sceneColor.IsValid();
    const bool hasMotion = motionVectors.IsValid();
    const bool hasHashGrid = hashGrid.IsValid() && hashGridBytes >= sizeof(RadianceGridCellGPU) && settings.MaxHashCells > 0u;
    const bool hasHistory = settings.EnableTemporalReuse && prevReservoirs.IsValid() &&
                            (usePrevDepth || inputs.PrevWorldPosDepth.IsValid()) && prevNormalRoughness.IsValid();
    RenderGraph::RGTexture fallbackZero;
    auto getFallbackZero = [&]() -> RenderGraph::RGTexture
    {
        if (!fallbackZero.IsValid())
            fallbackZero = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "ReSTIRSpec.FallbackZero", TextureFormat::R16G16B16A16_FLOAT);
        return fallbackZero;
    };
    const RenderGraph::RGTexture effectiveSceneColor = hasSceneColor ? sceneColor : getFallbackZero();
    const RenderGraph::RGTexture effectiveMotion = hasMotion ? motionVectors : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevWorldPos = hasHistory ? prevWorldPosDepth : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevNormRough = hasHistory ? prevNormalRoughness : getFallbackZero();
    const RenderGraph::RGBuffer effectiveHashGrid = hasHashGrid
        ? hashGrid
        : Pipeline::Nodes::Detail::CreateZeroFallbackBuffer(
              frame, "ReSTIRSpec.FallbackHashGrid", sizeof(RadianceGridCellGPU));
    const RenderGraph::RGBuffer effectivePrevReservoirs = hasHistory
        ? prevReservoirs
        : Pipeline::Nodes::Detail::CreateZeroFallbackBuffer(
              frame, "ReSTIRSpec.FallbackReservoir", sizeof(RestirSpecularReservoirGPU));

    auto paramsUpload = frame.AllocUpload<RestirSpecularParamsGPU>();
    if (!paramsUpload.Valid())
        return {};
    paramsUpload.Ptr->ViewProj = settings.ViewProj;
    paramsUpload.Ptr->CameraPosAndBaseCellSize = glm::vec4(settings.CameraPos, std::max(1e-4f, settings.BaseCellSize));
    paramsUpload.Ptr->SkyRadianceAndMaxDist = glm::vec4(settings.SkyRadiance, std::max(0.25f, settings.MaxHashTraceDistance));
    paramsUpload.Ptr->TraceParams = glm::vec4(
        (settings.EnableScreenSpaceTrace && hasSceneColor) ? 1.0f : 0.0f,
        std::max(0.25f, settings.ScreenTraceMaxDistance),
        std::max(0.05f, settings.ScreenTraceThickness),
        std::clamp(settings.RoughnessCutoff, 0.05f, 1.0f));
    paramsUpload.Ptr->ReuseParams = glm::vec4(
        std::max(1.0f, settings.SpatialRadiusPixels),
        static_cast<float>(std::max(1u, settings.MaxTemporalM)),
        std::max(0.01f, settings.RoughnessRejectThreshold),
        std::max(1.0f, settings.JacobianClampMax));
    paramsUpload.Ptr->Counts = glm::uvec4(width, height, hasHashGrid ? settings.MaxHashCells : 0u, settings.FrameIndex);
    paramsUpload.Ptr->InvViewProj = settings.InvViewProj;
    paramsUpload.Ptr->PrevInvViewProj = settings.PrevInvViewProj;
    paramsUpload.Ptr->PrevCameraPosAndFlags = glm::vec4(settings.PrevCameraPos, usePrevDepth ? 1.0f : 0.0f);
    paramsUpload.Ptr->DepthFlags = glm::vec4(useDepth ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;

    const TlasSlotHandle tlasSlot = inputs.TlasSlot;
    const RenderGraph::RGAccelerationStructure tlasRG = inputs.TlasRG;
    const bool useRayQuery =
        settings.EnableRayQuery && tlasSlot.IsValid() && tlasRG.IsValid() &&
        device.GetCapabilities().supportsRayQuery && m_RtShadersReady;
    m_UsedRayQueryPath = useRayQuery;
    const Program traceProg = useRayQuery ? TraceRT : Trace;

    // 1. 1-spp GGX VNDF reflection trace (RT / screen-space + hash-grid fallback) & temporal reuse
    frame.AddComputePass(
        "ReSTIRSpec.Trace", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[traceProg].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveSceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveMotion, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveHashGrid, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectivePrevReservoirs, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectivePrevWorldPos, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevNormRough, RenderGraph::RGTextureRead::Sampled);
            if (useRayQuery && tlasRG.IsValid())
                builder.Read(tlasRG);
            builder.Write(traceRes, RenderGraph::RGBufferWrite::Storage);
        },
        [this, traceProg, worldPosDepth, normalRoughness, albedoMetallic, effectiveSceneColor, effectiveMotion, effectiveHashGrid,
         hashGridBytes, effectivePrevReservoirs, effectivePrevWorldPos, effectivePrevNormRough, traceRes, paramsBuf,
         paramsOffset, reservoirBytes, hasHashGrid, hasHistory, useRayQuery, tlasSlot, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[traceProg];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "ReSTIRSpec.Trace.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(effectiveSceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(effectiveMotion), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevWorldPosDepth", ctx.GetTexture(effectivePrevWorldPos), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevNormalRoughness", ctx.GetTexture(effectivePrevNormRough), m_PointSampler);
            wd.AddStorageBuffer(
                "uHashGrid", ctx.GetBuffer(effectiveHashGrid), 0u,
                hasHashGrid ? hashGridBytes : sizeof(RadianceGridCellGPU));
            wd.AddStorageBuffer(
                "uPrevReservoirs", ctx.GetBuffer(effectivePrevReservoirs), 0u,
                hasHistory ? reservoirBytes : sizeof(RestirSpecularReservoirGPU));
            wd.AddStorageBuffer("uOutReservoirs", ctx.GetBuffer(traceRes), 0u, reservoirBytes);
            wd.AddUniformBuffer("uSpec", paramsBuf, paramsOffset, sizeof(RestirSpecularParamsGPU));
            if (useRayQuery && !wd.TryAddAccelerationStructure("uTlas", tlasSlot))
                return;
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
                    pc.Add("hasHistory", hasHistory ? 1u : 0u);
                    pc.Add("hasHashGrid", hasHashGrid ? 1u : 0u);
                    pc.Add("_pad0", 0u);
                    pc.Add("_pad1", 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    // 2. Optional spatial reservoir reuse with Jacobian + roughness rejection
    if (doSpatial)
    {
        const uint32_t neighborCount = std::min(6u, settings.SpatialNeighbors);
        frame.AddComputePass(
            "ReSTIRSpec.Reuse", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Reuse].Pipeline);
                builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
                builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
                builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
                builder.Read(traceRes, RenderGraph::RGBufferRead::Storage);
                builder.Write(finalRes, RenderGraph::RGBufferWrite::Storage);
            },
            [this, worldPosDepth, normalRoughness, albedoMetallic, traceRes, finalRes, paramsBuf, paramsOffset,
             reservoirBytes, neighborCount, groupsX, groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Reuse];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "ReSTIRSpec.Reuse.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
                wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
                wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
                wd.AddStorageBuffer("uInReservoirs", ctx.GetBuffer(traceRes), 0u, reservoirBytes);
                wd.AddStorageBuffer("uOutReservoirs", ctx.GetBuffer(finalRes), 0u, reservoirBytes);
                wd.AddUniformBuffer("uSpec", paramsBuf, paramsOffset, sizeof(RestirSpecularParamsGPU));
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
                        pc.Add("spatialNeighbors", neighborCount);
                        pc.Add("_pad0", 0u);
                        pc.Add("_pad1", 0u);
                        pc.Add("_pad2", 0u);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
    }

    // 3. Final glossy/specular BRDF resolve
    frame.AddComputePass(
        "ReSTIRSpec.Resolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Resolve].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(finalRes, RenderGraph::RGBufferRead::Storage);
            builder.Write(specularOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, worldPosDepth, normalRoughness, albedoMetallic, finalRes, specularOut, paramsBuf, paramsOffset,
         reservoirBytes, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Resolve];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "ReSTIRSpec.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddStorageBuffer("uReservoirs", ctx.GetBuffer(finalRes), 0u, reservoirBytes);
            wd.AddUniformBuffer("uSpec", paramsBuf, paramsOffset, sizeof(RestirSpecularParamsGPU));
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oSpecularOut",
                                                            ctx.GetTexture(specularOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return {specularOut, finalRes};
}

} // namespace GameEngine::Engine::Renderer
