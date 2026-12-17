#include "Engine/Rendering/SpatiotemporalDenoiserFeature.h"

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

SpatiotemporalDenoiserFeature::SpatiotemporalDenoiserFeature() = default;
SpatiotemporalDenoiserFeature::~SpatiotemporalDenoiserFeature() = default;

void SpatiotemporalDenoiserFeature::OnDeviceRebuilt(IDevice* device)
{
    ResetCachedResources();
    m_Device = device;
}

void SpatiotemporalDenoiserFeature::ResetCachedResources()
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

bool SpatiotemporalDenoiserFeature::EnsureResources(IDevice& device)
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
        "Shaders/svgf_temporal.shaderpkg",
        "Shaders/svgf_atrous.shaderpkg",
    };
    constexpr std::array<const char*, ProgramCount> names = {
        "SVGF_Temporal",
        "SVGF_Atrous",
    };

    bool ok = true;
    for (size_t i = 0; i < ProgramCount; ++i)
    {
        ShaderPackage pkg{};
        std::string error;
        if (!LoadShaderPkg(paths[i], device.PreferredShaderSource(), pkg, &error))
        {
            Logger::Log::Warning("SpatiotemporalDenoiserFeature: failed to load {}: {}", paths[i], error);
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
            Logger::Log::Warning("SpatiotemporalDenoiserFeature: layout failed for {}: {}", paths[i], error);
            ok = false;
            continue;
        }
        prog.Pipeline = device.InternComputePipeline(std::move(desc));
        ok &= prog.Pipeline.IsValid();
    }

    if (!m_PointSampler.IsValid())
        m_PointSampler = device.CreateSampler(SamplerDesc::PointClamp("SVGF.PointClamp"));

    m_ShadersReady = ok && m_PointSampler.IsValid();
    return m_ShadersReady;
}

void SpatiotemporalDenoiserFeature::RequestPipelinesAhead(IDevice& device, uint32_t atrousIterations)
{
    if (!EnsureResources(device))
        return;
    if (m_Programs[Temporal].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Temporal].Pipeline);
    if (atrousIterations > 0u && m_Programs[Atrous].Pipeline.IsValid())
        device.RequestComputePipeline(m_Programs[Atrous].Pipeline);
}

SpatiotemporalDenoiserOutputs SpatiotemporalDenoiserFeature::DeclarePasses(
    RenderGraph::RGFrame& frame,
    IDevice& device,
    const SpatiotemporalDenoiserInputs& inputs,
    const SpatiotemporalDenoiserSettings& settings,
    RenderGraph::RGTexture explicitDenoisedOut,
    RenderGraph::RGTexture explicitTemporalOut,
    RenderGraph::RGTexture explicitMomentsOut)
{
    if (!settings.Enabled || inputs.Width == 0u || inputs.Height == 0u ||
        !inputs.NoisyInput.IsValid() || (!inputs.Depth.IsValid() && !inputs.WorldPosDepth.IsValid()) ||
        !inputs.NormalRoughness.IsValid())
    {
        return {};
    }
    if (!EnsureResources(device))
        return {};

    const uint32_t width = inputs.Width;
    const uint32_t height = inputs.Height;
    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;
    const glm::uvec2 screenSize(width, height);
    const uint32_t atrousIterations = std::min(settings.AtrousIterations, 5u);

    TextureDesc colorDesc{};
    colorDesc.width = width;
    colorDesc.height = height;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                          TextureUsage::UnorderedAccess | TextureUsage::TransferSrc);
    colorDesc.debugName = "SVGF.Color";

    const RenderGraph::RGTexture temporalColor =
        explicitTemporalOut.IsValid() ? explicitTemporalOut : frame.CreateTexture("SVGF.TemporalColor", colorDesc);
    const RenderGraph::RGTexture accumMoments =
        explicitMomentsOut.IsValid() ? explicitMomentsOut : frame.CreateTexture("SVGF.Moments", colorDesc);

    const bool useDepth = inputs.Depth.IsValid();
    const bool usePrevDepth = inputs.PrevDepth.IsValid();
    const RenderGraph::RGTexture noisyInput = inputs.NoisyInput;
    const RenderGraph::RGTexture worldPosDepth = useDepth ? inputs.Depth : inputs.WorldPosDepth;
    const RenderGraph::RGTexture normalRoughness = inputs.NormalRoughness;
    const RenderGraph::RGTexture motionVectors = inputs.MotionVectors;
    const RenderGraph::RGTexture prevColor = inputs.PrevColor;
    const RenderGraph::RGTexture prevMoments = inputs.PrevMoments;
    const RenderGraph::RGTexture prevWorldPosDepth = usePrevDepth ? inputs.PrevDepth : inputs.PrevWorldPosDepth;
    const RenderGraph::RGTexture prevNormalRoughness = inputs.PrevNormalRoughness;

    const bool hasMotion = motionVectors.IsValid();
    const bool hasHistory = prevColor.IsValid() && prevMoments.IsValid() &&
                            (usePrevDepth || inputs.PrevWorldPosDepth.IsValid()) && prevNormalRoughness.IsValid();
    RenderGraph::RGTexture fallbackZero;
    auto getFallbackZero = [&]() -> RenderGraph::RGTexture
    {
        if (!fallbackZero.IsValid())
            fallbackZero = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
                frame, "SVGF.FallbackZero", TextureFormat::R16G16B16A16_FLOAT);
        return fallbackZero;
    };
    const RenderGraph::RGTexture effectiveMotion = hasMotion ? motionVectors : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevColor = hasHistory ? prevColor : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevMoments = hasHistory ? prevMoments : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevWorldPos = hasHistory ? prevWorldPosDepth : getFallbackZero();
    const RenderGraph::RGTexture effectivePrevNormRough = hasHistory ? prevNormalRoughness : getFallbackZero();
    const float minAlpha = std::clamp(settings.MinTemporalAlpha, 0.01f, 1.0f);
    const float minMomentsAlpha = std::clamp(settings.MinMomentsAlpha, 0.01f, 1.0f);
    const float maxHistoryLen = std::max(1.0f, settings.MaxHistoryLength);
    const float depthThresh = std::max(1e-3f, settings.DepthRejectThreshold);
    const float normalThresh = std::clamp(settings.NormalRejectThreshold, 0.0f, 0.999f);
    const float planeThresh = std::max(1e-3f, settings.PlaneRejectThreshold);

    struct SvgfWorldPosUnprojGPU
    {
        glm::mat4 InvViewProj{1.0f};
        glm::mat4 PrevInvViewProj{1.0f};
        glm::vec4 CameraPosAndFlags{0.0f};
        glm::vec4 PrevCameraPosAndFlags{0.0f};
    };
    static_assert(sizeof(SvgfWorldPosUnprojGPU) == 160u,
                  "SvgfWorldPosUnprojGPU must stay 160 bytes for GLSL std140 parity");
    auto unprojUpload = frame.AllocUpload<SvgfWorldPosUnprojGPU>();
    if (!unprojUpload.Valid())
        return {};
    unprojUpload.Ptr->InvViewProj = settings.InvViewProj;
    unprojUpload.Ptr->PrevInvViewProj = settings.PrevInvViewProj;
    unprojUpload.Ptr->CameraPosAndFlags = glm::vec4(settings.CameraPos, useDepth ? 1.0f : 0.0f);
    unprojUpload.Ptr->PrevCameraPosAndFlags = glm::vec4(settings.PrevCameraPos, usePrevDepth ? 1.0f : 0.0f);
    const BufferHandle unprojBuf = unprojUpload.Buffer;
    const uint64_t unprojOffset = unprojUpload.Offset;

    // 1. Temporal reprojection + luminance moment accumulation + variance estimation
    frame.AddComputePass(
        "SVGF.Temporal", PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& builder)
        {
            builder.UsePipeline(m_Programs[Temporal].Pipeline);
            builder.Read(noisyInput, RenderGraph::RGTextureRead::Sampled);
            builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
            builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectiveMotion, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevColor, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevMoments, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevWorldPos, RenderGraph::RGTextureRead::Sampled);
            builder.Read(effectivePrevNormRough, RenderGraph::RGTextureRead::Sampled);
            builder.Write(temporalColor, RenderGraph::RGTextureWrite::Storage);
            builder.Write(accumMoments, RenderGraph::RGTextureWrite::Storage);
        },
        [this, noisyInput, effectivePrevColor, effectivePrevMoments, worldPosDepth, normalRoughness, effectiveMotion,
         effectivePrevWorldPos, effectivePrevNormRough, temporalColor, accumMoments, unprojBuf, unprojOffset, hasHistory,
         screenSize, minAlpha, minMomentsAlpha, maxHistoryLen, depthThresh, normalThresh, planeThresh, groupsX,
         groupsY](RenderGraph::RGContext& ctx)
        {
            IDevice* dev = ctx.GetDevice();
            CommandList* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const ComputeProgram& prog = m_Programs[Temporal];
            DescriptorSetDesc dsDesc{};
            dsDesc.layout = prog.Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "SVGF.Temporal.Set0";
            const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
            wd.AddCombinedImageSampler("uNoisyIn", ctx.GetTexture(noisyInput), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevColor", ctx.GetTexture(effectivePrevColor), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevMoments", ctx.GetTexture(effectivePrevMoments), m_PointSampler);
            wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
            wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
            wd.AddCombinedImageSampler("uMotionVectors", ctx.GetTexture(effectiveMotion), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevWorldPosDepth", ctx.GetTexture(effectivePrevWorldPos), m_PointSampler);
            wd.AddCombinedImageSampler("uPrevNormalRoughness", ctx.GetTexture(effectivePrevNormRough), m_PointSampler);
            wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(SvgfWorldPosUnprojGPU));
            wd.Flush();
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oAccumColor",
                                                            ctx.GetTexture(temporalColor));
            Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oAccumMoments",
                                                            ctx.GetTexture(accumMoments));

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
                    pc.Add("hasHistory", hasHistory ? 1u : 0u);
                    pc.Add("minAlpha", minAlpha);
                    pc.Add("minMomentsAlpha", minMomentsAlpha);
                    pc.Add("maxHistoryLen", maxHistoryLen);
                    pc.Add("depthThresh", depthThresh);
                    pc.Add("normalThresh", normalThresh);
                    pc.Add("planeThresh", planeThresh);
                    pc.Add("_pad0", 0.0f);
                    pc.Flush(cl);
                }
            }
            cl->BindDescriptorSet(0u, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    // 2. Variance-guided multi-step À-Trous spatial wavelet filter
    RenderGraph::RGTexture currentColor = temporalColor;
    const float phiDepth = std::max(1e-3f, settings.PhiDepth);
    const float phiNormal = std::max(1.0f, settings.PhiNormal);
    const float phiLuma = std::max(1e-3f, settings.PhiLuma);

    for (uint32_t iter = 0u; iter < atrousIterations; ++iter)
    {
        const uint32_t stepSize = 1u << iter;
        const bool isLast = (iter + 1u == atrousIterations);
        const RenderGraph::RGTexture nextOut = (isLast && explicitDenoisedOut.IsValid())
            ? explicitDenoisedOut
            : frame.CreateTexture((iter % 2u == 0u) ? "SVGF.AtrousPing" : "SVGF.AtrousPong", colorDesc);

        const char* passNames[] = {
            "SVGF.Atrous0",
            "SVGF.Atrous1",
            "SVGF.Atrous2",
            "SVGF.Atrous3",
            "SVGF.Atrous4",
        };

        frame.AddComputePass(
            passNames[iter], PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Programs[Atrous].Pipeline);
                builder.Read(currentColor, RenderGraph::RGTextureRead::Sampled);
                builder.Read(worldPosDepth, RenderGraph::RGTextureRead::Sampled);
                builder.Read(normalRoughness, RenderGraph::RGTextureRead::Sampled);
                builder.Write(nextOut, RenderGraph::RGTextureWrite::Storage);
            },
            [this, currentColor, worldPosDepth, normalRoughness, unprojBuf, unprojOffset, nextOut, screenSize, stepSize,
             phiDepth, phiNormal, phiLuma, groupsX, groupsY](RenderGraph::RGContext& ctx)
            {
                IDevice* dev = ctx.GetDevice();
                CommandList* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const ComputeProgram& prog = m_Programs[Atrous];
                DescriptorSetDesc dsDesc{};
                dsDesc.layout = prog.Set0Layout;
                dsDesc.transient = true;
                dsDesc.debugName = "SVGF.Atrous.Set0";
                const DescriptorSetHandle ds = dev->CreateDescriptorSet(dsDesc);
                if (!ds.IsValid())
                    return;

                NamedDescriptorWriter wd(dev, ds, *prog.Meta, 0u);
                wd.AddCombinedImageSampler("uColorVarIn", ctx.GetTexture(currentColor), m_PointSampler);
                wd.AddCombinedImageSampler("uWorldPosDepth", ctx.GetTexture(worldPosDepth), m_PointSampler);
                wd.AddCombinedImageSampler("uNormalRoughness", ctx.GetTexture(normalRoughness), m_PointSampler);
                wd.AddUniformBuffer("uWorldPosUnproj", unprojBuf, unprojOffset, sizeof(SvgfWorldPosUnprojGPU));
                wd.Flush();
                Pipeline::Nodes::Detail::BindStorageImageByName(dev, ds, *prog.Meta, "oColorVarOut",
                                                                ctx.GetTexture(nextOut));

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
                        pc.Add("stepSize", stepSize);
                        pc.Add("phiDepth", phiDepth);
                        pc.Add("phiNormal", phiNormal);
                        pc.Add("phiLuma", phiLuma);
                        pc.Add("_pad", glm::vec2(0.0f));
                        pc.Flush(cl);
                    }
                }
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Dispatch(groupsX, groupsY, 1u);
            });

        currentColor = nextOut;
    }

    SpatiotemporalDenoiserOutputs out{};
    out.DenoisedColor = currentColor;
    out.TemporalColor = temporalColor;
    out.Moments = accumMoments;
    return out;
}

} // namespace GameEngine::Engine::Renderer
