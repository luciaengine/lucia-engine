#include "Engine/Rendering/Pipeline/Features/FrameInterpolationFeature.h"

#include "Engine/Rendering/Pipeline/Nodes/PipelineNodeUtils.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/RenderGraph/RGGraph.h"

#include <cmath>
#include <string>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

void FrameInterpolationFeature::OnDeviceRebuilt(IDevice* device)
{
    m_Device = device;
    m_ViewInterpolators.Clear();
    m_HasRefusedDesc = false;
}

std::shared_ptr<FrameInterpolationFeature::ViewInterpolator> FrameInterpolationFeature::AcquireInterpolator(
    IDevice& device, uint32_t viewId, const FrameInterpolatorDesc& desc)
{
    if (const auto* existing = m_ViewInterpolators.Find(viewId); existing != nullptr && (*existing)->Desc == desc)
    {
        if (!(*existing)->Failed)
            return *existing;
        m_RefusedDesc = desc;
        m_HasRefusedDesc = true;
        return nullptr;
    }
    if (m_HasRefusedDesc && m_RefusedDesc == desc)
        return nullptr;

    std::unique_ptr<IFrameInterpolator> interpolator = device.CreateFrameInterpolator(desc);
    if (!interpolator)
    {
        m_RefusedDesc = desc;
        m_HasRefusedDesc = true;
        m_ViewInterpolators.Erase(viewId);
        return nullptr;
    }

    auto entry = std::make_shared<ViewInterpolator>();
    entry->Desc = desc;
    entry->Interpolator = std::shared_ptr<IFrameInterpolator>(std::move(interpolator));
    m_ViewInterpolators.GetOrInsert(viewId) = entry;
    return entry;
}

RenderGraph::RGTexture FrameInterpolationFeature::DeclareForView(
    Pipeline::ViewDeclare& d,
    RenderGraph::RGTexture inputColor,
    const std::string& /*outputKey*/)
{
    IDevice* device = d.Services.GetDevice();
    if (device == nullptr || !inputColor.IsValid())
        return inputColor;
    if (m_Device != device)
        OnDeviceRebuilt(device);

    const auto& inDesc = d.Frame.Graph().ResourceDesc(inputColor.Id);
    const uint32_t width = inDesc.Width;
    const uint32_t height = inDesc.Height;
    if (width == 0u || height == 0u)
        return inputColor;

    RenderGraph::RGTexture depth = d.ViewDepthResolved;
    if (!depth.IsValid())
    {
        depth = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
            d.Frame, "FrameInterp.FallbackDepth", TextureFormat::R32_FLOAT);
    }
    RenderGraph::RGTexture motion = d.ResolveTexture(Pipeline::Names::View::MotionVectors);
    if (!motion.IsValid())
    {
        motion = Pipeline::Nodes::Detail::CreateClearedFallbackTexture(
            d.Frame, "FrameInterp.FallbackMotion", TextureFormat::R16G16_FLOAT);
    }

    const auto& depthDesc = d.Frame.Graph().ResourceDesc(depth.Id);
    const auto& motionDesc = d.Frame.Graph().ResourceDesc(motion.Id);

    FrameInterpolatorDesc desc{};
    desc.InputWidth = width;
    desc.InputHeight = height;
    desc.OutputWidth = width;
    desc.OutputHeight = height;
    desc.ColorFormat = static_cast<TextureFormat>(inDesc.Format);
    desc.OutputFormat = static_cast<TextureFormat>(inDesc.Format);
    desc.DepthFormat = static_cast<TextureFormat>(depthDesc.Format);
    desc.MotionFormat = static_cast<TextureFormat>(motionDesc.Format);

    const uint32_t viewId = static_cast<uint32_t>(d.View.id);
    const std::shared_ptr<ViewInterpolator> entry = AcquireInterpolator(*device, viewId, desc);
    if (!entry || !entry->Interpolator)
        return inputColor;

    TextureDesc persistDesc{};
    persistDesc.width = width;
    persistDesc.height = height;
    persistDesc.mipLevels = 1;
    persistDesc.arrayLayers = 1;
    persistDesc.sampleCount = 1;
    persistDesc.format = static_cast<uint32_t>(desc.ColorFormat);
    persistDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::UnorderedAccess |
                                              TextureUsage::RenderTarget | TextureUsage::TransferSrc |
                                              TextureUsage::TransferDst);
    persistDesc.persistent = true;
    persistDesc.debugName = "FrameInterp.PrevColor";
    const std::string prevName = "FrameInterp.View" + std::to_string(viewId) + ".PrevColor";
    bool prevFresh = false;
    const RenderGraph::RGTexture prevColor = d.Frame.ImportPersistentTexture(prevName.c_str(), persistDesc, &prevFresh);

    persistDesc.debugName = "FrameInterp.Output";
    const RenderGraph::RGTexture outColor = d.Frame.CreateTexture("FrameInterp.Output", persistDesc);
    if (!prevColor.IsValid() || !outColor.IsValid())
        return inputColor;

    const uint64_t frameIndex = d.Frame.FrameIndex();
    const bool historyValid = !prevFresh && entry->HasHistory && (entry->LastFrameIndex + 1ull == frameIndex);

    const auto* cam = d.Services.Views().FindCameraData(d.View.cameraId);
    const auto ranges = d.Services.Views().ResolveCameraRanges(d.View.id);

    FrameInterpolatorFrame frame{};
    frame.NearPlane = std::max(ranges.Near, 0.01f);
    frame.FarPlane = std::max(ranges.CullingRange, frame.NearPlane + 1.0f);
    frame.FieldOfViewRadians = cam != nullptr ? (2.0f * std::atan2(1.0f, std::max(std::abs(cam->proj[1][1]), 0.1f)))
                                              : 1.0471976f;
    frame.AspectRatio = static_cast<float>(width) / static_cast<float>(height);
    frame.MotionScaleX = -static_cast<float>(width);
    frame.MotionScaleY = -static_cast<float>(height);
    frame.Reset = !historyValid;
    frame.DepthReversed = true;

    struct InterpState
    {
        bool Encoded = false;
    };
    auto* state = d.Frame.AllocatePassData<InterpState>();

    d.Frame.AddComputePass(
        d.PassName("FrameInterpolation").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Read(inputColor, RenderGraph::RGTextureRead::Sampled);
            p.Read(prevColor, RenderGraph::RGTextureRead::Sampled);
            p.Read(depth, RenderGraph::RGTextureRead::Sampled);
            p.Read(motion, RenderGraph::RGTextureRead::Sampled);
            p.Write(outColor, RenderGraph::RGTextureWrite::Storage);
        },
        [entry, state, frame, inputColor, prevColor, depth, motion, outColor](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd == nullptr || entry->Failed)
                return;
            FrameInterpolatorFrame f = frame;
            f.Color = ctx.GetTexture(inputColor);
            f.PrevColor = ctx.GetTexture(prevColor);
            f.Depth = ctx.GetTexture(depth);
            f.Motion = ctx.GetTexture(motion);
            f.Output = ctx.GetTexture(outColor);
            state->Encoded = entry->Interpolator->Encode(*ctx.Cmd, f);
            entry->Failed = !state->Encoded;
        });

    // Save current input frame into PrevColor for the next frame.
    d.Frame.AddPass(
        d.PassName("FrameInterpolationHistoryUpdate").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.Read(inputColor, RenderGraph::RGTextureRead::CopySrc);
            p.Write(prevColor, RenderGraph::RGTextureWrite::CopyDst);
        },
        [inputColor, prevColor](RenderGraph::RGContext& ctx)
        {
            if (ctx.Cmd == nullptr)
                return;
            ctx.Cmd->CopyTexture(ctx.GetTexture(inputColor), ctx.GetTexture(prevColor));
        });

    entry->LastFrameIndex = frameIndex;
    entry->HasHistory = true;
    return outColor;
}

} // namespace GameEngine::Engine::Renderer
