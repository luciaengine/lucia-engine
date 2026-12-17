#include "Engine/Rendering/RestirDirectLightingFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Mathematics/HalfFloat.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

RestirDirectLightingFeature::RestirDirectLightingFeature() = default;
RestirDirectLightingFeature::~RestirDirectLightingFeature() = default;

void RestirDirectLightingFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void RestirDirectLightingFeature::OnViewReleased(ViewId view)
{
    m_ViewHistories.Erase(view);
}

void RestirDirectLightingFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_RtShadersReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
    m_ViewHistories.Clear();
}

bool RestirDirectLightingFeature::EnsureResources(IDevice& device)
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
        "Shaders/restir_di_initial.shaderpkg",
        "Shaders/restir_di_spatial.shaderpkg",
        "Shaders/restir_di_resolve.shaderpkg",
        "Shaders/restir_di_denoise.shaderpkg",
        "Shaders/restir_di_initial_rt.shaderpkg",
        "Shaders/restir_di_resolve_rt.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "ReSTIR_DI_Initial",
        "ReSTIR_DI_Spatial",
        "ReSTIR_DI_Resolve",
        "ReSTIR_DI_Denoise",
        "ReSTIR_DI_InitialRT",
        "ReSTIR_DI_ResolveRT",
    };

    bool baseOk = true;
    bool rtOk = device.GetCapabilities().supportsRayQuery;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        const bool isRtVariant = (i >= InitialRT);
        if (isRtVariant && !device.GetCapabilities().supportsRayQuery)
            continue;

        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            if (isRtVariant)
                rtOk = false;
            else
                baseOk = false;
            Logger::Log::Warning("RestirDirectLightingFeature: failed to load {}: {}", paths[i], error);
            continue;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            if (isRtVariant)
                rtOk = false;
            else
                baseOk = false;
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
            if (isRtVariant)
                rtOk = false;
            else
                baseOk = false;
            Logger::Log::Warning("RestirDirectLightingFeature: layout failed for {}: {}", paths[i], error);
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        if (!prog.Pipeline.IsValid())
        {
            if (isRtVariant)
                rtOk = false;
            else
                baseOk = false;
        }
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("ReSTIR.PointClamp"));

    m_RtShadersReady = rtOk;
    m_ShadersReady = baseOk && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void RestirDirectLightingFeature::RequestPipelinesAhead(IDevice& device, bool enableRayQuery, bool enableDenoise)
{
    if (!EnsureResources(device))
        return;
    const bool useRayQuery = enableRayQuery && device.GetCapabilities().supportsRayQuery && m_RtShadersReady;
    const Program initialProg = useRayQuery ? InitialRT : Initial;
    const Program resolveProg = useRayQuery ? ResolveRT : Resolve;
    const Program selected[] = {initialProg, Spatial, resolveProg};
    for (Program prog : selected)
    {
        if (m_Programs[prog].Pipeline.IsValid())
            device.RequestComputePipeline(m_Programs[prog].Pipeline);
    }
    if (enableDenoise && m_Programs[Denoise].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Denoise].Pipeline);
}

RenderGraph::RGBuffer RestirDirectLightingFeature::UploadLightBvh(
    RenderGraph::RGFrame& frame,
    std::span<const RestirLightBvhNodeGPU> nodes,
    uint32_t activeLightCount,
    uint64_t* outBytes)
{
    const uint32_t nodeCount = static_cast<uint32_t>(nodes.size());
    const uint64_t bytes =
        sizeof(RestirLightBvhHeaderGPU) + std::max<uint64_t>(nodeCount, 1u) * sizeof(RestirLightBvhNodeGPU);
    if (outBytes)
        *outBytes = bytes;

    const auto upload = frame.AllocUpload(bytes, 16u);
    if (!upload.Valid())
        return {};
    std::memset(upload.Ptr, 0, bytes);
    RestirLightBvhHeaderGPU header{};
    header.NodeCount = nodeCount;
    header.ActiveLightCount = activeLightCount;
    header.RootIndex = 0u;
    std::memcpy(upload.Ptr, &header, sizeof(header));
    if (nodeCount > 0u)
    {
        std::memcpy(static_cast<uint8_t*>(upload.Ptr) + sizeof(RestirLightBvhHeaderGPU), nodes.data(),
                    uint64_t(nodeCount) * sizeof(RestirLightBvhNodeGPU));
    }

    BufferDesc bvhDesc{};
    bvhDesc.size = bytes;
    bvhDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    bvhDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    bvhDesc.debugName = "ReSTIR.LightBvh";
    const RenderGraph::RGBuffer bvhBuf = frame.CreateBuffer("ReSTIR.LightBvh", bvhDesc);
    frame.AddPass(
        "ReSTIR.UploadLightBvh", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.Write(bvhBuf, RenderGraph::RGBufferWrite::CopyDst);
        },
        [upload, bvhBuf, bytes](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->CopyBuffer(upload.Buffer, ctx.GetBuffer(bvhBuf), bytes, upload.Offset, 0u);
        });
    return bvhBuf;
}

RestirDiOutputs RestirDirectLightingFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const RestirDiInputs& inputs,
    const RestirDiSettings& settings,
    RenderGraph::RGTexture explicitOutput,
    RenderGraph::RGBuffer explicitReservoirsOut)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        (!inputs.Depth.IsValid() && !inputs.WorldPosDepth.IsValid()) || !inputs.NormalRoughness.IsValid() ||
        !inputs.AlbedoMetallic.IsValid() || !inputs.LightBuffer.IsValid() || inputs.LightBufferBytes == 0u)
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint64_t pixelCount = static_cast<uint64_t>(width) * height;
    const uint64_t reservoirBytes = pixelCount * sizeof(RestirReservoir);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    BufferDesc resDesc{};
    resDesc.size = reservoirBytes;
    resDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    resDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    resDesc.debugName = "ReSTIR.Reservoirs";

    const bool doSpatial = settings.EnableSpatialReuse && settings.SpatialNeighbors > 0u;
    const RenderGraph::RGBuffer initialRes =
        (!doSpatial && explicitReservoirsOut.IsValid())
            ? explicitReservoirsOut
            : frame.CreateBuffer("ReSTIR.InitialReservoirs", resDesc);
    const RenderGraph::RGBuffer finalRes = doSpatial
        ? (explicitReservoirsOut.IsValid() ? explicitReservoirsOut : frame.CreateBuffer("ReSTIR.SpatialReservoirs", resDesc))
        : initialRes;

    TextureDesc colorDesc{};
    colorDesc.width = width;
    colorDesc.height = height;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                            TextureUsage::TransferSrc | TextureUsage::RenderTarget);
    colorDesc.debugName = "ReSTIR.DirectLighting";

    const RenderGraph::RGTexture resolvedTex = settings.EnableDenoise
        ? frame.CreateTexture("ReSTIR.RawDirect", colorDesc)
        : (explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("ReSTIR.DirectLighting", colorDesc));

    const bool useDepth = inputs.Depth.IsValid();
    const bool usePrevDepth = inputs.PrevDepth.IsValid();
    const bool hasHistory = settings.EnableTemporalReuse && inputs.PrevReservoirs.IsValid() &&
                            (usePrevDepth || inputs.PrevWorldPosDepth.IsValid()) && inputs.PrevNormalRoughness.IsValid();
    const uint32_t candidateCount = std::max(1u, settings.CandidateCount);
    const uint32_t maxTemporalM = std::max(1u, settings.MaxTemporalM);
    const uint32_t frameIndex = settings.FrameIndex;
    const RenderGraph::RGTexture worldPosDepth = useDepth ? inputs.Depth : inputs.WorldPosDepth;
    const RenderGraph::RGTexture normalRoughness = inputs.NormalRoughness;
    const RenderGraph::RGTexture albedoMetallic = inputs.AlbedoMetallic;
    const RenderGraph::RGBuffer lightBuffer = inputs.LightBuffer;
    const uint64_t lightBufferBytes = inputs.LightBufferBytes;
    constexpr uint64_t kFallbackBvhBytes = sizeof(RestirLightBvhHeaderGPU) + sizeof(RestirLightBvhNodeGPU);
    const bool hasLightBvh = inputs.LightBvhBuffer.IsValid() && inputs.LightBvhBufferBytes >= sizeof(RestirLightBvhHeaderGPU);
    const RenderGraph::RGBuffer lightBvhBuffer = hasLightBvh
        ? inputs.LightBvhBuffer
        : Pipeline::Nodes::Detail::CreateZeroFallbackBuffer(frame, "ReSTIR.FallbackLightBvh", kFallbackBvhBytes);
    const uint64_t lightBvhBytes = hasLightBvh ? inputs.LightBvhBufferBytes : kFallbackBvhBytes;
    const uint32_t enableSpecFlag = settings.EnablePbrSpecular ? 1u : 0u;
    const RenderGraph::RGBuffer prevReservoirs = inputs.PrevReservoirs;
    const RenderGraph::RGTexture prevWorldPosDepth = usePrevDepth ? inputs.PrevDepth : inputs.PrevWorldPosDepth;
    const RenderGraph::RGTexture prevNormalRoughness = inputs.PrevNormalRoughness;
    const RenderGraph::RGTexture shadowVisibilityMask = inputs.ShadowVisibilityMask;
    const TlasSlotHandle tlasSlot = inputs.TlasSlot;
    const RenderGraph::RGAccelerationStructure tlasRG = inputs.TlasRG;
    const bool useShadowMask = settings.EnableVisibility && shadowVisibilityMask.IsValid();
    const RenderGraph::RGBuffer effectivePrevReservoirs = hasHistory
        ? prevReservoirs
        : Pipeline::Nodes::Detail::CreateZeroFallbackBuffer(
              frame, "ReSTIR.FallbackReservoir", sizeof(RestirReservoir));
    RenderGraph::RGTexture fallbackGbuffer;
    auto getFallbackGbuffer = [&]() -> RenderGraph::RGTexture
    {
        if (!fallbackGbuffer.IsValid())
            fallbackGbuffer = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "ReSTIR.FallbackGBuffer", TextureFormat::R16G16B16A16_FLOAT);
        return fallbackGbuffer;
    };
    const RenderGraph::RGTexture effectivePrevWorldPos =
        hasHistory ? prevWorldPosDepth : getFallbackGbuffer();
    const RenderGraph::RGTexture effectivePrevNormalRough =
        hasHistory ? prevNormalRoughness : getFallbackGbuffer();
    RenderGraph::RGTexture effectiveShadowMask = shadowVisibilityMask;
    if (!useShadowMask)
    {
        RenderGraph::RGClearValue whiteClear{};
        whiteClear.Color = ColorLinear{1.0f, 1.0f, 1.0f, 1.0f};
        effectiveShadowMask = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
            frame, "ReSTIR.FallbackWhite", TextureFormat::R16G16B16A16_FLOAT, whiteClear);
    }
    const bool useRayQuery =
        settings.EnableRayQueryVisibility && tlasSlot.IsValid() && device.GetCapabilities().supportsRayQuery &&
        m_RtShadersReady;
    const bool useScreenShadows = !useRayQuery && settings.EnableScreenSpaceShadows;
    const Program initialProg = useRayQuery ? InitialRT : Initial;
    const Program resolveProg = useRayQuery ? ResolveRT : Resolve;

    auto visUpload = frame.AllocUpload<RestirVisibilityParamsGPU>();
    if (!visUpload.Valid())
        return {};
    visUpload.Ptr->ViewProj = settings.ViewProj;
    visUpload.Ptr->ShadowParams = glm::vec4(
        useShadowMask ? 1.0f : 0.0f,
        useScreenShadows ? 1.0f : 0.0f,
        std::max(0.25f, settings.ShadowRayMaxDistance),
        std::max(0.05f, settings.ShadowRayThickness));
    visUpload.Ptr->ShadowCounts = glm::uvec4(
        std::clamp(settings.ShadowRaySteps, 4u, 32u),
        useRayQuery ? 1u : 0u,
        std::bit_cast<uint32_t>(std::max(1e-4f, settings.RayQueryNormalBias)),
        0u);
    const BufferHandle visParamsBuf = visUpload.Buffer;
    const uint64_t visParamsOffset = visUpload.Offset;

    struct RestirWorldPosUnprojGPU
    {
        glm::mat4 InvViewProj{1.0f};
        glm::mat4 PrevInvViewProj{1.0f};
        glm::vec4 CameraPosAndFlags{0.0f};
        glm::vec4 PrevCameraPosAndFlags{0.0f};
    };
    static_assert(sizeof(RestirWorldPosUnprojGPU) == 160u,
                  "RestirWorldPosUnprojGPU must stay 160 bytes for GLSL std140 parity");
    auto unprojUpload = frame.AllocUpload<RestirWorldPosUnprojGPU>();
    if (!unprojUpload.Valid())
        return {};
    unprojUpload.Ptr->InvViewProj = settings.InvViewProj;
    unprojUpload.Ptr->PrevInvViewProj = settings.PrevInvViewProj;
    unprojUpload.Ptr->CameraPosAndFlags = glm::vec4(settings.CameraPosRel, useDepth ? 1.0f : 0.0f);
    unprojUpload.Ptr->PrevCameraPosAndFlags = glm::vec4(settings.PrevCameraPosRel, usePrevDepth ? 1.0f : 0.0f);
    const BufferHandle unprojBuf = unprojUpload.Buffer;
    const uint64_t unprojOffset = unprojUpload.Offset;

    // 1. Initial RIS candidates + Temporal Reservoir Resampling + Visibility check
    frame.AddComputePass(
        "ReSTIR.Initial", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[initialProg].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(lightBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(lightBvhBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectivePrevReservoirs, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectivePrevWorldPos, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevNormalRough, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (useRayQuery && tlasRG.IsValid())
                builder.Read(tlasRG);
            builder.Write(initialRes, RenderGraph::RGBufferWrite::Storage);
        },
        [this, initialProg, worldPosDepth, normalRoughness, albedoMetallic, lightBuffer, lightBufferBytes,
         lightBvhBuffer, lightBvhBytes, effectivePrevReservoirs, effectivePrevWorldPos, effectivePrevNormalRough,
         effectiveShadowMask, useRayQuery, tlasSlot, visParamsBuf, visParamsOffset, unprojBuf, unprojOffset, initialRes,
         hasHistory, reservoirBytes, width, height, candidateCount, maxTemporalM, frameIndex, enableSpecFlag, groupsX,
         groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[initialProg];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "ReSTIR.Initial.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddStorageBuffer("uLights", ctx.GetBuffer(lightBuffer), 0u, lightBufferBytes);
            wd.AddStorageBuffer("uLightBvh", ctx.GetBuffer(lightBvhBuffer), 0u, lightBvhBytes);
            wd.AddStorageBuffer("uPrevReservoirs", ctx.GetBuffer(effectivePrevReservoirs), 0u,
                                hasHistory ? reservoirBytes : sizeof(RestirReservoir));
            wd.AddCombinedImageSampler("uPrevWorldPosDepth", ctx.GetTexture(effectivePrevWorldPos), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevNormalRoughness", ctx.GetTexture(effectivePrevNormalRough), m_PointSampler);
            wd.AddStorageBuffer("uOutReservoirs", ctx.GetBuffer(initialRes), 0u, reservoirBytes);
            wd.AddCombinedImageSampler("uShadowMask", ctx.GetTexture(effectiveShadowMask), m_PointSampler);
            wd.AddUniformBuffer("uVisParams", visParamsBuf, visParamsOffset, sizeof(RestirVisibilityParamsGPU));
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(RestirWorldPosUnprojGPU));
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
                    pc.Add("width", width);
                    pc.Add("height", height);
                    pc.Add("candidateCount", candidateCount);
                    pc.Add("maxTemporalM", maxTemporalM);
                    pc.Add("frameIndex", frameIndex);
                    pc.Add("hasHistory", hasHistory ? 1u : 0u);
                    pc.Add("_pad0", enableSpecFlag);
                    pc.Add("_pad1", 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    // 2. Optional unbiased spatial reservoir reuse
    if (doSpatial)
    {
        const uint32_t neighborCount = std::min(7u, settings.SpatialNeighbors);
        const float radiusPx = std::max(1.0f, settings.SpatialRadiusPixels);
        frame.AddComputePass(
            "ReSTIR.Spatial", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Spatial].Pipeline);
                builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
                builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
                builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
                builder.Read(lightBuffer, RenderGraph::RGBufferRead::Storage);
                builder.Read(initialRes, RenderGraph::RGBufferRead::Storage);
                builder.Write(finalRes, RenderGraph::RGBufferWrite::Storage);
            },
            [this, worldPosDepth, normalRoughness, albedoMetallic, lightBuffer, lightBufferBytes, initialRes,
             finalRes, unprojBuf, unprojOffset, reservoirBytes, width, height, neighborCount, radiusPx, frameIndex,
             enableSpecFlag, groupsX, groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Spatial];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "ReSTIR.Spatial.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
                wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
                wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
                wd.AddStorageBuffer("uLights", ctx.GetBuffer(lightBuffer), 0u, lightBufferBytes);
                wd.AddStorageBuffer("uInReservoirs", ctx.GetBuffer(initialRes), 0u, reservoirBytes);
                wd.AddStorageBuffer("uOutReservoirs", ctx.GetBuffer(finalRes), 0u, reservoirBytes);
                wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(RestirWorldPosUnprojGPU));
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
                        pc.Add("neighborCount", neighborCount);
                        pc.Add("radiusPx", radiusPx);
                        pc.Add("frameIndex", frameIndex);
                        pc.Add("_pad0", enableSpecFlag);
                        pc.Add("_pad1", 0u);
                        pc.Add("_pad2", 0u);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
    }

    // 3. Final direct radiance shading pass from chosen reservoir samples
    frame.AddComputePass(
        "ReSTIR.Resolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[resolveProg].Pipeline);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            builder.Read(albedoMetallic, RenderGraph::RGTextureRead::Sampled);
            builder.Read(lightBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(finalRes, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectiveShadowMask, RenderGraph::RGTextureRead::Sampled);
            if (useRayQuery && tlasRG.IsValid())
                builder.Read(tlasRG);
            builder.Write(resolvedTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, resolveProg, worldPosDepth, normalRoughness, albedoMetallic, lightBuffer, lightBufferBytes, finalRes,
         resolvedTex, effectiveShadowMask, useRayQuery, tlasSlot, visParamsBuf, visParamsOffset, unprojBuf, unprojOffset,
         reservoirBytes, width, height, enableSpecFlag, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[resolveProg];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "ReSTIR.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
            wd.AddCombinedImageSampler("uAlbedoMetallic", ctx.GetTexture(albedoMetallic), m_PointSampler);
            wd.AddStorageBuffer("uLights", ctx.GetBuffer(lightBuffer), 0u, lightBufferBytes);
            wd.AddStorageBuffer("uReservoirs", ctx.GetBuffer(finalRes), 0u, reservoirBytes);
            wd.AddCombinedImageSampler("uShadowMask", ctx.GetTexture(effectiveShadowMask), m_PointSampler);
            wd.AddUniformBuffer("uVisParams", visParamsBuf, visParamsOffset, sizeof(RestirVisibilityParamsGPU));
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(RestirWorldPosUnprojGPU));
            if (useRayQuery && !wd.TryAddAccelerationStructure("uTlas", tlasSlot))
                return;
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uDirectOut",
                                                            ctx.GetTexture(resolvedTex));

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
                    pc.Add("_pad0", enableSpecFlag);
                    pc.Add("_pad1", 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    RenderGraph::RGTexture outColor = resolvedTex;
    if (settings.EnableDenoise)
    {
        const RenderGraph::RGTexture ping = frame.CreateTexture("ReSTIR.DenoisePing", colorDesc);
        const RenderGraph::RGTexture finalOut =
            explicitOutput.IsValid() ? explicitOutput : frame.CreateTexture("ReSTIR.DirectLighting", colorDesc);

        auto addDenoisePass = [this, worldPosDepth, normalRoughness, unprojBuf, unprojOffset, width, height, groupsX,
                               groupsY](RenderGraph::RGFrame& rgFrame, const char* passName, uint32_t stepSize,
                                        RenderGraph::RGTexture inTex, RenderGraph::RGTexture dstTex)
        {
            rgFrame.AddComputePass(
                passName, PassPhase::kDefault,
                [&](RenderGraph::RGPassBuilder& builder)
                {
                    builder.UsePipeline(m_Programs[Denoise].Pipeline);
                    builder.Read(inTex, RenderGraph::RGTextureRead::Sampled);
                    builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
                    builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
                    builder.Write(dstTex, RenderGraph::RGTextureWrite::Storage);
                },
                [this, inTex, worldPosDepth, normalRoughness, unprojBuf, unprojOffset, dstTex, width, height, stepSize,
                 groupsX, groupsY](RenderGraph::RGContext& ctx)
                {
                    IDevice* dev = ctx.GetDevice();
                    CommandList* cl = ctx.Cmd;
                    if (!dev || !cl)
                        return;
                    const ComputeProgram& prog = m_Programs[Denoise];
                    DescriptorSetDesc dsDesc{};
                    dsDesc.layout = prog.Set0Layout;
                    dsDesc.transient = true;
                    dsDesc.debugName = "ReSTIR.Denoise.Set0";
                    const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                    if (!ds.IsValid())
                        return;

                    NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                    wd.AddCombinedImageSampler("uDirectIn", ctx.GetTexture(inTex), m_PointSampler);
                    wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
                    wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
                    wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(RestirWorldPosUnprojGPU));
                    wd.Flush();
                    Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uDirectOut",
                                                                    ctx.GetTexture(dstTex));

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
                            pc.Add("stepSize", stepSize);
                            pc.Add("_pad0", 0u);
                            pc.Flush(cl);
                        }
                    }
                    cl->BindDescriptorSet(0u, ds, pipe);
                    cl->Dispatch(groupsX, groupsY, 1u);
                });
        };

        addDenoisePass(frame, "ReSTIR.Denoise0", 1u, resolvedTex, ping);
        addDenoisePass(frame, "ReSTIR.Denoise1", 2u, ping, finalOut);
        outColor = finalOut;
    }

    return {outColor, finalRes};
}

RestirDiOutputs RestirDirectLightingFeature::DeclarePassesWithViewHistory(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    ViewId viewId,
    const RestirDiInputs& inputs,
    const RestirDiSettings& settings,
    RenderGraph::RGTexture explicitOutput)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        (!inputs.Depth.IsValid() && !inputs.WorldPosDepth.IsValid()) || !inputs.NormalRoughness.IsValid() ||
        !inputs.AlbedoMetallic.IsValid() || !inputs.LightBuffer.IsValid() || inputs.LightBufferBytes == 0u)
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint64_t reservoirBytes = static_cast<uint64_t>(width) * height * sizeof(RestirReservoir);
    const ViewHistoryState* existingHist = m_ViewHistories.Find(viewId);
    const ViewHistoryState prevHist = existingHist ? *existingHist : ViewHistoryState{};
    const uint32_t writeSlot = prevHist.HasPrevFrame ? (1u - prevHist.PrevSlot) : 0u;
    const uint32_t readSlot = 1u - writeSlot;

    const std::string viewPrefix = "ReSTIR.Hist." + std::to_string(static_cast<uint64_t>(viewId)) + ".";
    const std::string writeResName = viewPrefix + "Res." + std::to_string(writeSlot);
    const std::string readResName = viewPrefix + "Res." + std::to_string(readSlot);
    const std::string writeDepthName = viewPrefix + "Depth." + std::to_string(writeSlot);
    const std::string readDepthName = viewPrefix + "Depth." + std::to_string(readSlot);
    const std::string writeNormName = viewPrefix + "Norm." + std::to_string(writeSlot);
    const std::string readNormName = viewPrefix + "Norm." + std::to_string(readSlot);

    BufferDesc resDesc{};
    resDesc.size = reservoirBytes;
    resDesc.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferSrc | BufferUsage::TransferDst);
    resDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    resDesc.debugName = "ReSTIR.PersistentReservoirs";

    const bool useDepth = inputs.Depth.IsValid();
    const RenderGraph::RGTexture curDepthSrc = useDepth ? inputs.Depth : inputs.WorldPosDepth;
    const RenderGraph::RGTexture curNormSrc = inputs.NormalRoughness;
    const RenderGraph::RGResourceDesc& curDepthDesc = frame.Graph().ResourceDesc(curDepthSrc.Id);
    const RenderGraph::RGResourceDesc& curNormDesc = frame.Graph().ResourceDesc(curNormSrc.Id);

    const uint32_t resolvedDepthFormat =
        (curDepthDesc.Format != 0u)
            ? curDepthDesc.Format
            : static_cast<uint32_t>(useDepth ? TextureFormat::R32_FLOAT : TextureFormat::R16G16B16A16_FLOAT);
    const uint32_t resolvedNormFormat =
        (curNormDesc.Format != 0u) ? curNormDesc.Format : static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    const uint32_t depthSamples = std::max(1u, curDepthDesc.SampleCount);
    const uint32_t normSamples = std::max(1u, curNormDesc.SampleCount);
    const bool depthHistIsDepth = IsDepthFormat(static_cast<TextureFormat>(resolvedDepthFormat));
    const bool normHistIsDepth = IsDepthFormat(static_cast<TextureFormat>(resolvedNormFormat));
    const bool canCopyHistory =
        (depthSamples == 1u) && (normSamples == 1u) && (!depthHistIsDepth || !normHistIsDepth);

    TextureDesc depthHistDesc{};
    depthHistDesc.width = (curDepthDesc.Width > 0u) ? curDepthDesc.Width : width;
    depthHistDesc.height = (curDepthDesc.Height > 0u) ? curDepthDesc.Height : height;
    depthHistDesc.mipLevels = 1u;
    depthHistDesc.arrayLayers = 1u;
    depthHistDesc.sampleCount = 1u;
    depthHistDesc.format = resolvedDepthFormat;
    depthHistDesc.sampledInGeneralLayout = curDepthDesc.SampledInGeneralLayout;
    depthHistDesc.usage = static_cast<uint32_t>(
        TextureUsage::ShaderResource | TextureUsage::TransferDst | TextureUsage::TransferSrc |
        (depthHistIsDepth ? TextureUsage::DepthStencil : TextureUsage::None));
    depthHistDesc.debugName = "ReSTIR.PersistentDepth";

    TextureDesc normHistDesc{};
    normHistDesc.width = (curNormDesc.Width > 0u) ? curNormDesc.Width : width;
    normHistDesc.height = (curNormDesc.Height > 0u) ? curNormDesc.Height : height;
    normHistDesc.mipLevels = 1u;
    normHistDesc.arrayLayers = 1u;
    normHistDesc.sampleCount = 1u;
    normHistDesc.format = resolvedNormFormat;
    normHistDesc.sampledInGeneralLayout = curNormDesc.SampledInGeneralLayout;
    normHistDesc.usage = static_cast<uint32_t>(
        TextureUsage::ShaderResource | TextureUsage::TransferDst | TextureUsage::TransferSrc |
        (normHistIsDepth ? TextureUsage::DepthStencil : TextureUsage::None));
    normHistDesc.debugName = "ReSTIR.PersistentNorm";

    bool writeResZero = false;
    const RenderGraph::RGBuffer writeRes =
        frame.ImportPersistentBuffer(writeResName.c_str(), resDesc, &writeResZero);
    if (writeResZero)
        frame.AddBufferZeroInit(writeRes, "ReSTIR.HistZeroInit");

    RenderGraph::RGTexture writeDepth{};
    RenderGraph::RGTexture writeNorm{};
    if (canCopyHistory)
    {
        writeDepth = frame.ImportPersistentTexture(writeDepthName.c_str(), depthHistDesc);
        writeNorm = frame.ImportPersistentTexture(writeNormName.c_str(), normHistDesc);
    }

    RestirDiInputs localInputs = inputs;
    RestirDiSettings localSettings = settings;
    if (settings.EnableTemporalReuse && canCopyHistory && prevHist.HasPrevFrame && prevHist.Width == width &&
        prevHist.Height == height && prevHist.DepthFormat == resolvedDepthFormat &&
        prevHist.NormFormat == resolvedNormFormat)
    {
        bool resZero = false;
        bool depthFresh = false;
        bool normFresh = false;
        const RenderGraph::RGBuffer readRes = frame.ImportPersistentBuffer(readResName.c_str(), resDesc, &resZero);
        const RenderGraph::RGTexture readDepth =
            frame.ImportPersistentTexture(readDepthName.c_str(), depthHistDesc, &depthFresh);
        const RenderGraph::RGTexture readNorm =
            frame.ImportPersistentTexture(readNormName.c_str(), normHistDesc, &normFresh);
        if (!resZero && !depthFresh && !normFresh && readRes.IsValid() && readDepth.IsValid() && readNorm.IsValid())
        {
            localInputs.PrevReservoirs = readRes;
            if (useDepth)
                localInputs.PrevDepth = readDepth;
            else
                localInputs.PrevWorldPosDepth = readDepth;
            localInputs.PrevNormalRoughness = readNorm;
            localSettings.PrevInvViewProj = prevHist.PrevInvViewProj;
            localSettings.PrevCameraPosRel = prevHist.PrevCameraPosRel;
        }
    }

    const RestirDiOutputs out = DeclarePasses(frame, device, localInputs, localSettings, explicitOutput, writeRes);
    if (!out.DirectLighting.IsValid())
        return out;

    if (canCopyHistory && writeDepth.IsValid() && writeNorm.IsValid())
    {
        frame.AddPass(
            "ReSTIR.CaptureHistory", PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.Read(curDepthSrc, RenderGraph::RGTextureRead::CopySrc);
                builder.Read(curNormSrc, RenderGraph::RGTextureRead::CopySrc);
                builder.Write(writeDepth, RenderGraph::RGTextureWrite::CopyDst);
                builder.Write(writeNorm, RenderGraph::RGTextureWrite::CopyDst);
            },
            [curDepthSrc, curNormSrc, writeDepth, writeNorm](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd)
                    return;
                ctx.Cmd->CopyTexture(ctx.GetTexture(curDepthSrc), ctx.GetTexture(writeDepth));
                ctx.Cmd->CopyTexture(ctx.GetTexture(curNormSrc), ctx.GetTexture(writeNorm));
            });

        frame.MarkPersistentTextureInitialized(writeDepth);
        frame.MarkPersistentTextureInitialized(writeNorm);
        frame.MarkOutput(writeRes);
        frame.MarkOutput(writeDepth, RenderGraph::RGImageLayout::ShaderReadOnly);
        frame.MarkOutput(writeNorm, RenderGraph::RGImageLayout::ShaderReadOnly);

        ViewHistoryState& nextHist = m_ViewHistories.GetOrInsert(viewId);
        nextHist.HasPrevFrame = true;
        nextHist.Width = width;
        nextHist.Height = height;
        nextHist.PrevSlot = writeSlot;
        nextHist.DepthFormat = resolvedDepthFormat;
        nextHist.NormFormat = resolvedNormFormat;
        nextHist.PrevInvViewProj = settings.InvViewProj;
        nextHist.PrevCameraPosRel = settings.CameraPosRel;
    }
    else
    {
        frame.MarkOutput(writeRes);
        m_ViewHistories.Erase(viewId);
    }

    return out;
}

} // namespace GameEngine::Engine::Renderer
