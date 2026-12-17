#include "MetalCommandEncoding.h"

#include "../MetalDevice.h"
#include "../MetalMappings.h"

#include "Logger/Logger.h"
#include "Platform/Environment.h"

#include <algorithm>
#include <cassert>

namespace GameEngine::Rendering
{

namespace
{
// A custom view (mip, layer or format selection) becomes a texture view that the device releases
// once the frame's GPU work completes.
MTL::Texture* ResolveAttachmentTexture(MetalDevice& device, TextureHandle handle, bool useView,
                                       const TextureViewDesc& viewDesc)
{
    MetalTexture* tex = device.GetMetalTexture(handle);
    if (tex == nullptr || tex->texture == nullptr)
        return nullptr;
    if (!useView)
        return tex->texture;
    const uint32_t levelCount = viewDesc.levelCount != 0 ? viewDesc.levelCount : 1;
    const uint32_t layerCount = viewDesc.layerCount != 0 ? viewDesc.layerCount : 1;
    const MTL::PixelFormat format =
        viewDesc.formatOverride != 0
            ? MetalMappings::ToMTLPixelFormat(static_cast<TextureFormat>(viewDesc.formatOverride))
            : tex->texture->pixelFormat();
    MTL::TextureType type = layerCount > 1 ? MTL::TextureType2DArray : MTL::TextureType2D;
    if (tex->sampleCount > 1)
        type = MTL::TextureType2DMultisample;
    MTL::Texture* view = device.GetOrCreateAttachmentView(handle, format, type, NS::Range(viewDesc.baseMip, levelCount),
                                                          NS::Range(viewDesc.baseLayer, layerCount));
    if (view != nullptr)
    {
        return view;
    }
    // A dropped attachment leaves its layer neither cleared nor written; reverse-Z reads that as
    // fully occluding. The usual cause is a texture created without PixelFormatView usage.
    Logger::Log::Warning("MetalCommandList: newTextureView failed (mip {}+{}, layer {}+{}, fmt {}); the attachment "
                         "is dropped. Create the texture with PixelFormatView usage.",
                         viewDesc.baseMip, levelCount, viewDesc.baseLayer, layerCount, static_cast<int>(format));
    return nullptr;
}

MTL::StoreAction ResolvingStoreAction(MTL::StoreAction store)
{
    return store == MTL::StoreActionStore ? MTL::StoreActionStoreAndMultisampleResolve
                                          : MTL::StoreActionMultisampleResolve;
}

MTL::MultisampleDepthResolveFilter ToDepthResolveFilter(RenderPassDesc::ResolveMode mode)
{
    switch (mode)
    {
    case RenderPassDesc::ResolveMode::Min:
        return MTL::MultisampleDepthResolveFilterMin;
    case RenderPassDesc::ResolveMode::Max:
        return MTL::MultisampleDepthResolveFilterMax;
    case RenderPassDesc::ResolveMode::SampleZero:
    case RenderPassDesc::ResolveMode::Average:
    default:
        return MTL::MultisampleDepthResolveFilterSample0;
    }
}

void ConfigureColorAttachments(MetalDevice& device, const RenderPassDesc& desc,
                               MTL::RenderPassColorAttachmentDescriptorArray* colors, MetalPassTargets& targets)
{
    for (uint32_t i = 0; i < desc.colorTargetCount && i < 8; ++i)
    {
        MTL::Texture* texture =
            ResolveAttachmentTexture(device, desc.colorTargets[i], desc.useColorView[i], desc.colorViewDesc[i]);
        MetalTexture* tex = device.GetMetalTexture(desc.colorTargets[i]);
        if (texture == nullptr || tex == nullptr)
            continue;
        MTL::RenderPassColorAttachmentDescriptor* att = colors->object(i);
        att->setTexture(texture);
        const RenderPassDesc::LoadOp loadOp = desc.clearColor[i] ? RenderPassDesc::LoadOp::Clear : desc.colorLoadOp[i];
        att->setLoadAction(MetalMappings::ToMTLLoadAction(loadOp));
        att->setClearColor(MTL::ClearColor(desc.clearColorValue[i].r, desc.clearColorValue[i].g,
                                           desc.clearColorValue[i].b, desc.clearColorValue[i].a));
        MTL::StoreAction store = MetalMappings::ToMTLStoreAction(desc.colorStoreOp[i]);
        if (desc.resolveColorTargets[i].IsValid())
        {
            if (MTL::Texture* resolve = ResolveAttachmentTexture(device, desc.resolveColorTargets[i],
                                                                 desc.useColorResolveView[i],
                                                                 desc.colorResolveViewDesc[i]))
            {
                att->setResolveTexture(resolve);
                store = ResolvingStoreAction(store);
            }
        }
        att->setStoreAction(store);

        targets.Width = std::max(targets.Width, std::max(1u, tex->width >> desc.colorViewDesc[i].baseMip));
        targets.Height = std::max(targets.Height, std::max(1u, tex->height >> desc.colorViewDesc[i].baseMip));
        const uint32_t formatOverride = desc.useColorView[i] ? desc.colorViewDesc[i].formatOverride : 0u;
        targets.FormatKey.ColorFormats[i] =
            formatOverride != 0 ? static_cast<TextureFormat>(formatOverride) : tex->format;
        targets.FormatKey.ColorCount = static_cast<uint8_t>(i + 1);
        targets.FormatKey.RasterizationSamples = static_cast<uint8_t>(std::max(1u, tex->sampleCount));
    }
}

void ConfigureDepthAttachment(MetalDevice& device, const RenderPassDesc& desc,
                              MTL::RenderPassDepthAttachmentDescriptor* att,
                              MTL::RenderPassStencilAttachmentDescriptor* stencil, MetalPassTargets& targets)
{
    MTL::Texture* depthTexture = ResolveAttachmentTexture(device, desc.depthTarget, desc.useDepthView, desc.depthViewDesc);
    MetalTexture* depth = device.GetMetalTexture(desc.depthTarget);
    if (depthTexture == nullptr || depth == nullptr)
    {
        Logger::Log::Warning("MetalCommandList: depth attachment dropped (useView={} baseLayer={}); the pass will "
                             "neither clear nor write its depth target",
                             desc.useDepthView, desc.depthViewDesc.baseLayer);
        return;
    }
    att->setTexture(depthTexture);
    // Vulkan parity: a read-only depth pass always loads.
    const RenderPassDesc::LoadOp loadOp =
        desc.depthReadOnly ? RenderPassDesc::LoadOp::Load
                           : (desc.clearDepth ? RenderPassDesc::LoadOp::Clear : desc.depthLoadOp);
    att->setLoadAction(MetalMappings::ToMTLLoadAction(loadOp));
    att->setClearDepth(static_cast<double>(desc.clearDepthValue));
    MTL::StoreAction store = MetalMappings::ToMTLStoreAction(desc.depthStoreOp);
    if (desc.resolveDepthTarget.IsValid())
    {
        if (MTL::Texture* resolve = ResolveAttachmentTexture(device, desc.resolveDepthTarget,
                                                             desc.useDepthResolveView, desc.depthResolveViewDesc))
        {
            att->setResolveTexture(resolve);
            store = ResolvingStoreAction(store);
            att->setDepthResolveFilter(ToDepthResolveFilter(
                desc.useDepthResolveMode ? desc.depthResolveMode : RenderPassDesc::ResolveMode::SampleZero));
        }
    }
    att->setStoreAction(store);

    // A combined depth-stencil format needs the stencil attachment too, or Metal rejects the pass.
    if (MetalMappings::IsCombinedDepthStencil(depthTexture->pixelFormat()))
    {
        stencil->setTexture(depthTexture);
        const RenderPassDesc::LoadOp stencilLoad = desc.clearStencil ? RenderPassDesc::LoadOp::Clear : desc.stencilLoadOp;
        stencil->setLoadAction(MetalMappings::ToMTLLoadAction(stencilLoad));
        stencil->setStoreAction(MetalMappings::ToMTLStoreAction(desc.stencilStoreOp));
        stencil->setClearStencil(desc.clearStencilValue);
    }

    targets.Width = std::max(targets.Width, depth->width);
    targets.Height = std::max(targets.Height, depth->height);
    targets.HasDepth = true;
    targets.DepthReadOnly = desc.depthReadOnly;
    targets.FormatKey.DepthFormat = depth->format;
    targets.FormatKey.RasterizationSamples = static_cast<uint8_t>(std::max(1u, depth->sampleCount));
}
} // namespace

MetalPassTargets ConfigureRenderPassAttachments(MetalDevice& device, const RenderPassDesc& desc,
                                                MTL::RenderPassColorAttachmentDescriptorArray* colors,
                                                MTL::RenderPassDepthAttachmentDescriptor* depth,
                                                MTL::RenderPassStencilAttachmentDescriptor* stencil)
{
    MetalPassTargets targets;
    ConfigureColorAttachments(device, desc, colors, targets);
    if (desc.depthTarget.IsValid())
        ConfigureDepthAttachment(device, desc, depth, stencil, targets);
    return targets;
}

MTL::DepthStencilState* SelectDepthStencilState(MetalDevice& device, const MetalPipeline& pipeline,
                                                const MetalPassTargets& targets)
{
    if (pipeline.depthStencilState == nullptr || !targets.HasDepth)
        return nullptr;
    // GE_METAL_FORCE_DEPTH_ALWAYS=1 separates "a draw makes no fragments" from "the depth test
    // rejects them".
    static const bool kForceAlways = Platform::EnvironmentSwitchEnabled("GE_METAL_FORCE_DEPTH_ALWAYS", false);
    if (kForceAlways)
        return device.GetDebugAlwaysDepthState();
    if (targets.DepthReadOnly)
        return device.GetReadOnlyDepthState(pipeline.depthCompare);
    return pipeline.depthStencilState;
}

void ResetDynamicRasterFromPipeline(MetalDynamicRasterState& state, const MetalPipeline* pipeline)
{
    state.Overridden = false;
    state.NeedsApply = false;
    if (pipeline == nullptr)
    {
        state.CullMode = MTL::CullModeNone;
        state.Winding = MTL::WindingCounterClockwise;
        state.DepthClipMode = MTL::DepthClipModeClip;
        state.DepthBiasEnable = false;
        state.DepthBiasConstant = 0.0f;
        state.DepthBiasSlope = 0.0f;
        state.DepthBiasClamp = 0.0f;
        state.DepthTestEnable = false;
        state.DepthWriteEnable = false;
        state.DepthCompare = MTL::CompareFunctionAlways;
        return;
    }
    state.CullMode = pipeline->cullMode;
    state.Winding = pipeline->winding;
    state.DepthClipMode = pipeline->depthClipMode;
    state.DepthBiasEnable = pipeline->depthBiasEnable;
    state.DepthBiasConstant = pipeline->depthBiasConstant;
    state.DepthBiasSlope = pipeline->depthBiasSlope;
    state.DepthBiasClamp = pipeline->depthBiasClamp;
    state.DepthTestEnable = pipeline->depthTestEnable;
    state.DepthWriteEnable = pipeline->depthWriteEnable;
    state.DepthCompare = pipeline->depthCompare;
}

MTL::DepthStencilState* SelectDynamicDepthStencilState(MetalDevice& device, const MetalDynamicRasterState& state,
                                                       const MetalPipeline& pipeline,
                                                       const MetalPassTargets& targets)
{
    if (!targets.HasDepth)
        return nullptr;
    if (!state.Overridden)
        return SelectDepthStencilState(device, pipeline, targets);
    static const bool kForceAlways = Platform::EnvironmentSwitchEnabled("GE_METAL_FORCE_DEPTH_ALWAYS", false);
    if (kForceAlways)
        return device.GetDebugAlwaysDepthState();
    return device.GetDepthStencilState(state.DepthTestEnable,
                                       targets.DepthReadOnly ? false : state.DepthWriteEnable,
                                       state.DepthCompare);
}

MTL::Size ComputeThreadsPerThreadgroup(const MetalPipeline& pipeline)
{
    if (pipeline.localSizeX == 0)
        return MTL::Size(pipeline.computePipeline->threadExecutionWidth(), 1, 1);
    return MTL::Size(pipeline.localSizeX, std::max(1u, pipeline.localSizeY), std::max(1u, pipeline.localSizeZ));
}

bool FindPushRangeOffset(const MetalPipeline& pipeline, const char* name, uint32_t& outOffset)
{
    for (const MetalPipeline::PushRange& range : pipeline.pushRanges)
    {
        if (range.name == name)
        {
            outOffset = range.offset;
            return true;
        }
    }
    static bool s_LoggedMiss = false;
    if (!s_LoggedMiss)
    {
        Logger::Log::Warning("MetalCommandList: push constant range '{}' not found on pipeline '{}' ({} ranges)", name,
                             pipeline.debugName, pipeline.pushRanges.size());
        s_LoggedMiss = true;
    }
    return false;
}

void ValidateSetAgainstPipeline(uint32_t setIndex, const MetalDescriptorSet& ds, const MetalPipeline& pipeline)
{
    static const bool kValidate = Platform::EnvironmentSwitchEnabled("GE_METAL_VALIDATE_BINDINGS", false);
    if (!kValidate || setIndex >= pipeline.setLayouts.size())
        return;
    // A set made from the desc the pipeline was translated with points at the same shared layout.
    const MetalArgumentBufferLayout* expected = pipeline.setLayouts[setIndex];
    if (ds.layout == expected)
        return;
    for (const MetalArgumentSlot& want : expected->Slots)
    {
        const MetalArgumentSlot* have = ds.layout->FindBinding(want.Binding);
        if (have == nullptr)
        {
            Logger::Log::Error("MetalBindingValidate: pipeline '{}' set {} expects binding {} (type {}) but the bound "
                               "set '{}' does not contain it",
                               pipeline.debugName, setIndex, want.Binding, static_cast<int>(want.Type), ds.debugName);
            continue;
        }
        if (have->BufferId != want.BufferId || have->TextureId != want.TextureId || have->SamplerId != want.SamplerId ||
            have->AccelerationStructureId != want.AccelerationStructureId || have->Count != want.Count ||
            have->Type != want.Type)
        {
            Logger::Log::Error("MetalBindingValidate: pipeline '{}' set {} binding {}: shader expects ids buf={} tex={} "
                               "smp={} as={} n={} type={} but set '{}' wrote buf={} tex={} smp={} as={} n={} type={}",
                               pipeline.debugName, setIndex, want.Binding, want.BufferId, want.TextureId,
                               want.SamplerId, want.AccelerationStructureId, want.Count, static_cast<int>(want.Type),
                               ds.debugName, have->BufferId, have->TextureId, have->SamplerId,
                               have->AccelerationStructureId, have->Count, static_cast<int>(have->Type));
        }
    }
}

void AssertSetDeclaresShaderWrites(uint32_t setIndex, const MetalDescriptorSet& ds, const MetalPipeline& pipeline)
{
#ifndef NDEBUG
    for (const MetalWrittenBinding& written : pipeline.writtenStorage)
    {
        const MetalArgumentSlot* slot = written.Set == setIndex ? ds.layout->FindBinding(written.Binding) : nullptr;
        const bool storage = slot != nullptr &&
                             (slot->Type == DescriptorType::StorageBuffer || slot->Type == DescriptorType::StorageImage);
        if (storage && !slot->Writable)
        {
            Logger::Log::Error("MetalBindingValidate: pipeline '{}' writes set {} binding {}, but set '{}' declares it "
                               "read-only. Clear the read-only flag of the binding in the set layout.",
                               pipeline.debugName, setIndex, written.Binding, ds.debugName);
            assert(false && "a set declares read-only a storage binding that the pipeline's shader writes");
        }
    }
#else
    (void)setIndex;
    (void)ds;
    (void)pipeline;
#endif
}

const char* FindIndirectCountDrawError(const MetalBuffer* records, const MetalBuffer* count,
                                       const MTL::Buffer* indices, uint32_t maxDrawCount, uint32_t stride,
                                       size_t recordsOffset, size_t countOffset)
{
    if (records == nullptr || records->buffer == nullptr || count == nullptr || count->buffer == nullptr)
        return "record or count buffer is not a live buffer";
    if (indices == nullptr)
        return "no index buffer bound";
    if ((records->usage & BufferUsage::Indirect) == BufferUsage::None ||
        (count->usage & BufferUsage::Indirect) == BufferUsage::None)
        return "record and count buffers must be created with BufferUsage::Indirect";
    if (stride < kMetalDrawRecordBytes || stride % sizeof(uint32_t) != 0 || recordsOffset % sizeof(uint32_t) != 0 ||
        countOffset % sizeof(uint32_t) != 0)
        return "stride must be at least 20 bytes, and stride and offsets multiples of 4";
    const size_t recordsEnd = recordsOffset + static_cast<size_t>(maxDrawCount - 1) * stride + kMetalDrawRecordBytes;
    if (recordsEnd > records->size || countOffset + sizeof(uint32_t) > count->size)
        return "maxDrawCount records or the count lie outside their buffers";
    return nullptr;
}

} // namespace GameEngine::Rendering
