#include "Engine/Rendering/Pipeline/Nodes/MotionBlurNode.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"

#include "Core/Time.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/NamedDescriptorWriter.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{

struct MotionBlurParamsCPU
{
    float InvViewProj[16];
    float PrevViewProj[16];
    float Extent[4];
    float Params0[4];
    float Params1[4];
};
static_assert(sizeof(MotionBlurParamsCPU) == 176, "must match motion_blur.comp MotionBlurParams");

} // namespace

bool MotionBlurNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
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

void MotionBlurNode::Declare(RenderPipelineInstance& instance, const PipelineDeclareContext& /*ctx*/)
{
    if (auto* device = instance.GetRenderServices().GetDevice())
        LoadShader(device);
}

void MotionBlurNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture source = d.ResolveTexture(m_InputKey);
    if (!source.IsValid())
        return;

    const PostProcessSettings settings =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    if (!settings.IsMotionBlurActive() || !m_Pipeline.IsValid() || !m_Meta ||
        !m_LinearSampler.IsValid() || !m_PointSampler.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    const RenderGraph::RGTexture mvTex = m_MotionVectors.Declare(d);
    if (!depth.IsValid() || !output.IsValid() || !mvTex.IsValid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    const auto& srcDesc = d.Frame.Graph().ResourceDesc(source.Id);
    const uint32_t width = srcDesc.Width;
    const uint32_t height = srcDesc.Height;
    if (width == 0 || height == 0)
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }

    MotionBlurParamsCPU params{};
    Matrix4x4 identity = Matrix4x4::Identity();
    std::memcpy(params.InvViewProj, identity.Data(), sizeof(float) * 16);
    std::memcpy(params.PrevViewProj, identity.Data(), sizeof(float) * 16);

    bool prevValid = false;
    if (const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId))
    {
        const ViewDeformationClock clock =
            d.Services.TemporalHistory().ResolveDeformationClock(Time::GetCumulativeSeconds());
        const ViewTemporalSample currentSample{*cam, clock.TimeSeconds,
                                               d.Services.GetScrollAnimationTimeSeconds(), clock.Origin};
        const ViewTemporalSample* previous = d.Services.TemporalHistory().Advance(
            d.View.id, d.Frame.FrameIndex(), currentSample, d.Frame.SubmittedFrameCount(), &prevValid);
        const CameraData& prevCam = (prevValid && previous) ? previous->Camera : *cam;
        const TemporalReprojection reproj = ResolveTemporalReprojection(*cam, prevCam);
        const Matrix4x4 invVp = Mathematics::Inverse(reproj.CurrentViewProj);
        std::memcpy(params.InvViewProj, invVp.Data(), sizeof(float) * 16);
        std::memcpy(params.PrevViewProj, reproj.PreviousViewProj.Data(), sizeof(float) * 16);
    }

    params.Extent[0] = static_cast<float>(width);
    params.Extent[1] = static_cast<float>(height);
    params.Extent[2] = 1.0f / static_cast<float>(width);
    params.Extent[3] = 1.0f / static_cast<float>(height);
    params.Params0[0] = settings.MotionBlurIntensity;
    params.Params0[1] = settings.MotionBlurMaxVelocityPixels;
    params.Params0[2] = static_cast<float>(std::clamp(settings.MotionBlurSampleCount, 4, 32));
    params.Params0[3] = settings.MotionBlurVelocityThreshold;
    params.Params1[0] = std::clamp(settings.MotionBlurDepthWeight, 0.0f, 1.0f);
    params.Params1[1] = prevValid ? 1.0f : 0.0f;

    auto alloc = d.Frame.AllocUpload<MotionBlurParamsCPU>();
    if (!alloc.Valid())
    {
        d.PublishTexture(m_OutputKey, source);
        return;
    }
    *alloc.Ptr = params;
    const BufferHandle paramsBuf = alloc.Buffer;
    const uint64_t paramsOffset = alloc.Offset;

    d.MarkPreExposed(output);

    const uint32_t groupsX = (width + 7u) / 8u;
    const uint32_t groupsY = (height + 7u) / 8u;

    d.Frame.AddComputePass(
        d.PassName("MotionBlur").c_str(), PassPhase::kPostProcess,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(m_Pipeline);
            p.Read(source, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(mvTex, RenderGraph::RGTextureRead::Sampled);
            p.Write(output, RenderGraph::RGTextureWrite::Storage);
        },
        [this, source, depth, mvTex, output, paramsBuf, paramsOffset, groupsX, groupsY](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto srcTex = ctx.GetTexture(source);
            const auto depthTex = ctx.GetTexture(depth);
            const auto mv = ctx.GetTexture(mvTex);
            const auto dstTex = ctx.GetTexture(output);
            if (!srcTex.IsValid() || !depthTex.IsValid() || !mv.IsValid() || !dstTex.IsValid())
                return;

            DescriptorSetDesc dsDesc{};
            dsDesc.layout = m_Set0Layout;
            dsDesc.transient = true;
            dsDesc.debugName = "MotionBlur.Set0";
            auto ds = dev->CreateDescriptorSet(dsDesc);
            if (!ds.IsValid())
                return;

            Detail::BindStorageImageByName(dev, ds, *m_Meta, "uOutColor", dstTex);
            NamedDescriptorWriter wd(dev, ds, *m_Meta, 0);
            bool ok = true;
            ok &= wd.TryAddCombinedImageSampler("uSceneColor", srcTex, m_LinearSampler);
            ok &= wd.TryAddCombinedImageSampler("uDepth", depthTex, m_PointSampler);
            ok &= wd.TryAddCombinedImageSampler("uMV", mv, m_PointSampler);
            ok &= wd.TryAddUniformBuffer("Mb", paramsBuf, paramsOffset, sizeof(MotionBlurParamsCPU));
            if (!ok)
            {
                if (!m_WarnedBindingMismatch)
                {
                    m_WarnedBindingMismatch = true;
                    Logger::Log::Error("MotionBlurNode: descriptor name mismatch vs motion_blur reflection");
                }
                return;
            }
            wd.Flush();

            const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
            if (!pipe.IsValid())
                return;
            cl->SetPipeline(pipe);
            cl->BindDescriptorSet(0, ds, pipe);
            cl->Dispatch(groupsX, groupsY, 1u);
        });

    d.PublishTexture(m_OutputKey, output);
}

void MotionBlurNode::LoadShader(IDevice* device)
{
    if (m_LoadAttempted || !device)
        return;
    m_LoadAttempted = true;

    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg("Shaders/motion_blur.shaderpkg", device->PreferredShaderSource(), pkg, &error))
    {
        LOG_WARNING("MotionBlurNode: failed to load Shaders/motion_blur.shaderpkg: {}", error);
        return;
    }
    const auto cs = pkg.stageBytes.find("cs");
    if (cs == pkg.stageBytes.end() || cs->second.empty())
        return;

    m_Meta = std::make_unique<ShaderMeta>(std::move(pkg.meta));
    ComputePipelineDesc desc{};
    desc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(cs->second));
    desc.DebugName = "MotionBlur";
    auto patch = [&](uint32_t setIndex, DescriptorSetLayoutDesc& layout)
    {
        if (setIndex == 0)
            m_Set0Layout = layout;
    };
    if (!MaterialHelper::ApplyShaderMetaToComputeDesc(*device, *m_Meta, desc, MaterialBuilder::MergeMode::Auto,
                                                      {true, 128}, patch, &error))
    {
        LOG_WARNING("MotionBlurNode: failed to build pipeline layout: {}", error);
        return;
    }
    m_Pipeline = device->InternComputePipeline(std::move(desc));
    if (!m_LinearSampler.IsValid())
        m_LinearSampler = device->CreateSampler(SamplerDesc::MaterialLinearClamp("MotionBlur.LinearClamp"));
    if (!m_PointSampler.IsValid())
        m_PointSampler = device->CreateSampler(SamplerDesc::PointClamp("MotionBlur.PointClamp"));
}

void MotionBlurNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    if (!device || ahead.View.worldPaused)
        return;
    const PostProcessSettings settings =
        ahead.Services.GetEffectivePostProcessSettings(ahead.View.id, ahead.View.worldId);
    if (!settings.IsMotionBlurActive())
        return;
    LoadShader(device);
    if (m_Pipeline.IsValid())
        device->RequestComputePipeline(m_Pipeline);
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
