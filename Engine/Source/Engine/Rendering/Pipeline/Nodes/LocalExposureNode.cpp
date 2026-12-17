#include "Engine/Rendering/Pipeline/Nodes/LocalExposureNode.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
constexpr uint32_t kGridX = 32u;
constexpr uint32_t kGridY = 18u;
constexpr uint32_t kGridZ = 16u;
constexpr float kMinLogL = -8.0f;
constexpr float kMaxLogL = 8.0f;
} // namespace

bool LocalExposureNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("exposureBuffer") && j["exposureBuffer"].is_string())
            m_ExposureKey = j["exposureBuffer"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }

    return true;
}

void LocalExposureNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* device = instance.GetRenderServices().GetDevice())
        LoadShaders(device);
}

void LocalExposureNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device)
        return;
    const PostProcessSettings settings =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsLocalExposureActive())
        return;
    LoadShaders(device);
    if (!m_ShadersReady)
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device->RequestComputePipeline(prog.Pipeline);
    }
}

void LocalExposureNode::LoadShaders(IDevice* device)
{
    if (m_LoadAttempted || !device)
        return;
    m_LoadAttempted = true;

    constexpr std::array<const char*, ProgramCount> paths = {
        "Shaders/local_exposure_grid.shaderpkg",
        "Shaders/local_exposure_blur.shaderpkg",
        "Shaders/local_exposure_apply.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> debugNames = {
        "LocalExposure_Grid",
        "LocalExposure_Blur",
        "LocalExposure_Apply",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device->PreferredShaderSource(), pkg, &error))
        {
            LOG_WARNING("LocalExposureNode: failed to load {}: {}", paths[i], error);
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
        desc.DebugName = debugNames[i];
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
        if (!MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *prog.Meta, desc, MaterialBuilder::MergeMode::Auto,
                                                          {true, 128}, patchLayout, &error))
        {
            LOG_WARNING("LocalExposureNode: layout build failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device->InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("LocalExposure.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
}

void LocalExposureNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings settings =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    if (!settings.IsLocalExposureActive() || !m_ShadersReady || !output.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    const uint32_t width = srcDesc.Width;
    const uint32_t height = srcDesc.Height;
    if (width == 0u || height == 0u)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const PipelineBufferBindingRG customExposure =
        (!m_ExposureKey.empty() && m_ExposureKey != "ExposureHistory") ? d.ResolveBuffer(m_ExposureKey)
                                                                         : PipelineBufferBindingRG{};
    const PipelineBufferBindingRG exposure =
        customExposure.IsValid() ? customExposure : ResolveViewExposureHistory(d);
    if (!exposure.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    TextureDesc gridDesc{};
    gridDesc.width = kGridX * kGridZ;
    gridDesc.height = kGridY;
    gridDesc.mipLevels = 1u;
    gridDesc.arrayLayers = 1u;
    gridDesc.sampleCount = 1u;
    gridDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    gridDesc.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
    gridDesc.debugName = "LocalExposure.Grid";

    const RenderGraph::RGTexture gridA = d.Frame.CreateTexture("LocalExposure.GridA", gridDesc);
    const RenderGraph::RGTexture gridB = d.Frame.CreateTexture("LocalExposure.GridB", gridDesc);

    const float manualExposure = settings.Exposure;
    const uint32_t useAutoExposure = settings.IsAutoExposureActive() ? 1u : 0u;
    const float highlightContrast = Math::Clamp01(settings.LocalExposureHighlightContrast);
    const float shadowContrast = Math::Clamp01(settings.LocalExposureShadowContrast);
    const float detailStrength = std::clamp(settings.LocalExposureDetailStrength, 0.0f, 2.0f);
    const float zBlurStrength = Math::Clamp01(settings.LocalExposureBlurredLuminanceBlend);
    const float middleGrey = std::max(0.01f, settings.LocalExposureMiddleGrey);

    // 1. Build spatial-luminance bilateral grid
    d.Frame.AddComputePass(
        d.PassName("LocalExposure.BuildGrid").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Grid].Pipeline);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(gridA, RenderGraph::RGTextureWrite::Storage);
        },
        [this, source, gridA, exposure, width, height, manualExposure, useAutoExposure](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Grid];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "LocalExposure.BuildGrid.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(source), m_PointSampler);
            wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            wd.Flush();
            Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uGridOut", ctx.GetTexture(gridA));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (!prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                pc.Add("width", width);
                pc.Add("height", height);
                pc.Add("gridX", kGridX);
                pc.Add("gridY", kGridY);
                pc.Add("gridZ", kGridZ);
                pc.Add("minLogL", kMinLogL);
                pc.Add("maxLogL", kMaxLogL);
                pc.Add("manualExposure", manualExposure);
                pc.Add("useAutoExposure", useAutoExposure);
                pc.Flush(cl);
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(kGridX, kGridY, 1u);
        });

    // 2 & 3. Separable spatial + luminance-axis bilateral grid blur (X then Y)
    auto declareBlurPass = [&](const char* passLabel, uint32_t axis, RenderGraph::RGTexture inGrid,
                               RenderGraph::RGTexture outGrid)
    {
        d.Frame.AddComputePass(
            d.PassName(passLabel).c_str(), PassPhase::kPostProcess,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(m_Programs[Blur].Pipeline);
                p.Read(inGrid, RenderGraph::RGTextureRead::Sampled);
                p.Write(outGrid, RenderGraph::RGTextureWrite::Storage);
            },
            [this, inGrid, outGrid, axis, zBlurStrength](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Blur];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "LocalExposure.Blur.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uGridIn", ctx.GetTexture(inGrid), m_PointSampler);
                wd.Flush();
                Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uGridOut", ctx.GetTexture(outGrid));

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                if (!prog.Meta->PushConstants.empty())
                {
                    NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                    pc.Add("gridX", kGridX);
                    pc.Add("gridY", kGridY);
                    pc.Add("gridZ", kGridZ);
                    pc.Add("axis", axis);
                    pc.Add("zBlurStrength", zBlurStrength);
                    pc.Flush(cl);
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(kGridX, kGridY, 1u);
            });
    };

    declareBlurPass("LocalExposure.BlurX", 0u, gridA, gridB);
    declareBlurPass("LocalExposure.BlurY", 1u, gridB, gridA);

    // 4. Trilinear bilateral grid lookup, base/detail log-luminance decomposition, and apply
    d.MarkPreExposed(output);
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    d.Frame.AddComputePass(
        d.PassName("LocalExposure.Apply").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Programs[Apply].Pipeline);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(gridA, RenderGraph::RGTextureRead::Sampled);
            p.Read(exposure.Graph, RenderGraph::RGBufferRead::Storage);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, source, gridA, exposure, output, width, height, highlightContrast, shadowContrast, detailStrength,
         middleGrey, manualExposure, useAutoExposure, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Apply];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "LocalExposure.Apply.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(source), m_PointSampler);
            wd.AddCombinedImageSampler("uBilateralGrid", ctx.GetTexture(gridA), m_PointSampler);
            wd.AddStorageBuffer("uExposure", exposure.Buffer, exposure.Offset, exposure.Size);
            wd.Flush();
            Detail::BindStorageImageByName(dev, ds, *prog.Meta, "uOutColor", ctx.GetTexture(output));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (!prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                pc.Add("width", width);
                pc.Add("height", height);
                pc.Add("gridX", kGridX);
                pc.Add("gridY", kGridY);
                pc.Add("gridZ", kGridZ);
                pc.Add("minLogL", kMinLogL);
                pc.Add("maxLogL", kMaxLogL);
                pc.Add("highlightContrast", highlightContrast);
                pc.Add("shadowContrast", shadowContrast);
                pc.Add("detailStrength", detailStrength);
                pc.Add("middleGrey", middleGrey);
                pc.Add("manualExposure", manualExposure);
                pc.Add("useAutoExposure", useAutoExposure);
                pc.Flush(cl);
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    d.PublishTexture(m_OutputKey, output);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
