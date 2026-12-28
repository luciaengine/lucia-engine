#include "Engine/Rendering/TemporalSuperResolutionFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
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

TemporalSuperResolutionFeature::TemporalSuperResolutionFeature() = default;
TemporalSuperResolutionFeature::~TemporalSuperResolutionFeature() = default;

void TemporalSuperResolutionFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void TemporalSuperResolutionFeature::ResetCachedResources()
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
    m_LinearSampler = {};
}

bool TemporalSuperResolutionFeature::EnsureResources(IDevice& device)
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
        "Shaders/tsr_resolve.shaderpkg",
        "Shaders/tsr_rcas.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "TSR_Resolve",
        "TSR_RCAS",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("TemporalSuperResolutionFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("TemporalSuperResolutionFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("TSR.PointClamp"));
    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device.CreateSampler(SamplerDesc::MaterialLinearClamp("TSR.LinearClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid() && m_LinearSampler.IsValid();
    return m_ShadersReady;
}

PipelineBuildState TemporalSuperResolutionFeature::RequestPipelinesAhead(IDevice& device, bool enableRcas)
{
    if (!EnsureResources(device))
        return PipelineBuildState::Failed;
    const auto resolve = device.RequestComputePipeline(m_Programs[Resolve].Pipeline);
    if (!enableRcas)
        return resolve;
    const auto sharpen = device.RequestComputePipeline(m_Programs[Rcas].Pipeline);
    if (resolve == PipelineBuildState::Failed || sharpen == PipelineBuildState::Failed)
        return PipelineBuildState::Failed;
    return resolve == PipelineBuildState::Pending ? resolve : sharpen;
}

TemporalSuperResolutionOutputs TemporalSuperResolutionFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const TemporalSuperResolutionInputs& inputs,
    const TemporalSuperResolutionSettings& settings,
    RenderGraph::RGTexture explicitUpscaledOut,
    RenderGraph::RGTexture explicitHistoryOut,
    int32_t passPhase)
{
    if (!settings.Enabled || inputs.RenderWidth == 0u || inputs.RenderHeight == 0u ||
        inputs.OutputWidth == 0u || inputs.OutputHeight == 0u ||
        !inputs.ColorInput.IsValid() || !inputs.DepthInput.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const glm::uvec2 renderSize(inputs.RenderWidth, inputs.RenderHeight);
    const glm::uvec2 outputSize(inputs.OutputWidth, inputs.OutputHeight);
    const uint32_t groupsX = (outputSize.x + 7u) / 8u;
    const uint32_t groupsY = (outputSize.y + 7u) / 8u;

    TextureDesc outDesc{};
    outDesc.width = outputSize.x;
    outDesc.height = outputSize.y;
    outDesc.mipLevels = 1u;
    outDesc.arrayLayers = 1u;
    outDesc.sampleCount = 1u;
    outDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    outDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                          TextureUsage::TransferSrc);
    outDesc.debugName = "TSR.History";

    const bool doRcas = settings.EnableRcas && settings.Sharpness > 1e-3f;
    const RenderGraph::RGTexture historyOut = explicitHistoryOut.IsValid()
        ? explicitHistoryOut
        : ((!doRcas && explicitUpscaledOut.IsValid()) ? explicitUpscaledOut : frame.CreateTexture("TSR.History", outDesc));

    const RenderGraph::RGTexture colorIn = inputs.ColorInput;
    const RenderGraph::RGTexture depthIn = inputs.DepthInput;
    const RenderGraph::RGTexture motionIn = inputs.MotionVectors;
    const RenderGraph::RGTexture reactiveIn = inputs.ReactiveMask;
    const RenderGraph::RGTexture prevHistory = inputs.PrevHistory;

    const bool hasMotion = motionIn.IsValid();
    const bool hasReactive = reactiveIn.IsValid();
    const bool hasHistory = !settings.ResetHistory && prevHistory.IsValid();
    RenderGraph::RGTexture fallbackZero;
    auto getFallbackZero = [&]() -> RenderGraph::RGTexture
    {
        if (!fallbackZero.IsValid())
            fallbackZero = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "TSR.FallbackZero", TextureFormat::R16G16B16A16_FLOAT);
        return fallbackZero;
    };
    const RenderGraph::RGTexture effectiveMotion = hasMotion ? motionIn : getFallbackZero();
    const RenderGraph::RGTexture effectiveReactive = hasReactive ? reactiveIn : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevHistory = hasHistory ? prevHistory : getFallbackZero();
    const glm::vec2 jitterPx(settings.JitterX, settings.JitterY);
    const float baseHistoryBlend = std::clamp(settings.BaseHistoryBlend, 0.0f, 0.95f);
    const float reactiveScale = std::max(0.0f, settings.ReactiveScale);
    const float varianceClipGamma = std::max(0.25f, settings.VarianceClipGamma);

    struct alignas(16) TsrCameraUBO
    {
        glm::mat4 InvViewProj{1.0f};
        glm::mat4 PrevViewProj{1.0f};
        glm::uvec4 Flags{0u, 0u, 0u, 0u};
    };
    auto camAlloc = frame.AllocUpload<TsrCameraUBO>();
    if (camAlloc.Valid())
    {
        camAlloc.Ptr->InvViewProj = inputs.InvViewProj;
        camAlloc.Ptr->PrevViewProj = inputs.PrevViewProj;
        camAlloc.Ptr->Flags = glm::uvec4(inputs.HasCameraMatrices ? 1u : 0u, 0u, 0u, 0u);
    }

    // 1. Temporal reprojection + Catmull-Rom 5-tap + YCoCg variance clipping + reactive blend
    frame.AddComputePass(
        "TSR.Resolve", passPhase,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Resolve].Pipeline);
            builder.Read(colorIn, RenderGraph::RGTextureRead::Sampled);
            builder.Read(depthIn, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveMotion, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveReactive, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevHistory, RenderGraph::RGTextureRead::Sampled);
            builder.Write(historyOut, RenderGraph::RGTextureWrite::Storage);
        },
        [this, colorIn, depthIn, effectiveMotion, effectiveReactive, effectivePrevHistory, historyOut, hasHistory, doRcas,
         renderSize, outputSize, jitterPx, baseHistoryBlend, reactiveScale, varianceClipGamma, groupsX,
         groupsY, camBuf = camAlloc.Buffer, camOff = camAlloc.Offset, camValid = camAlloc.Valid()](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Resolve];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "TSR.Resolve.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uColorIn", ctx.GetTexture(colorIn), m_LinearSampler);
            wd.AddCombinedImageSampler("uDepthIn", ctx.GetTexture(depthIn), m_PointSampler);
            wd.AddCombinedImageSampler("uMotionIn", ctx.GetTexture(effectiveMotion), m_PointSampler);
            wd.AddCombinedImageSampler("uReactiveMask", ctx.GetTexture(effectiveReactive), m_LinearSampler);
            wd.AddCombinedImageSampler("uPrevHistory", ctx.GetTexture(effectivePrevHistory), m_LinearSampler);
            if (camValid)
                wd.TryAddUniformBuffer("uCam", camBuf, camOff, sizeof(TsrCameraUBO));
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oHistoryOut",
                                                            ctx.GetTexture(historyOut));

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            if (prog.Meta && !prog.Meta->PushConstants.empty())
            {
                NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                if (pc.IsValid())
                {
                    pc.Add("renderSize", renderSize);
                    pc.Add("outputSize", outputSize);
                    pc.Add("jitterPx", jitterPx);
                    pc.Add("baseHistoryBlend", baseHistoryBlend);
                    pc.Add("reactiveScale", reactiveScale);
                    pc.Add("varianceClipGamma", varianceClipGamma);
                    pc.Add("hasHistory", hasHistory ? 1u : 0u);
                    pc.Add("sharpenOutput", doRcas ? 1u : 0u);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    RenderGraph::RGTexture upscaledOut = historyOut;
    if (doRcas)
    {
        const RenderGraph::RGTexture rcasOut =
            explicitUpscaledOut.IsValid() ? explicitUpscaledOut : frame.CreateTexture("TSR.Upscaled", outDesc);
        const float sharpness = Math::Clamp01(settings.Sharpness);

        // 2. Optional RCAS sharpening pass
        frame.AddComputePass(
            "TSR.RCAS", passPhase,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Rcas].Pipeline);
                builder.Read(historyOut, RenderGraph::RGTextureRead::Sampled);
                builder.Write(rcasOut, RenderGraph::RGTextureWrite::Storage);
            },
            [this, historyOut, rcasOut, outputSize, sharpness, groupsX, groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Rcas];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "TSR.RCAS.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uColorIn", ctx.GetTexture(historyOut), m_PointSampler);
                wd.Flush();
                Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oSharpenedOut",
                                                                ctx.GetTexture(rcasOut));

                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(prog.Pipeline);
                if (!pipe.IsValid())
                    return;
                cl->SetPipeline(pipe);
                if (prog.Meta && !prog.Meta->PushConstants.empty())
                {
                    NamedPushConstantWriter pc(*prog.Meta, prog.Meta->PushConstants[0].Name);
                    if (pc.IsValid())
                    {
                        pc.Add("outputSize", outputSize);
                        pc.Add("sharpness", sharpness);
                        pc.Add("_pad0", 0.0f);
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });
        upscaledOut = rcasOut;
    }

    return {upscaledOut, historyOut};
}

} // namespace GameEngine::Engine::Renderer
