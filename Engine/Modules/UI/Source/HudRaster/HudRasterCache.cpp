#include "HudRasterCache.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include "UI/UIPrimitive.h"

#include <atomic>

namespace GameEngine
{
namespace UI
{
namespace
{

using namespace Rendering;
using Mathematics::RectInt;

// The UI pass's clear value: the cache holds premultiplied color, so zero is
// "nothing drawn here" and composites to no change.
constexpr float kTransparent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
// The partial fill's zero source; any size works, the copy samples one texel.
constexpr uint32_t kZeroSourceSize = 4;
// The cache's format for every supported target. Half floats hold each UI
// layer's blend result with less rounding than an 8-bit target does, so the
// composite stays within one 8-bit step of a direct draw on 8-bit targets; a
// cache in the target's own 8-bit format rounds twice and reaches two steps.
// The blend space is the target's: the UI pass picks its pipelines from the
// declared target space, and the composite blends the way the target does.
constexpr TextureFormat kCacheFormat = TextureFormat::R16G16B16A16_FLOAT;

std::string NextPoolName()
{
    // Pool names are one keyspace per process; each cache owns one texture.
    static std::atomic<uint64_t> s_NextId{0};
    return "UI.HudRasterCache." + std::to_string(s_NextId.fetch_add(1, std::memory_order_relaxed));
}

bool AnyCaretOrOutOfRange(std::span<const UIPrimitive> primitives, std::span<const uint32_t> drawOrder)
{
    // A caret blinks on the push-constant clock, which the content does not hold.
    for (const uint32_t slot : drawOrder)
        if (slot >= primitives.size() || (primitives[slot].ModeAndFlags & kPrimCaretBit) != 0)
            return true;
    return false;
}

void SetScissor(CommandList& cmd, const RectInt& r)
{
    cmd.SetScissor(static_cast<uint32_t>(r.X), static_cast<uint32_t>(r.Y), static_cast<uint32_t>(r.Width),
                   static_cast<uint32_t>(r.Height));
}

RenderGraph::RGAttachmentOps TransparentClearOps()
{
    RenderGraph::RGAttachmentOps ops{};
    ops.Load = RenderGraph::RGLoadOp::Clear;
    ops.Store = RenderGraph::RGStoreOp::Store;
    for (int i = 0; i < 4; ++i)
        ops.Clear.Color[i] = kTransparent[i];
    return ops;
}

// Target formats the cache composites onto. Other targets draw the UI directly.
bool SupportsTargetFormat(uint32_t format)
{
    switch (static_cast<TextureFormat>(format))
    {
    case TextureFormat::R16G16B16A16_FLOAT:
    case TextureFormat::RGBA8_SRGB:
    case TextureFormat::BGRA8_SRGB:
    case TextureFormat::RGBA8_UNORM:
    case TextureFormat::BGRA8_UNORM:
        return true;
    default:
        return false;
    }
}

} // namespace

HudRasterCache::HudRasterCache(IDevice& device) : m_Device(device), m_PoolName(NextPoolName()) {}

bool HudRasterCache::EnsurePipelines(uint64_t deviceGeneration)
{
    if (m_PipelineGeneration == deviceGeneration)
        return m_CompositePipeline.IsValid();
    // Pipelines and the texture belong to one device generation.
    m_PipelineGeneration = deviceGeneration;
    m_Content.reset();
    m_Key.reset();
    m_PartialBroken = false;
    m_CompositePipeline = {};
    m_ClearPipeline = {};

    PipelineDesc composite{};
    if (!RenderGraph::LoadCopyPipelineDesc(m_Device.PreferredShaderSource(), "UI Overlay raster composite",
                                           "UI Overlay raster composite.Set0", m_CompositeLayout, composite))
        return false;
    // The UI pipeline's blend: premultiplied source-over.
    composite.EnableBlending(true, BlendFactor::One, BlendFactor::OneMinusSrcAlpha);
    m_CompositePipeline = PipelineDescTranslator::InternGraphics(m_Device, composite);

    // The same copy program with blending off writes the sampled zeros as they are.
    PipelineDesc clear{};
    if (RenderGraph::LoadCopyPipelineDesc(m_Device.PreferredShaderSource(), "UI HUD raster clear",
                                          "UI HUD raster clear.Set0", m_ClearLayout, clear))
    {
        clear.EnableBlending(false);
        m_ClearPipeline = PipelineDescTranslator::InternGraphics(m_Device, clear);
    }
    return m_CompositePipeline.IsValid();
}

HudRasterCache::FramePlan HudRasterCache::Plan(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                                               const Inputs& inputs)
{
    FramePlan plan;
    const HudRasterContent::Params& params = inputs.Content.Parameters;
    const RenderGraph::RGResourceDesc& targetDesc = frame.Graph().ResourceDesc(target.Id);
    if (params.TargetWidth == 0 || params.TargetHeight == 0 || targetDesc.Width != params.TargetWidth ||
        targetDesc.Height != params.TargetHeight || targetDesc.SampleCount != 1 ||
        targetDesc.Format != params.TargetFormat || !SupportsTargetFormat(targetDesc.Format))
        return plan;
    if (AnyCaretOrOutOfRange(inputs.Content.Primitives, inputs.Content.DrawOrder))
        return plan;
    if (!EnsurePipelines(params.DeviceGeneration))
        return plan;

    TextureDesc desc{};
    desc.width = params.TargetWidth;
    desc.height = params.TargetHeight;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(kCacheFormat);
    desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    desc.debugName = "UI HUD raster cache";
    bool fresh = false;
    const RenderGraph::RGTexture cache = frame.ImportPersistentTexture(m_PoolName.c_str(), desc, &fresh);
    if (!frame.PhysicalTexture(cache).IsValid())
        return plan;
    plan.Cache = cache;

    // A fresh physical holds nothing this cache wrote.
    if (fresh)
    {
        m_Content.reset();
        m_Key.reset();
    }
    const Key key{inputs.PrimitiveVersion, inputs.ClipVersion, inputs.TransformVersion, inputs.DrawOrderVersion,
                  params};
    if (m_Key == key)
    {
        plan.Shown = m_Content;
        return plan;
    }
    m_Key.reset();

    auto next = std::make_shared<const HudRasterContent>(inputs.Content);
    HudRasterContent::Change change;
    if (m_Content && !m_PartialBroken && m_ClearPipeline.IsValid())
        change = m_Content->ChangeTo(*next);
    if (change.Kind == HudRasterContent::ChangeKind::Same)
    {
        // The stores were rewritten with the bytes they held, or changed only
        // off the target: the cache already is this content's raster.
        InstallFill(next, key);
        plan.Shown = next;
        return plan;
    }

    // Until this fill's submission reports back, nothing is known about what
    // the texture holds.
    m_Content.reset();
    plan.Fill = true;
    plan.FillRecorded = std::make_shared<bool>(false);
    plan.Shown = next;
    plan.FillKey = key;
    if (change.Kind == HudRasterContent::ChangeKind::Partial)
    {
        const std::span<const RectInt> rects = change.Dirty.Rects();
        plan.DirtyRects.assign(rects.begin(), rects.end());
        plan.ZeroSource = DeclareZeroSource(frame);
    }
    return plan;
}

RenderGraph::RGTexture HudRasterCache::DeclareZeroSource(RenderGraph::RGFrame& frame) const
{
    TextureDesc desc{};
    desc.width = kZeroSourceSize;
    desc.height = kZeroSourceSize;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.sampleCount = 1;
    desc.format = static_cast<uint32_t>(kCacheFormat);
    desc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);
    desc.debugName = "UI HUD raster zero";
    const RenderGraph::RGTexture zero = frame.CreateTexture("UI HUD raster zero", desc);
    // A draw-less pass still runs its attachment clear.
    frame.AddPass(
        "UI HUD raster zero", static_cast<int32_t>(PassPhase::kUI),
        [zero](RenderGraph::RGPassBuilder& p) { p.AttachColor(0, zero, TransparentClearOps()); },
        [](RenderGraph::RGContext&) {});
    return zero;
}

void HudRasterCache::DeclareFill(RenderGraph::RGFrame& frame, RenderGraph::RGPassBuilder& pass,
                                 const FramePlan& plan)
{
    const bool partial = !plan.DirtyRects.empty();
    RenderGraph::RGAttachmentOps ops = TransparentClearOps();
    if (partial)
        ops.Load = RenderGraph::RGLoadOp::Load;
    pass.AttachColor(0, plan.Cache, ops);
    if (partial)
        pass.Read(plan.ZeroSource, RenderGraph::RGTextureRead::Sampled);
    else
        frame.MarkPersistentTextureInitialized(plan.Cache);
    pass.OnSubmitted([this, recorded = plan.FillRecorded, content = plan.Shown, key = plan.FillKey]
                     {
                         if (*recorded)
                             InstallFill(content, key);
                     });
}

void HudRasterCache::InstallFill(const std::shared_ptr<const HudRasterContent>& content, const Key& key)
{
    m_Content = content;
    m_Key = key;
}

bool HudRasterCache::RecordDirtyClear(RenderGraph::RGContext& ctx, const FramePlan& plan, SamplerHandle sampler,
                                      uint32_t width, uint32_t height)
{
    const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_ClearPipeline);
    const TextureHandle zeros = ctx.GetTexture(plan.ZeroSource);
    DescriptorSetHandle set{};
    if (pipeline.IsValid() && zeros.IsValid())
    {
        DescriptorSetDesc setDesc{};
        setDesc.layout = m_ClearLayout;
        setDesc.debugName = "UIHudRasterClear_Set";
        setDesc.transient = true;
        set = m_Device.CreateDescriptorSet(setDesc);
    }
    if (!set.IsValid())
    {
        m_PartialBroken = true;
        return false;
    }
    m_Device.UpdateCombinedImageSamplerBinding(set, 0, zeros, sampler);
    ctx.Cmd->SetPipeline(pipeline);
    ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    ctx.Cmd->BindDescriptorSet(0, set, pipeline);
    for (const RectInt& r : plan.DirtyRects)
    {
        SetScissor(*ctx.Cmd, r);
        ctx.Cmd->Draw(/*vertexCount=*/3u, /*instanceCount=*/1u, /*firstVertex=*/0u, /*firstInstance=*/0u);
    }
    return true;
}

void HudRasterCache::DeclareComposite(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target,
                                      const FramePlan& plan, SamplerHandle sampler)
{
    if (!plan.Cache.IsValid() || !plan.Shown)
        return;
    const RenderGraph::RGResourceDesc& targetDesc = frame.Graph().ResourceDesc(target.Id);
    const RectInt whole{0, 0, static_cast<int32_t>(targetDesc.Width), static_cast<int32_t>(targetDesc.Height)};
    // Outside the cover the cache is zero, and source-over of zero leaves the
    // target as it is, so those pixels need no fragment. A fill frame with an
    // empty cover still composites in full: the fill needs a consumer in the graph.
    std::vector<RectInt> rects;
    if (plan.Shown->IsBounded() && !(plan.Shown->Cover().Empty() && plan.Fill))
    {
        const std::span<const RectInt> cover = plan.Shown->Cover().Rects();
        rects.assign(cover.begin(), cover.end());
    }
    else
    {
        rects.push_back(whole);
    }
    if (rects.empty())
        return;

    const RenderGraph::RGTexture cache = plan.Cache;
    frame.AddPass(
        "UI Overlay raster composite", static_cast<int32_t>(PassPhase::kUI),
        [cache, target](RenderGraph::RGPassBuilder& p)
        {
            p.Read(cache, RenderGraph::RGTextureRead::Sampled);
            RenderGraph::RGAttachmentOps ops{};
            ops.Load = RenderGraph::RGLoadOp::Load;
            ops.Store = RenderGraph::RGStoreOp::Store;
            p.AttachColor(0, target, ops);
        },
        [this, cache, sampler, whole, rects = std::move(rects)](RenderGraph::RGContext& ctx)
        {
            const PipelineHandle pipeline = ctx.GetOrCreatePipelineVariant(m_CompositePipeline);
            const TextureHandle texture = ctx.GetTexture(cache);
            if (!pipeline.IsValid() || !texture.IsValid())
                return;
            DescriptorSetDesc setDesc{};
            setDesc.layout = m_CompositeLayout;
            setDesc.debugName = "UIHudRasterComposite_Set";
            setDesc.transient = true;
            const DescriptorSetHandle set = m_Device.CreateDescriptorSet(setDesc);
            if (!set.IsValid())
                return;
            m_Device.UpdateCombinedImageSamplerBinding(set, 0, texture, sampler);
            ctx.Cmd->SetPipeline(pipeline);
            ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(whole.Width), static_cast<float>(whole.Height));
            ctx.Cmd->BindDescriptorSet(0, set, pipeline);
            for (const RectInt& r : rects)
            {
                SetScissor(*ctx.Cmd, r);
                ctx.Cmd->Draw(/*vertexCount=*/3u, /*instanceCount=*/1u, /*firstVertex=*/0u, /*firstInstance=*/0u);
            }
        });
}

} // namespace UI
} // namespace GameEngine
