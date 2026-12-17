#include "Engine/Rendering/Pipeline/Features/VolumetricFroxelLightingFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{
struct alignas(16) FroxelParamsGPU
{
    Mathematics::Matrix4x4 InvViewProj{};
    Mathematics::Vector4 CameraPosAndNear{};
    Mathematics::Vector4 CameraForwardAndFar{};
    Mathematics::Vector4 DensityHeightAniso{};
    Mathematics::Vector4 SunDirAndIntensity{};
    Mathematics::Vector4 SunColorAndAerial{};
    Mathematics::Vector4 ScatterAlbedoAndTime{};
    glm::uvec4 GridAndLightCount{};
};
static_assert(sizeof(FroxelParamsGPU) == 176u, "FroxelParamsGPU must match std140");
} // namespace

VolumetricFroxelLightingFeature::VolumetricFroxelLightingFeature() = default;
VolumetricFroxelLightingFeature::~VolumetricFroxelLightingFeature() = default;

void VolumetricFroxelLightingFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void VolumetricFroxelLightingFeature::ResetCachedResources()
{
    m_LoadAttempted = false;
    m_ShadersReady = false;
    for (auto& prog : m_Programs)
    {
        prog.Pipeline = {};
        prog.Meta.reset();
        prog.Set0Layout = {};
    }
    m_LinearSampler = {};
    m_PointSampler = {};
}

bool VolumetricFroxelLightingFeature::EnsureResources(IDevice& device)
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
        "Shaders/froxel_inject_lights.shaderpkg",
        "Shaders/froxel_scatter.shaderpkg",
        "Shaders/froxel_apply.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "NextGen_FroxelInjectLights",
        "NextGen_FroxelScatter",
        "NextGen_FroxelApply",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("VolumetricFroxelLightingFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("VolumetricFroxelLightingFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device.CreateSampler(SamplerDesc::MaterialLinearClamp("Froxel.LinearClamp"));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("Froxel.PointClamp"));

    m_ShadersReady = ok && m_LinearSampler.IsValid() && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void VolumetricFroxelLightingFeature::RequestPipelinesAhead(IDevice& device)
{
    if (!EnsureResources(device))
        return;
    for (const ComputeProgram& prog : m_Programs)
    {
        if (prog.Pipeline.IsValid())
            device.RequestComputePipeline(prog.Pipeline);
    }
}

VolumetricFroxelOutputs VolumetricFroxelLightingFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const VolumetricFroxelInputs& inputs,
    RenderGraph::RGTexture explicitOutput)
{
    if (inputs.Width == 0u || inputs.Height == 0u || !inputs.SceneColor.IsValid() ||
        inputs.Settings.GridWidth == 0u || inputs.Settings.GridHeight == 0u || inputs.Settings.GridDepth == 0u)
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t gw = inputs.Settings.GridWidth;
    const uint32_t gh = inputs.Settings.GridHeight;
    const uint32_t gd = inputs.Settings.GridDepth;

    auto make3DDesc = [&](const char* name)
    {
        TextureDesc td{};
        td.width = gw;
        td.height = gh;
        td.depth = gd;
        td.arrayLayers = 1u;
        td.mipLevels = 1u;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
        td.usage = static_cast<uint32_t>(TextureUsage::UnorderedAccess | TextureUsage::ShaderResource);
        td.debugName = name;
        return td;
    };

    const RenderGraph::RGTexture injectTex = frame.CreateTexture("NextGen.FroxelInject", make3DDesc("NextGen.FroxelInject"));
    const RenderGraph::RGTexture integTex =
        frame.CreateTexture("NextGen.FroxelIntegrated", make3DDesc("NextGen.FroxelIntegrated"));

    TextureDesc outDesc{};
    outDesc.width = inputs.Width;
    outDesc.height = inputs.Height;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::UnorderedAccess |
                                          TextureUsage::ShaderResource | TextureUsage::TransferSrc);
    outDesc.debugName = "NextGen.FroxelOutput";
    const RenderGraph::RGTexture outTex = explicitOutput.IsValid()
        ? explicitOutput
        : frame.CreateTexture("NextGen.FroxelOutput", outDesc);
    if (!injectTex.IsValid() || !integTex.IsValid() || !outTex.IsValid())
        return {};

    const uint32_t lightCount = static_cast<uint32_t>(inputs.Lights.size());
    const uint64_t lightsBytes = std::max<uint64_t>(inputs.Lights.size_bytes(), sizeof(VolumetricFroxelLightGPU));
    const auto lightsUpload = frame.AllocUpload(lightsBytes, 16u);
    const auto paramsUpload = frame.AllocUpload<FroxelParamsGPU>();
    if (!lightsUpload.Valid() || !paramsUpload.Valid())
        return {};

    if (!inputs.Lights.empty())
        std::memcpy(lightsUpload.Ptr, inputs.Lights.data(), inputs.Lights.size_bytes());
    else
        std::memset(lightsUpload.Ptr, 0, sizeof(VolumetricFroxelLightGPU));

    *paramsUpload.Ptr = FroxelParamsGPU{
        inputs.InvViewProj,
        Mathematics::Vector4(inputs.CameraPos.x, inputs.CameraPos.y, inputs.CameraPos.z,
                             std::max(inputs.Settings.NearPlane, 0.05f)),
        Mathematics::Vector4(inputs.CameraForward.x, inputs.CameraForward.y, inputs.CameraForward.z,
                             std::max(inputs.Settings.FarPlane, inputs.Settings.NearPlane + 1.0f)),
        Mathematics::Vector4(inputs.Settings.BaseDensity, inputs.Settings.BaseHeight, inputs.Settings.HeightFalloff,
                             inputs.Settings.Anisotropy),
        Mathematics::Vector4(inputs.Settings.SunDirection.x, inputs.Settings.SunDirection.y,
                             inputs.Settings.SunDirection.z, inputs.Settings.SunIntensity),
        Mathematics::Vector4(inputs.Settings.SunColor.x, inputs.Settings.SunColor.y, inputs.Settings.SunColor.z,
                             inputs.Settings.AerialPerspectiveDensity),
        Mathematics::Vector4(inputs.Settings.ScatterAlbedo.x, inputs.Settings.ScatterAlbedo.y,
                             inputs.Settings.ScatterAlbedo.z, 0.0f),
        glm::uvec4(gw, gh, gd, lightCount),
    };

    const BufferHandle paramsBuf = paramsUpload.Buffer;
    const uint64_t paramsOffset = paramsUpload.Offset;
    const BufferHandle lightsBuf = lightsUpload.Buffer;
    const uint64_t lightsOffset = lightsUpload.Offset;
    const bool hasDepth = inputs.Depth.IsValid();
    const RenderGraph::RGTexture depthTex = hasDepth
        ? inputs.Depth
        : Pipeline::Nodes::Detail::CreateClearedFallbackTexture(frame, "Froxel.FallbackDepth",
                                                                TextureFormat::R32_FLOAT);
    const RenderGraph::RGTexture sceneColor = inputs.SceneColor;
    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;

    // 1. Inject density + directional/local/aerial in-scattering into 3D froxel grid.
    const uint32_t injX = (gw + 3u) / 4u;
    const uint32_t injY = (gh + 3u) / 4u;
    const uint32_t injZ = (gd + 3u) / 4u;
    frame.AddComputePass(
        "NextGen.FroxelInject", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Inject].Pipeline);
            builder.Write(injectTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, injectTex, paramsBuf, paramsOffset, lightsBuf, lightsOffset, lightsBytes, injX, injY,
         injZ](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Inject];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.FroxelInject.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("FroxelParamsBlock", paramsBuf, paramsOffset, sizeof(FroxelParamsGPU));
            wd.AddStorageBuffer("uLights", lightsBuf, lightsOffset, lightsBytes);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oFroxelInject",
                                                            ctx.GetTexture(injectTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(injX, injY, injZ);
        });

    // 2. Raymarch front-to-back along depth slices.
    const uint32_t scatX = (gw + 7u) / 8u;
    const uint32_t scatY = (gh + 7u) / 8u;
    frame.AddComputePass(
        "NextGen.FroxelScatter", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Scatter].Pipeline);
            builder.Read(injectTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(integTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, injectTex, integTex, paramsBuf, paramsOffset, scatX, scatY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Scatter];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.FroxelScatter.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("FroxelParamsBlock", paramsBuf, paramsOffset, sizeof(FroxelParamsGPU));
            wd.AddCombinedImageSampler("uFroxelInject", ctx.GetTexture(injectTex), m_PointSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oFroxelIntegrated",
                                                            ctx.GetTexture(integTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(scatX, scatY, 1u);
        });

    // 3. Apply trilinear integrated froxel volumetric lighting & aerial perspective to SceneColor.
    const uint32_t appX = (width + 7u) / 8u;
    const uint32_t appY = (height + 7u) / 8u;
    frame.AddComputePass(
        "NextGen.FroxelApply", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Apply].Pipeline);
            builder.Read(sceneColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depthTex, RenderGraph::RGTextureRead::Sampled);
            builder.Read(integTex, RenderGraph::RGTextureRead::Sampled);
            builder.Write(outTex, RenderGraph::RGTextureWrite::Storage);
        },
        [this, sceneColor, depthTex, integTex, outTex, paramsBuf, paramsOffset, width, height, hasDepth, appX,
         appY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Apply];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "NextGen.FroxelApply.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddUniformBuffer("FroxelParamsBlock", paramsBuf, paramsOffset, sizeof(FroxelParamsGPU));
            wd.AddCombinedImageSampler("uSceneColor", ctx.GetTexture(sceneColor), m_PointSampler);
            wd.AddCombinedImageSampler("uDepth", ctx.GetTexture(depthTex), m_PointSampler);
            wd.AddCombinedImageSampler("uFroxelIntegrated", ctx.GetTexture(integTex), m_LinearSampler);
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oOutputColor", ctx.GetTexture(outTex));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (prog.Meta && !prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("extentAndFlags", glm::uvec4(width, height, hasDepth ? 1u : 0u, 0u));
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(appX, appY, 1u);
        });

    return {outTex, integTex};
}

} // namespace GameEngine::Engine::Renderer
