#include "Engine/Rendering/ClusterLOD/ClusterLODVisMaterialShadeFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Core/ViewParamsLayout.h"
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

ClusterLODVisMaterialShadeFeature::ClusterLODVisMaterialShadeFeature() = default;
ClusterLODVisMaterialShadeFeature::~ClusterLODVisMaterialShadeFeature() = default;

void ClusterLODVisMaterialShadeFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void ClusterLODVisMaterialShadeFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    m_BindlessShadeReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
    m_LinearSampler = {};
    m_FallbackCube = {};
}

bool ClusterLODVisMaterialShadeFeature::EnsureResources(IDevice& device)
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
    std::string reason;
    if (!ClusterLODSoftwareRasterizer::IsDeviceSupported(device, kClusterLODVisPipelineMinStorageBuffers, &reason))
    {
        Logger::Log::Warning("ClusterLODVisMaterialShadeFeature: disabled on this device ({})", reason);
        return false;
    }

    constexpr std::array<const char*, ProgramCount> paths = {
        "Shaders/cluster_lod_vis_classify.shaderpkg",
        "Shaders/cluster_lod_vis_shade.shaderpkg",
        "Shaders/cluster_lod_vis_shade_bindless.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "CLOD_VisClassify",
        "CLOD_VisShade",
        "CLOD_VisShadeBindless",
    };

    bool baseOk = true;
    bool bindlessOk = device.GetCapabilities().supportsBindlessResources;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        const bool isBindlessVariant = (i == ShadeBindless);
        if (isBindlessVariant && !device.GetCapabilities().supportsBindlessResources)
            continue;

        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            if (isBindlessVariant)
                bindlessOk = false;
            else
                baseOk = false;
            Logger::Log::Warning("ClusterLODVisMaterialShadeFeature: failed to load {}: {}", paths[i], error);
            continue;
        }
        const auto cs = pkg.stageBytes.find("cs");
        if (cs == pkg.stageBytes.end() || cs->second.empty())
        {
            if (isBindlessVariant)
                bindlessOk = false;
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
            if (setIndex == 0u)
            {
                for (auto& binding : layout.bindings)
                {
                    if (binding.type == DescriptorType::CombinedImageSampler || binding.type == DescriptorType::Texture)
                        binding.imageFilterableFloat = true;
                }
                prog.Set0Layout = layout;
            }
            else if (setIndex == 1u && isBindlessVariant && device.GetCapabilities().supportsBindlessResources)
            {
                layout = TextureService::GetBindlessTextureSetLayout(
                    std::max<uint32_t>(1u, device.GetCapabilities().maxBindlessTextures));
            }
        };
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(
                device, *prog.Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
        {
            if (isBindlessVariant)
                bindlessOk = false;
            else
                baseOk = false;
            Logger::Log::Warning("ClusterLODVisMaterialShadeFeature: layout failed for {}: {}", paths[i], error);
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        if (!prog.Pipeline.IsValid())
        {
            if (isBindlessVariant)
                bindlessOk = false;
            else
                baseOk = false;
        }
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("CLODVisShade.PointClamp"));
    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device.CreateSampler(SamplerDesc::MaterialLinearClamp("CLODVisShade.LinearClamp"));

    m_BindlessShadeReady = bindlessOk;
    m_ShadersReady = baseOk && m_PointSampler.IsValid() && m_LinearSampler.IsValid();
    return m_ShadersReady;
}

void ClusterLODVisMaterialShadeFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    const bool useBindless = device.GetCapabilities().supportsBindlessResources && m_BindlessShadeReady;
    const Program shadeProg = useBindless ? ShadeBindless : Shade;
    if (m_Programs[Classify].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Classify].Pipeline);
    if (m_Programs[shadeProg].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[shadeProg].Pipeline);
}

ClusterLODVisShadeOutputs ClusterLODVisMaterialShadeFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const ClusterLODVisShadeInputs& inputs,
    const ClusterLODVisShadeSettings& settings)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        !inputs.ViewBuffer.IsValid() || !inputs.InstancesBuffer.IsValid() ||
        !inputs.ClustersBuffer.IsValid() || !inputs.VerticesBuffer.IsValid() ||
        !inputs.IndicesBuffer.IsValid() || !inputs.VisibleBuffer.IsValid() ||
        !inputs.VisBuffer.IsValid() || !inputs.MaterialsBuffer.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint32_t tilesX = (width + 7u) / 8u;
    const uint32_t tilesY = (height + 7u) / 8u;
    const uint32_t maxTiles = std::max(1u, tilesX * tilesY);
    const uint64_t tileBytes = static_cast<uint64_t>(maxTiles) * sizeof(ClusterLODVisTileRecord);
    constexpr uint64_t kIndirectArgsBytes = 16u;

    BufferDesc tileDesc{};
    tileDesc.size = tileBytes;
    tileDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    tileDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    tileDesc.debugName = "CLOD.VisTiles";
    const RenderGraph::RGBuffer tileListRg = frame.CreateBuffer("CLOD.VisTiles", tileDesc);

    BufferDesc argsDesc{};
    argsDesc.size = kIndirectArgsBytes;
    argsDesc.usage =
        static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::Indirect | BufferUsage::TransferDst |
                              BufferUsage::TransferSrc);
    argsDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    argsDesc.debugName = "CLOD.VisIndirectArgs";
    const RenderGraph::RGBuffer indirectArgsRg = frame.CreateBuffer("CLOD.VisIndirectArgs", argsDesc);

    auto makeOutTex = [&](const char* name, TextureFormat fmt)
    {
        TextureDesc td{};
        td.width = width;
        td.height = height;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(fmt);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                         TextureUsage::TransferSrc);
        td.debugName = name;
        return frame.CreateTexture(name, td);
    };

    const RenderGraph::RGTexture shadedOut = [&]()
    {
        TextureDesc td{};
        td.width = width;
        td.height = height;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                         TextureUsage::TransferSrc | TextureUsage::RenderTarget);
        td.debugName = "CLOD.ShadedColor";
        return frame.CreateTexture("CLOD.ShadedColor", td);
    }();
    const RenderGraph::RGTexture depthOut = makeOutTex("CLOD.Depth", TextureFormat::R32_FLOAT);
    const RenderGraph::RGTexture normRoughOut = makeOutTex("CLOD.NormalRoughness", TextureFormat::R16G16B16A16_FLOAT);

    const DescriptorSetHandle bindlessSet = inputs.BindlessSet;
    const bool useBindless =
        bindlessSet.IsValid() && device.GetCapabilities().supportsBindlessResources && m_BindlessShadeReady;
    const Program shadeProg = useBindless ? ShadeBindless : Shade;

    const bool hasClusteredLights = inputs.HasClusteredLights &&
        inputs.LightIndexBuffer.IsValid() && inputs.ClusterBuffer.IsValid() &&
        inputs.ClusterParamsBuffer.IsValid() && inputs.LightBuffer.IsValid() &&
        inputs.ViewParamsBuffer.IsValid();
    const bool hasIbl = inputs.HasIblIrradiance && inputs.IblIrradiance.IsValid();
    const bool hasDdgi = inputs.HasDdgiIrradiance && inputs.DdgiIrradiance.IsValid();
    const bool hasSpotShadow = inputs.HasLocalShadows && inputs.SpotShadowMap.IsValid() &&
        ((inputs.SpotShadowDataBuffer.IsValid() && inputs.SpotShadowDataBytes > 0u) ||
         (inputs.SpotShadowDataRaw.IsValid() && inputs.SpotShadowDataBytes > 0u));
    const bool hasPointShadow = inputs.HasLocalShadows && inputs.PointShadowMap.IsValid() &&
        ((inputs.PointShadowDataBuffer.IsValid() && inputs.PointShadowDataBytes > 0u) ||
         (inputs.PointShadowDataRaw.IsValid() && inputs.PointShadowDataBytes > 0u));
    const bool hasLocalShadows = hasSpotShadow || hasPointShadow;
    const bool hasWrcGi = inputs.HasWrcGi && inputs.WrcIrradiance.IsValid();
    const bool hasRestirDirect = inputs.HasRestirDirect && inputs.RestirDirect.IsValid();
    const bool hasRestirSpecular = inputs.HasRestirSpecular && inputs.RestirSpecular.IsValid();

    uint32_t shadeFlags = 0u;
    if (useBindless) shadeFlags |= kClusterLODShadeFlagBindless;
    if (hasClusteredLights) shadeFlags |= kClusterLODShadeFlagClusteredLights;
    const bool hasIblSpec = inputs.HasIblSpecular && inputs.IblPrefilter.IsValid() && inputs.IblBrdfLut.IsValid();
    if (hasIbl) shadeFlags |= kClusterLODShadeFlagIbl;
    if (hasDdgi) shadeFlags |= kClusterLODShadeFlagDdgi;
    if (hasIblSpec) shadeFlags |= kClusterLODShadeFlagIblSpecular;
    if (hasLocalShadows) shadeFlags |= kClusterLODShadeFlagLocalShadows;
    if (hasWrcGi) shadeFlags |= kClusterLODShadeFlagWrcGi;
    if (hasRestirDirect) shadeFlags |= kClusterLODShadeFlagRestirDirect;
    if (hasRestirSpecular) shadeFlags |= kClusterLODShadeFlagRestirSpecular;

    ClusterLODVisShadeParamsGPU params = inputs.Params;
    params.ViewportAndMaterialCount[0] = width;
    params.ViewportAndMaterialCount[1] = height;
    params.ViewportAndMaterialCount[2] = std::max(1u, inputs.MaterialCount);
    params.ViewportAndMaterialCount[3] = shadeFlags;
    const bool hasVsm = settings.UseVirtualShadowMask && inputs.VirtualShadowMask.IsValid();
    params.SunColorAndHasVsm[3] = hasVsm ? 1.0f : 0.0f;

    auto paramsAlloc = frame.AllocUpload<ClusterLODVisShadeParamsGPU>();
    if (!paramsAlloc.Valid())
        return {};
    *paramsAlloc.Ptr = params;
    const BufferHandle paramsBuf = paramsAlloc.Buffer;
    const uint64_t paramsOffset = paramsAlloc.Offset;

    const RenderGraph::RGTexture effectiveVsmMask = hasVsm
        ? inputs.VirtualShadowMask
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
              frame, "CLODVisShade.FallbackVsmMask", TextureFormat::R32_UINT);
    const RenderGraph::RGTexture effectiveDdgi = hasDdgi
        ? inputs.DdgiIrradiance
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
              frame, "CLODVisShade.FallbackDdgi", TextureFormat::R16G16B16A16_FLOAT);

    auto makeFallbackCube = [&](const char* texName, const char* passName)
    {
        TextureDesc cd{};
        cd.width = 1u;
        cd.height = 1u;
        cd.depth = 1u;
        cd.mipLevels = 1u;
        cd.arrayLayers = 6u;
        cd.sampleCount = 1u;
        cd.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        cd.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        cd.flags = TextureCreateFlags::CubeCompatible;
        cd.debugName = texName;
        const auto cube = frame.CreateTexture(texName, cd);
        const auto zeroUp = frame.AllocUpload(48u, 16u);
        if (zeroUp.Valid())
        {
            std::memset(zeroUp.Ptr, 0, 48u);
            frame.AddPass(
                passName, PassPhase::kDefault,
                [cube](RenderGraph::RGPassBuilder& b)
                { b.Write(cube, RenderGraph::RGTextureWrite::CopyDst); },
                [cube, zeroUp](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const TextureHandle tex = ctx.GetTexture(cube);
                    for (uint32_t face = 0u; face < 6u; ++face)
                        ctx.Cmd->CopyBufferToTextureSubresource(zeroUp.Buffer, tex, 0u, face, 1u, 1u, zeroUp.Offset + face * 8u);
                });
        }
        return cube;
    };
    const RenderGraph::RGTexture effectiveIbl =
        hasIbl ? inputs.IblIrradiance : makeFallbackCube("CLODVisShade.FallbackCube", "CLODVisShade.ClearFallbackCube");
    const RenderGraph::RGTexture effectiveIblPrefilter =
        hasIblSpec ? inputs.IblPrefilter
                   : makeFallbackCube("CLODVisShade.FallbackPrefilter", "CLODVisShade.ClearFallbackPrefilter");
    const RenderGraph::RGTexture effectiveBrdfLut =
        hasIblSpec ? inputs.IblBrdfLut
                   : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                         frame, "CLODVisShade.FallbackBrdfLut", TextureFormat::R16G16B16A16_FLOAT);

    auto makeFallbackTex2DArray = [&](const char* texName, const char* passName)
    {
        TextureDesc ad{};
        ad.width = 1u;
        ad.height = 1u;
        ad.depth = 1u;
        ad.mipLevels = 1u;
        ad.arrayLayers = 6u;
        ad.sampleCount = 1u;
        ad.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
        ad.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
        ad.flags = TextureCreateFlags::ForceArrayView;
        ad.debugName = texName;
        const auto arr = frame.CreateTexture(texName, ad);
        const auto zeroUp = frame.AllocUpload(24u, 16u);
        if (zeroUp.Valid())
        {
            std::memset(zeroUp.Ptr, 0, 24u);
            frame.AddPass(
                passName, PassPhase::kDefault,
                [arr](RenderGraph::RGPassBuilder& b)
                { b.Write(arr, RenderGraph::RGTextureWrite::CopyDst); },
                [arr, zeroUp](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const TextureHandle tex = ctx.GetTexture(arr);
                    for (uint32_t layer = 0u; layer < 6u; ++layer)
                        ctx.Cmd->CopyBufferToTextureSubresource(zeroUp.Buffer, tex, 0u, layer, 1u, 1u, zeroUp.Offset + layer * 4u);
                });
        }
        return arr;
    };
    const RenderGraph::RGTexture effectiveSpotShadowMap =
        hasSpotShadow ? inputs.SpotShadowMap
                      : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                            frame, "CLODVisShade.FallbackSpotShadow", TextureFormat::R32_FLOAT);
    const RenderGraph::RGTexture effectivePointShadowMap =
        hasPointShadow ? inputs.PointShadowMap
                       : makeFallbackTex2DArray("CLODVisShade.FallbackPointShadow",
                                                "CLODVisShade.ClearFallbackPointShadow");
    const RenderGraph::RGTexture effectiveWrcGi =
        hasWrcGi ? inputs.WrcIrradiance
                 : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                       frame, "CLODVisShade.FallbackWrcGi", TextureFormat::R16G16B16A16_FLOAT);
    const RenderGraph::RGTexture effectiveRestirDirect =
        hasRestirDirect ? inputs.RestirDirect
                        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                              frame, "CLODVisShade.FallbackRestirDirect", TextureFormat::R16G16B16A16_FLOAT);
    const RenderGraph::RGTexture effectiveRestirSpecular =
        hasRestirSpecular ? inputs.RestirSpecular
                          : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                                frame, "CLODVisShade.FallbackRestirSpecular", TextureFormat::R16G16B16A16_FLOAT);

    auto makeFallbackSsbo = [&](const char* name, uint64_t size)
    {
        BufferDesc bd{};
        bd.size = size;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = name;
        const auto buf = frame.CreateBuffer(name, bd);
        frame.AddBufferZeroInit(buf, name);
        return buf;
    };
    auto makeFallbackUbo = [&](const char* name, uint64_t size)
    {
        BufferDesc bd{};
        bd.size = size;
        bd.usage = static_cast<uint32_t>(BufferUsage::Uniform | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::DeviceLocal;
        bd.debugName = name;
        const auto buf = frame.CreateBuffer(name, bd);
        frame.AddBufferZeroInit(buf, name);
        return buf;
    };

    const bool hasComp = inputs.CompressedDescBuffer.IsValid() && inputs.CompressedWordsBuffer.IsValid();
    const RenderGraph::RGBuffer lightIdxBuf = hasClusteredLights ? inputs.LightIndexBuffer : makeFallbackSsbo("CLODVis.FbLightIdx", 64u);
    const uint64_t lightIdxBytes = hasClusteredLights ? inputs.LightIndexBytes : 64u;
    const RenderGraph::RGBuffer clusterBuf = hasClusteredLights ? inputs.ClusterBuffer : makeFallbackSsbo("CLODVis.FbClusters", 64u);
    const uint64_t clusterBytes = hasClusteredLights ? inputs.ClusterBytes : 64u;
    const RenderGraph::RGBuffer clusterParamsBuf = hasClusteredLights ? inputs.ClusterParamsBuffer : makeFallbackUbo("CLODVis.FbClusterParams", 16u);
    const uint64_t clusterParamsBytes = hasClusteredLights ? inputs.ClusterParamsBytes : 16u;
    const RenderGraph::RGBuffer lightBuf = hasClusteredLights ? inputs.LightBuffer : makeFallbackSsbo("CLODVis.FbLights", 256u);
    const uint64_t lightBytes = hasClusteredLights ? inputs.LightBytes : 256u;
    const RenderGraph::RGBuffer viewParamsBuf = hasClusteredLights ? inputs.ViewParamsBuffer : makeFallbackUbo("CLODVis.FbViewParams", sizeof(ViewParamsUBO));
    const uint64_t viewParamsBytes = hasClusteredLights ? inputs.ViewParamsBytes : sizeof(ViewParamsUBO);
    const RenderGraph::RGBuffer compDescBuf = hasComp ? inputs.CompressedDescBuffer : makeFallbackSsbo("CLODVis.FbCompDesc", 64u);
    const uint64_t compDescBytes = hasComp ? inputs.CompressedDescBytes : 64u;
    const RenderGraph::RGBuffer compWordsBuf = hasComp ? inputs.CompressedWordsBuffer : makeFallbackSsbo("CLODVis.FbCompWords", 16u);
    const uint64_t compWordsBytes = hasComp ? inputs.CompressedWordsBytes : 16u;
    const bool spotShadowUsesRg = hasSpotShadow && inputs.SpotShadowDataBuffer.IsValid();
    const RenderGraph::RGBuffer spotShadowDataBuf = spotShadowUsesRg
        ? inputs.SpotShadowDataBuffer
        : makeFallbackUbo("CLODVis.FbSpotShadowData", 96u);
    const BufferHandle spotShadowDataRaw = (hasSpotShadow && !spotShadowUsesRg) ? inputs.SpotShadowDataRaw : BufferHandle{};
    const uint64_t spotShadowDataOffset = (hasSpotShadow && !spotShadowUsesRg) ? inputs.SpotShadowDataOffset : 0u;
    const uint64_t spotShadowDataBytes = hasSpotShadow ? inputs.SpotShadowDataBytes : 96u;
    const bool pointShadowUsesRg = hasPointShadow && inputs.PointShadowDataBuffer.IsValid();
    const RenderGraph::RGBuffer pointShadowDataBuf = pointShadowUsesRg
        ? inputs.PointShadowDataBuffer
        : makeFallbackSsbo("CLODVis.FbPointShadowData", 416u);
    const BufferHandle pointShadowDataRaw = (hasPointShadow && !pointShadowUsesRg) ? inputs.PointShadowDataRaw : BufferHandle{};
    const uint64_t pointShadowDataOffset = (hasPointShadow && !pointShadowUsesRg) ? inputs.PointShadowDataOffset : 0u;
    const uint64_t pointShadowDataBytes = hasPointShadow ? inputs.PointShadowDataBytes : 416u;

    const RenderGraph::RGBuffer viewBuffer = inputs.ViewBuffer;
    const uint64_t viewBufferBytes = inputs.ViewBufferBytes;
    const RenderGraph::RGBuffer instancesBuffer = inputs.InstancesBuffer;
    const uint64_t instancesBytes = inputs.InstancesBytes;
    const RenderGraph::RGBuffer clustersBuffer = inputs.ClustersBuffer;
    const uint64_t clustersBytes = inputs.ClustersBytes;
    const RenderGraph::RGBuffer verticesBuffer = inputs.VerticesBuffer;
    const uint64_t verticesBytes = inputs.VerticesBytes;
    const RenderGraph::RGBuffer indicesBuffer = inputs.IndicesBuffer;
    const uint64_t indicesBytes = inputs.IndicesBytes;
    const RenderGraph::RGBuffer visibleBuffer = inputs.VisibleBuffer;
    const uint64_t visibleBytes = inputs.VisibleBytes;
    const RenderGraph::RGBuffer visBuffer = inputs.VisBuffer;
    const uint64_t visBufferBytes = inputs.VisBufferBytes;
    const RenderGraph::RGBuffer materialsBuffer = inputs.MaterialsBuffer;
    const uint64_t materialsBytes = inputs.MaterialsBytes;

    frame.AddPass(
        "ClusterLOD.VisClearArgs", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        { builder.Write(indirectArgsRg, RenderGraph::RGBufferWrite::CopyDst); },
        [indirectArgsRg](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd)
                ctx.Cmd->FillBuffer(ctx.GetBuffer(indirectArgsRg), 0u, kIndirectArgsBytes, 0u);
        });

    frame.AddComputePass(
        "ClusterLOD.VisClassify", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Classify].Pipeline);
            builder.Read(visibleBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(visBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Write(tileListRg, RenderGraph::RGBufferWrite::Storage);
            builder.Write(indirectArgsRg, RenderGraph::RGBufferWrite::Storage);
            builder.Write(shadedOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(depthOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(normRoughOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, visibleBuffer, visibleBytes, visBuffer, visBufferBytes, tileListRg, tileBytes, indirectArgsRg, shadedOut,
         depthOut, normRoughOut, width, height, maxTiles, tilesX, tilesY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Classify];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "CLOD.VisClassify.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddStorageBuffer("uVisible", ctx.GetBuffer(visibleBuffer), 0u, visibleBytes);
            wd.AddStorageBuffer("uVis", ctx.GetBuffer(visBuffer), 0u, visBufferBytes);
            wd.AddStorageBuffer("uTiles", ctx.GetBuffer(tileListRg), 0u, tileBytes);
            wd.AddStorageBuffer("uIndirectArgs", ctx.GetBuffer(indirectArgsRg), 0u, kIndirectArgsBytes);
            wd.Flush();

            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oShadedColor",
                                                            ctx.GetTexture(shadedOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oDepth", ctx.GetTexture(depthOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oNormalRoughness",
                                                            ctx.GetTexture(normRoughOut));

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
                    pc.Add("maxTiles", maxTiles);
                    pc.Add("_pad0", 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(tilesX, tilesY, 1u);
        });

    frame.AddComputePass(
        "ClusterLOD.VisShade", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[shadeProg].Pipeline);
            builder.Read(viewBuffer, RenderGraph::RGBufferRead::Uniform);
            builder.Read(instancesBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(clustersBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(verticesBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(indicesBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(visibleBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(visBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(materialsBuffer, RenderGraph::RGBufferRead::Storage);
            builder.Read(tileListRg, RenderGraph::RGBufferRead::Storage);
            builder.Read(indirectArgsRg, RenderGraph::RGBufferRead::Indirect);
            builder.Read(lightIdxBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(clusterBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(clusterParamsBuf, RenderGraph::RGBufferRead::Uniform);
            builder.Read(lightBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(viewParamsBuf, RenderGraph::RGBufferRead::Uniform);
            builder.Read(compDescBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(compWordsBuf, RenderGraph::RGBufferRead::Storage);
            if (spotShadowUsesRg || !hasSpotShadow)
                builder.Read(spotShadowDataBuf, RenderGraph::RGBufferRead::Uniform);
            if (pointShadowUsesRg || !hasPointShadow)
                builder.Read(pointShadowDataBuf, RenderGraph::RGBufferRead::Storage);
            builder.Read(effectiveVsmMask, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveIbl, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveIblPrefilter, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveBrdfLut, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveDdgi, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveSpotShadowMap, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePointShadowMap, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveWrcGi, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveRestirDirect, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveRestirSpecular, RenderGraph::RGTextureRead::Sampled);
            builder.Write(shadedOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(depthOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(normRoughOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, shadeProg, useBindless, bindlessSet, viewBuffer, viewBufferBytes, paramsBuf, paramsOffset,
         instancesBuffer, instancesBytes, clustersBuffer, clustersBytes, verticesBuffer, verticesBytes,
         indicesBuffer, indicesBytes, visibleBuffer, visibleBytes, visBuffer, visBufferBytes, materialsBuffer,
         materialsBytes, tileListRg, tileBytes, indirectArgsRg, lightIdxBuf, lightIdxBytes, clusterBuf, clusterBytes,
         clusterParamsBuf, clusterParamsBytes, lightBuf, lightBytes, viewParamsBuf, viewParamsBytes,
         compDescBuf, compDescBytes, compWordsBuf, compWordsBytes, spotShadowUsesRg, spotShadowDataBuf,
         spotShadowDataRaw, spotShadowDataOffset, spotShadowDataBytes, pointShadowUsesRg, pointShadowDataBuf,
         pointShadowDataRaw, pointShadowDataOffset, pointShadowDataBytes, effectiveVsmMask, effectiveIbl,
         effectiveIblPrefilter, effectiveBrdfLut, effectiveDdgi, effectiveSpotShadowMap, effectivePointShadowMap,
         effectiveWrcGi, effectiveRestirDirect, effectiveRestirSpecular,
         shadedOut, depthOut, normRoughOut](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[shadeProg];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "CLOD.VisShade.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("uView", ctx.GetBuffer(viewBuffer), 0u, viewBufferBytes);
            wd.AddUniformBuffer("uShadeParams", paramsBuf, paramsOffset, sizeof(ClusterLODVisShadeParamsGPU));
            wd.AddStorageBuffer("uInstances", ctx.GetBuffer(instancesBuffer), 0u, instancesBytes);
            wd.AddStorageBuffer("uClusters", ctx.GetBuffer(clustersBuffer), 0u, clustersBytes);
            wd.AddStorageBuffer("uVertices", ctx.GetBuffer(verticesBuffer), 0u, verticesBytes);
            wd.AddStorageBuffer("uIndices", ctx.GetBuffer(indicesBuffer), 0u, indicesBytes);
            wd.AddStorageBuffer("uVisible", ctx.GetBuffer(visibleBuffer), 0u, visibleBytes);
            wd.AddStorageBuffer("uVis", ctx.GetBuffer(visBuffer), 0u, visBufferBytes);
            wd.AddStorageBuffer("uMaterials", ctx.GetBuffer(materialsBuffer), 0u, materialsBytes);
            wd.AddStorageBuffer("uTiles", ctx.GetBuffer(tileListRg), 0u, tileBytes);
            wd.AddCombinedImageSampler("uVirtualShadowMask", ctx.GetTexture(effectiveVsmMask), m_PointSampler);
            wd.AddStorageBuffer("LightIndexBuffer", ctx.GetBuffer(lightIdxBuf), 0u, lightIdxBytes);
            wd.AddStorageBuffer("ClusterBuffer", ctx.GetBuffer(clusterBuf), 0u, clusterBytes);
            wd.AddUniformBuffer("ClusterParams", ctx.GetBuffer(clusterParamsBuf), 0u, clusterParamsBytes);
            wd.AddStorageBuffer("LightBuffer", ctx.GetBuffer(lightBuf), 0u, lightBytes);
            wd.AddUniformBuffer("ViewParams", ctx.GetBuffer(viewParamsBuf), 0u, viewParamsBytes);
            wd.AddCombinedImageSampler("uIblIrradiance", ctx.GetTexture(effectiveIbl), m_LinearSampler);
            wd.AddCombinedImageSampler("uIblPrefilter", ctx.GetTexture(effectiveIblPrefilter), m_LinearSampler);
            wd.AddCombinedImageSampler("uIblBrdfLut", ctx.GetTexture(effectiveBrdfLut), m_LinearSampler);
            wd.AddCombinedImageSampler("uDdgiIrradiance", ctx.GetTexture(effectiveDdgi), m_LinearSampler);
            wd.AddStorageBuffer("CompressedDescBlock", ctx.GetBuffer(compDescBuf), 0u, compDescBytes);
            wd.AddStorageBuffer("CompressedWordsBlock", ctx.GetBuffer(compWordsBuf), 0u, compWordsBytes);
            wd.AddUniformBuffer("SpotShadowDataBlock",
                                spotShadowDataRaw.IsValid() ? spotShadowDataRaw : ctx.GetBuffer(spotShadowDataBuf),
                                spotShadowDataOffset, spotShadowDataBytes);
            wd.AddCombinedImageSampler("uSpotShadowMap", ctx.GetTexture(effectiveSpotShadowMap), m_PointSampler);
            wd.AddStorageBuffer("PointShadowDataBlock",
                                pointShadowDataRaw.IsValid() ? pointShadowDataRaw : ctx.GetBuffer(pointShadowDataBuf),
                                pointShadowDataOffset, pointShadowDataBytes);
            wd.AddCombinedImageSampler("uPointShadowMap", ctx.GetTexture(effectivePointShadowMap), m_PointSampler);
            wd.AddCombinedImageSampler("uWrcIrradiance", ctx.GetTexture(effectiveWrcGi), m_LinearSampler);
            wd.AddCombinedImageSampler("uRestirDirect", ctx.GetTexture(effectiveRestirDirect), m_LinearSampler);
            wd.AddCombinedImageSampler("uRestirSpecular", ctx.GetTexture(effectiveRestirSpecular), m_LinearSampler);
            wd.Flush();

            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oShadedColor",
                                                            ctx.GetTexture(shadedOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oDepth", ctx.GetTexture(depthOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oNormalRoughness",
                                                            ctx.GetTexture(normRoughOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            if (useBindless && bindlessSet.IsValid())
                cl->BindDescriptorSet(1u, bindlessSet, pipe);
            cl->DispatchIndirect(ctx.GetBuffer(indirectArgsRg), 0u);
        });

    return {shadedOut, depthOut, normRoughOut, indirectArgsRg};
}

} // namespace GameEngine::Engine::Renderer
