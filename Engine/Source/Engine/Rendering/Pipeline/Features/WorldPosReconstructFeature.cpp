#include "Engine/Rendering/Pipeline/Features/WorldPosReconstructFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
struct WorldPosReconstructParamsGPU
{
    Mathematics::Matrix4x4 InvViewProj;
    Mathematics::Matrix4x4 InvView;
    Mathematics::Vector4 CameraPosRel;
    uint32_t ExtentAndFlags[4]{};
};
static_assert(sizeof(WorldPosReconstructParamsGPU) == 160,
              "WorldPosReconstructParamsGPU must match world_pos_reconstruct.comp std140 UBO");
} // namespace

WorldPosReconstructFeature::WorldPosReconstructFeature() = default;
WorldPosReconstructFeature::~WorldPosReconstructFeature() = default;

void WorldPosReconstructFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void WorldPosReconstructFeature::ResetCachedResources()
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

bool WorldPosReconstructFeature::EnsureResources(IDevice& device)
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
        "Shaders/world_pos_reconstruct.shaderpkg",
        "Shaders/nextgen_lighting_composite.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "NextGen_WorldPosReconstruct",
        "NextGen_LightingComposite",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("WorldPosReconstructFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("WorldPosReconstructFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("WorldPosReconstruct.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void WorldPosReconstructFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device.RequestComputePipeline(prog.Pipeline);
    }
}

WorldPosReconstructOutputs WorldPosReconstructFeature::DeclareReconstructPasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const WorldPosReconstructInputs& inputs,
    RenderGraph::RGTexture explicitWorldPosOut,
    RenderGraph::RGTexture explicitNormalOut,
    RenderGraph::RGTexture explicitAlbedoOut)
{
    if (inputs.Width == 0u || inputs.Height == 0u || !inputs.Depth.IsValid())
        return {};
    if (!EnsureResources(device))
        return {};

    auto makeOutDesc = [&](const char* debugName)
    {
        TextureDesc td{};
        td.width = inputs.Width;
        td.height = inputs.Height;
        td.mipLevels = 1u;
        td.arrayLayers = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource |
                                           TextureUsage::TransferSrc);
        td.debugName = debugName;
        return td;
    };

    const bool writeWorldPos = inputs.WriteWorldPosDepth || explicitWorldPosOut.IsValid();
    auto makeUnusedWorldPosDesc = [&]()
    {
        TextureDesc td = makeOutDesc("WorldPosReconstruct.UnusedWorldPos");
        td.width = 1u;
        td.height = 1u;
        return td;
    };
    const RenderGraph::RGTexture worldPosOut = explicitWorldPosOut.IsValid()
        ? explicitWorldPosOut
        : (writeWorldPos
               ? frame.CreateTexture("View.WorldPosDepth", makeOutDesc("View.WorldPosDepth"))
               : frame.CreateTexture("WorldPosReconstruct.UnusedWorldPos", makeUnusedWorldPosDesc()));
    const RenderGraph::RGTexture normalOut = explicitNormalOut.IsValid()
        ? explicitNormalOut
        : frame.CreateTexture("View.WorldNormalRoughness", makeOutDesc("View.WorldNormalRoughness"));
    const RenderGraph::RGTexture albedoOut = explicitAlbedoOut.IsValid()
        ? explicitAlbedoOut
        : frame.CreateTexture("View.AlbedoMetallic", makeOutDesc("View.AlbedoMetallic"));
    if (!worldPosOut.IsValid() || !normalOut.IsValid() || !albedoOut.IsValid())
        return {};

    RenderGraph::RGTexture fallbackZero{};
    auto getFallback = [&]()
    {
        if (!fallbackZero.IsValid())
        {
            fallbackZero = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "WorldPosReconstruct.Fallback", TextureFormat::R16G16B16A16_FLOAT);
        }
        return fallbackZero;
    };

    const RenderGraph::RGTexture depth = inputs.Depth;
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor.IsValid() ? inputs.SceneColor : getFallback();
    const bool hasViewNR = inputs.ViewNormalRoughness.IsValid();
    const bool hasSpecW = inputs.SpecularWeight.IsValid();
    const RenderGraph::RGTexture viewNR = hasViewNR ? inputs.ViewNormalRoughness : getFallback();
    const RenderGraph::RGTexture specW = hasSpecW ? inputs.SpecularWeight : getFallback();

    auto upload = frame.AllocUpload<WorldPosReconstructParamsGPU>();
    if (!upload.Valid())
        return {};
    upload.Ptr->InvViewProj = inputs.InvViewProj;
    upload.Ptr->InvView = inputs.InvView;
    upload.Ptr->CameraPosRel = Mathematics::Vector4(inputs.CameraPosRel, 1.0f);
    upload.Ptr->ExtentAndFlags[0] = inputs.Width;
    upload.Ptr->ExtentAndFlags[1] = inputs.Height;
    upload.Ptr->ExtentAndFlags[2] = (hasViewNR ? 1u : 0u) | (writeWorldPos ? 0u : 2u);
    upload.Ptr->ExtentAndFlags[3] = hasSpecW ? 1u : 0u;

    const BufferHandle paramsBuf = upload.Buffer;
    const uint64_t paramsOffset = upload.Offset;
    const uint32_t groupsX = (inputs.Width + 7u) / 8u;
    const uint32_t groupsY = (inputs.Height + 7u) / 8u;

    frame.AddComputePass(
        "NextGen.WorldPosReconstruct", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Reconstruct].Pipeline);
            builder.Read(depth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(viewNR, RenderGraph::RGTextureRead::Sampled);
            builder.Read(specW, RenderGraph::RGTextureRead::Sampled);
            builder.Write(worldPosOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(normalOut, RenderGraph::RGTextureWrite::Storage);
            builder.Write(albedoOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, depth, sceneColor, viewNR, specW, worldPosOut, normalOut, albedoOut, paramsBuf, paramsOffset, groupsX,
         groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Reconstruct];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.WorldPosReconstruct.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depth), m_PointSampler);
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uViewNormalRoughness", ctx.GetTexture(viewNR), m_PointSampler);
            wd.AddCombinedImageSampler("uSpecularWeight", ctx.GetTexture(specW), m_PointSampler);
            wd.AddUniformBuffer("WorldPosReconstructParams", paramsBuf, paramsOffset, sizeof(WorldPosReconstructParamsGPU));
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oWorldPosDepth",
                                                            ctx.GetTexture(worldPosOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oWorldNormalRoughness",
                                                            ctx.GetTexture(normalOut));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oAlbedoMetallic",
                                                            ctx.GetTexture(albedoOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return {writeWorldPos ? worldPosOut : RenderGraph::RGTexture{}, normalOut, albedoOut};
}

RenderGraph::RGTexture WorldPosReconstructFeature::DeclareCompositePass(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    RenderGraph::RGTexture baseColor,
    RenderGraph::RGTexture addedRadiance,
    RenderGraph::RGTexture worldPosDepth,
    uint32_t width,
    uint32_t height,
    float baseWeight,
    float addWeight,
    RenderGraph::RGTexture explicitOutput,
    bool isDepthMask)
{
    if (width == 0u || height == 0u || !baseColor.IsValid() || !addedRadiance.IsValid() || !worldPosDepth.IsValid())
        return baseColor;
    if (!EnsureResources(device))
        return baseColor;

    TextureDesc outDesc{};
    outDesc.width = width;
    outDesc.height = height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "NextGen.LightingComposite";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("NextGen.LightingComposite", outDesc);
    if (!outTex.IsValid())
        return baseColor;

    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;
    frame.AddComputePass(
        "NextGen.LightingComposite", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Composite].Pipeline);
            builder.Read(baseColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(addedRadiance, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, baseColor, addedRadiance, worldPosDepth, outTex, width, height, baseWeight, addWeight, isDepthMask,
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
            dsDesc.debugName = "NextGen.LightingComposite.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uBaseColor", ctx.GetTexture(baseColor), m_PointSampler);
            wd.AddCombinedImageSampler("uAddedRadiance", ctx.GetTexture(addedRadiance), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oOutColor", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (prog.Meta && !prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("screenSize", glm::uvec2(width, height));
                    pc.Add("baseWeight", baseWeight);
                    pc.Add("addWeight", addWeight);
                    pc.Add("isDepthMask", isDepthMask ? 1u : 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    return outTex;
}

} // namespace GameEngine::Engine::Renderer
