#include "Engine/Rendering/Pipeline/Nodes/RadianceCascadesNode.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

constexpr std::array<const char*, kRadianceCascadesMaxLevels> kTracePassNames = {
    "RadianceCascades.Trace.C0", "RadianceCascades.Trace.C1", "RadianceCascades.Trace.C2",
    "RadianceCascades.Trace.C3", "RadianceCascades.Trace.C4", "RadianceCascades.Trace.C5",
    "RadianceCascades.Trace.C6", "RadianceCascades.Trace.C7",
};

constexpr std::array<const char*, kRadianceCascadesMaxLevels> kMergePassNames = {
    "RadianceCascades.Merge.C0", "RadianceCascades.Merge.C1", "RadianceCascades.Merge.C2",
    "RadianceCascades.Merge.C3", "RadianceCascades.Merge.C4", "RadianceCascades.Merge.C5",
    "RadianceCascades.Merge.C6", "RadianceCascades.Merge.C7",
};

constexpr std::array<const char*, kRadianceCascadesMaxLevels> kTraceTexNames = {
    "RadianceCascades.Atlas.Trace.C0", "RadianceCascades.Atlas.Trace.C1", "RadianceCascades.Atlas.Trace.C2",
    "RadianceCascades.Atlas.Trace.C3", "RadianceCascades.Atlas.Trace.C4", "RadianceCascades.Atlas.Trace.C5",
    "RadianceCascades.Atlas.Trace.C6", "RadianceCascades.Atlas.Trace.C7",
};

constexpr std::array<const char*, kRadianceCascadesMaxLevels> kMergeTexNames = {
    "RadianceCascades.Atlas.Merge.C0", "RadianceCascades.Atlas.Merge.C1", "RadianceCascades.Atlas.Merge.C2",
    "RadianceCascades.Atlas.Merge.C3", "RadianceCascades.Atlas.Merge.C4", "RadianceCascades.Atlas.Merge.C5",
    "RadianceCascades.Atlas.Merge.C6", "RadianceCascades.Atlas.Merge.C7",
};

void WritePushConstants(CommandList* cl, const ShaderMeta* meta, const RadianceCascadesPushConstantsGPU& pcValues)
{
    if (!cl || !meta || meta->PushConstants.empty())
        return;
    NamedPushConstantWriter pc(*meta, meta->PushConstants[0].Name);
    if (!pc.IsValid())
        return;
    pc.Add("cascadeIndex", pcValues.CascadeIndex);
    pc.Add("cascadeCount", pcValues.CascadeCount);
    pc.Add("probeGridX", pcValues.ProbeGridX);
    pc.Add("probeGridY", pcValues.ProbeGridY);
    pc.Add("raysPerProbe", pcValues.RaysPerProbe);
    pc.Add("upperProbeGridX", pcValues.UpperProbeGridX);
    pc.Add("upperProbeGridY", pcValues.UpperProbeGridY);
    pc.Add("upperRaysPerProbe", pcValues.UpperRaysPerProbe);
    pc.Add("tStart", pcValues.TStart);
    pc.Add("tEnd", pcValues.TEnd);
    pc.Add("probeSpacing", pcValues.ProbeSpacing);
    pc.Add("atlasWidth", pcValues.AtlasWidth);
    pc.Flush(cl);
}

} // namespace

bool RadianceCascadesNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_Config.Dimension = RadianceCascadeDimension::Dim2D;
    m_Config.CascadeCount = 4u;
    m_Config.BaseRayCount = 4u;
    m_Config.BaseProbeSpacing = 2.0f;
    m_Config.BaseIntervalLength = 4.0f;
    m_Config.IntervalBranching = 4.0f;
    m_Config.OverlapFraction = 0.05f;
    m_Config.DepthThickness = 0.35f;
    m_Config.RaySteps = 12u;
    m_Config.GiIntensity = 1.0f;

    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("worldPos") && j["worldPos"].is_string())
            m_WorldPosKey = j["worldPos"].get<std::string>();
        if (j.contains("worldNormal") && j["worldNormal"].is_string())
            m_WorldNormalKey = j["worldNormal"].get<std::string>();
        if (j.contains("sceneColor") && j["sceneColor"].is_string())
            m_SceneColorKey = j["sceneColor"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("enabled") && j["enabled"].is_boolean())
            m_Enabled = j["enabled"].get<bool>();
        if (j.contains("forceEnabled") && j["forceEnabled"].is_boolean() && j["forceEnabled"].get<bool>())
            m_Enabled = true;
        if (j.contains("cascadeCount") && j["cascadeCount"].is_number_unsigned())
            m_Config.CascadeCount = std::clamp(j["cascadeCount"].get<uint32_t>(), 1u, kRadianceCascadesMaxLevels);
        if (j.contains("baseProbeSpacing") && j["baseProbeSpacing"].is_number())
            m_Config.BaseProbeSpacing = std::max(1.0f, j["baseProbeSpacing"].get<float>());
        if (j.contains("baseIntervalLength") && j["baseIntervalLength"].is_number())
            m_Config.BaseIntervalLength = std::max(0.5f, j["baseIntervalLength"].get<float>());
        if (j.contains("intervalBranching") && j["intervalBranching"].is_number())
            m_Config.IntervalBranching = std::clamp(j["intervalBranching"].get<float>(), 1.5f, 8.0f);
        if (j.contains("overlapFraction") && j["overlapFraction"].is_number())
            m_Config.OverlapFraction = std::clamp(j["overlapFraction"].get<float>(), 0.0f, 0.5f);
        if (j.contains("giIntensity") && j["giIntensity"].is_number())
            m_Config.GiIntensity = std::max(0.0f, j["giIntensity"].get<float>());
        if (j.contains("radianceClamp") && j["radianceClamp"].is_number())
            m_Config.RadianceClamp = std::max(0.1f, j["radianceClamp"].get<float>());
        if (j.contains("depthThickness") && j["depthThickness"].is_number())
            m_Config.DepthThickness = std::max(0.05f, j["depthThickness"].get<float>());
        if (j.contains("raySteps") && j["raySteps"].is_number_unsigned())
            m_Config.RaySteps = std::clamp(j["raySteps"].get<uint32_t>(), 2u, 64u);
    }
    catch (const std::exception& e)
    {
        if (outError != nullptr)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }

    return ValidateRadianceCascadesConfig(m_Config, outError);
}

void RadianceCascadesNode::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    for (ComputeProgram& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_PointSampler = {};
}

bool RadianceCascadesNode::EnsureShaders(IDevice* device)
{
    if (!device)
        return false;
    if (m_Device != device)
    {
        ResetCachedResources();
        m_Device = device;
    }
    if (m_ShadersReady)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    constexpr std::array<const char*, ProgramCount> kPaths = {
        "Shaders/radiance_cascades_trace.shaderpkg",
        "Shaders/radiance_cascades_merge.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> kDebugNames = {
        "RadianceCascades_Trace",
        "RadianceCascades_Merge",
    };

    bool ok = true;
    for (size_t i = 0u; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(kPaths[i], device->PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("RadianceCascadesNode: shader package unavailable ({}): {}", kPaths[i], error);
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
        desc.DebugName = kDebugNames[i];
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
                *device, *prog.Meta, desc, MaterialBuilder::MergeMode::Auto, {true, 128}, patchLayout, &error))
        {
            Logger::Log::Warning("RadianceCascadesNode: layout build failed for {}: {}", kPaths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device->InternComputePipeline(std::move(desc));
        if (!prog.Pipeline.IsValid())
            ok = false;
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("RadianceCascades.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void RadianceCascadesNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (!m_Enabled)
        return;
    (void)EnsureShaders(instance.GetRenderServices().GetDevice());
}

void RadianceCascadesNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    if (!m_Enabled || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    IDevice* device = ahead.Services.GetDevice();
    if (!EnsureShaders(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device->RequestComputePipeline(prog.Pipeline);
    }
}

void RadianceCascadesNode::DeclareForView(ViewDeclare& d)
{
    auto stitchPassthrough = [&]()
    {
        const RenderGraph::RGTexture passthrough =
            !m_SceneColorKey.empty() ? d.ResolveTexture(m_SceneColorKey) : RenderGraph::RGTexture{};
        if (passthrough.IsValid())
        {
            d.PublishTexture(m_OutputKey, passthrough);
            if (d.IsPreExposed(passthrough))
                d.MarkPreExposed(passthrough);
        }
    };

    if (!m_Enabled || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        stitchPassthrough();
        return;
    }

    IDevice* device = d.Services.GetDevice();
    if (!EnsureShaders(device))
    {
        stitchPassthrough();
        return;
    }

    RenderGraph::RGTexture depthTex = m_DepthKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_DepthKey);
    if (!depthTex.IsValid() && m_DepthKey == Names::View::DepthResolved)
        depthTex = d.ViewDepthResolved;
    const RenderGraph::RGTexture worldPosTex = d.ResolveTexture(m_WorldPosKey);
    const RenderGraph::RGTexture normalTex = d.ResolveTexture(m_WorldNormalKey);
    const RenderGraph::RGTexture sceneColorTex =
        m_SceneColorKey.empty() ? RenderGraph::RGTexture{} : d.ResolveTexture(m_SceneColorKey);

    const bool useDepth = depthTex.IsValid();
    const RenderGraph::RGTexture depthOrPos = useDepth ? depthTex : worldPosTex;
    if (!depthOrPos.IsValid() || !normalTex.IsValid() || !sceneColorTex.IsValid())
    {
        stitchPassthrough();
        return;
    }

    uint32_t atlasWidth = 0u;
    uint32_t atlasHeight = 0u;
    if (!ComputeCascadeAtlasDimensions2D(d.RenderWidth, d.RenderHeight, m_Config.CascadeCount,
                                         m_Config.BaseProbeSpacing, atlasWidth, atlasHeight))
    {
        stitchPassthrough();
        return;
    }

    // Build cascade schedule sized directly to the constant-size atlas packing.
    std::vector<RadianceCascadeInterval> schedule = BuildCascadeSchedule(m_Config);
    const uint32_t cascadeCount = static_cast<uint32_t>(schedule.size());
    for (uint32_t c = 0u; c < cascadeCount; ++c)
    {
        const uint32_t raySide = 2u << c;
        schedule[c].RaySide2D = raySide;
        schedule[c].RayCount = raySide * raySide;
        schedule[c].GridWidth = std::max(1u, atlasWidth / raySide);
        schedule[c].GridHeight = std::max(1u, atlasHeight / raySide);
    }

    glm::mat4 viewProj{1.0f};
    glm::mat4 invViewProj{1.0f};
    Mathematics::Vector3 cameraPos{};
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        cameraPos = (cam->renderOriginSector[3] != 0)
                        ? CameraEyeRelativeToOrigin(*cam)
                        : Mathematics::Vector3(cam->cameraPos.x, cam->cameraPos.y, cam->cameraPos.z);
        viewProj = cam->viewProjRel.GetGLM();
        invViewProj = Mathematics::Inverse(cam->viewProjRel).GetGLM();
    }

    auto paramsUpload = d.Frame.AllocUpload<RadianceCascadesParamsGPU>();
    if (!paramsUpload.Valid())
    {
        stitchPassthrough();
        return;
    }
    *paramsUpload.Ptr = BuildRadianceCascadesGpuParams(
        m_Config, d.RenderWidth, d.RenderHeight, viewProj, invViewProj, cameraPos, useDepth,
        static_cast<uint32_t>(d.Frame.FrameIndex()));
    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;

    auto makeAtlasDesc = [&](const char* debugName)
    {
        TextureDesc td{};
        td.width = atlasWidth;
        td.height = atlasHeight;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                         TextureUsage::TransferSrc);
        td.debugName = debugName;
        return td;
    };

    const uint32_t atlasGroupsX = (atlasWidth + 7u) / 8u;
    const uint32_t atlasGroupsY = (atlasHeight + 7u) / 8u;

    // 1. Trace every cascade interval into its own constant-size atlas.
    std::array<RenderGraph::RGTexture, kRadianceCascadesMaxLevels> tracedAtlases{};
    for (uint32_t c = 0u; c < cascadeCount; ++c)
    {
        tracedAtlases[c] = d.Frame.CreateTexture(kTraceTexNames[c], makeAtlasDesc(kTraceTexNames[c]));
        const RenderGraph::RGTexture outAtlas = tracedAtlases[c];
        const RadianceCascadesPushConstantsGPU pcValues =
            BuildCascadePushConstants(schedule[c], nullptr, cascadeCount, atlasWidth);

        d.Frame.AddComputePass(
            kTracePassNames[c], PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Trace].Pipeline);
                builder.Read(depthOrPos, RenderGraph::RGTextureRead::Sampled);
                builder.Read(normalTex, RenderGraph::RGTextureRead::Sampled);
                builder.Read(sceneColorTex, RenderGraph::RGTextureRead::Sampled);
                builder.Write(outAtlas, RenderGraph::RGTextureWrite::Storage);
            },
            [this, depthOrPos, normalTex, sceneColorTex, outAtlas, paramsBuf, paramsOffset, pcValues, atlasGroupsX,
             atlasGroupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Trace];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "RadianceCascades.Trace.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uDepthOrWorldPosTex", ctx.GetTexture(depthOrPos), m_PointSampler);
                wd.AddCombinedImageSampler("uNormalTex", ctx.GetTexture(normalTex), m_PointSampler);
                wd.AddCombinedImageSampler("uSceneColorTex", ctx.GetTexture(sceneColorTex), m_PointSampler);
                wd.AddUniformBuffer("uParams", paramsBuf, paramsOffset, sizeof(RadianceCascadesParamsGPU));
                wd.Flush();
                Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oCascadeOut", ctx.GetTexture(outAtlas));

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                WritePushConstants(cl, prog.Meta.get(), pcValues);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(atlasGroupsX, atlasGroupsY, 1u);
            });
    }

    // 2. Hierarchical coarse-to-fine bilinear merge (c = N-2 down to 0).
    RenderGraph::RGTexture mergedUpper = tracedAtlases[cascadeCount - 1u];
    for (uint32_t rev = 1u; rev < cascadeCount; ++rev)
    {
        const uint32_t c = cascadeCount - 1u - rev;
        const RenderGraph::RGTexture currentAtlas = tracedAtlases[c];
        const RenderGraph::RGTexture upperAtlas = mergedUpper;
        const RenderGraph::RGTexture mergedOut =
            d.Frame.CreateTexture(kMergeTexNames[c], makeAtlasDesc(kMergeTexNames[c]));
        const RadianceCascadesPushConstantsGPU pcValues =
            BuildCascadePushConstants(schedule[c], &schedule[c + 1u], cascadeCount, atlasWidth);

        d.Frame.AddComputePass(
            kMergePassNames[c], PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Merge].Pipeline);
                builder.Read(currentAtlas, RenderGraph::RGTextureRead::Sampled);
                builder.Read(upperAtlas, RenderGraph::RGTextureRead::Sampled);
                builder.Write(mergedOut, RenderGraph::RGTextureWrite::Storage);
            },
            [this, currentAtlas, upperAtlas, mergedOut, paramsBuf, paramsOffset, pcValues, atlasGroupsX,
             atlasGroupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Merge];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "RadianceCascades.Merge.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uCurrentCascadeTex", ctx.GetTexture(currentAtlas), m_PointSampler);
                wd.AddCombinedImageSampler("uUpperCascadeTex", ctx.GetTexture(upperAtlas), m_PointSampler);
                wd.AddUniformBuffer("uParams", paramsBuf, paramsOffset, sizeof(RadianceCascadesParamsGPU));
                wd.Flush();
                Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oMergedCascadeOut", ctx.GetTexture(mergedOut));

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                WritePushConstants(cl, prog.Meta.get(), pcValues);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(atlasGroupsX, atlasGroupsY, 1u);
            });

        mergedUpper = mergedOut;
    }

    // 3. Resolve merged cascade 0 into full-resolution indirect irradiance (upperRaysPerProbe == 0).
    const RenderGraph::RGTexture explicitOut = d.ResolveTexture(m_OutputKey);
    TextureDesc outDesc{};
    outDesc.width = d.RenderWidth;
    outDesc.height = d.RenderHeight;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                          TextureUsage::TransferSrc);
    outDesc.debugName = "RadianceCascades.IndirectGI";
    const RenderGraph::RGTexture resolvedOut =
        explicitOut.IsValid() ? explicitOut : d.Frame.CreateTexture("RadianceCascades.IndirectGI", outDesc);
    const RadianceCascadesPushConstantsGPU resolvePc =
        BuildCascadePushConstants(schedule[0], nullptr, cascadeCount, atlasWidth);
    const uint32_t resolveGroupsX = (d.RenderWidth + 7u) / 8u;
    const uint32_t resolveGroupsY = (d.RenderHeight + 7u) / 8u;

    d.Frame.AddComputePass(
        "RadianceCascades.Resolve", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Merge].Pipeline);
            builder.Read(mergedUpper, RenderGraph::RGTextureRead::Sampled);
            builder.Write(resolvedOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, mergedUpper, resolvedOut, paramsBuf, paramsOffset, resolvePc, resolveGroupsX,
         resolveGroupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Merge];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "RadianceCascades.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uCurrentCascadeTex", ctx.GetTexture(mergedUpper), m_PointSampler);
            wd.AddCombinedImageSampler("uUpperCascadeTex", ctx.GetTexture(mergedUpper), m_PointSampler);
            wd.AddUniformBuffer("uParams", paramsBuf, paramsOffset, sizeof(RadianceCascadesParamsGPU));
            wd.Flush();
            Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oMergedCascadeOut", ctx.GetTexture(resolvedOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            WritePushConstants(cl, prog.Meta.get(), resolvePc);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(resolveGroupsX, resolveGroupsY, 1u);
        });

    if (d.IsPreExposed(sceneColorTex))
        d.MarkPreExposed(resolvedOut);
    d.PublishTexture(m_OutputKey, resolvedOut);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
