#pragma once

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <Metal/Metal.hpp>

#include <cstdint>

namespace GameEngine::Rendering
{

class MetalDevice;
struct MetalBuffer;
struct MetalDescriptorSet;
struct MetalPipeline;

/// What a command list keeps about the render pass it opened.
struct MetalPassTargets
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    bool HasDepth = false;
    bool DepthReadOnly = false;
    /// Attachment formats. A pipeline specialized for other formats is not applied in the pass.
    PipelineFormatKey FormatKey{};
};

/// Tracked encoder-side raster and depth state for dynamic overrides between SetPipeline calls.
struct MetalDynamicRasterState
{
    MTL::CullMode CullMode = MTL::CullModeNone;
    MTL::Winding Winding = MTL::WindingCounterClockwise;
    MTL::DepthClipMode DepthClipMode = MTL::DepthClipModeClip;
    bool DepthBiasEnable = false;
    float DepthBiasConstant = 0.0f;
    float DepthBiasSlope = 0.0f;
    float DepthBiasClamp = 0.0f;
    bool DepthTestEnable = false;
    bool DepthWriteEnable = false;
    MTL::CompareFunction DepthCompare = MTL::CompareFunctionAlways;
    bool Overridden = false;
    bool NeedsApply = false;
};

void ResetDynamicRasterFromPipeline(MetalDynamicRasterState& state, const MetalPipeline* pipeline);

MTL::DepthStencilState* SelectDynamicDepthStencilState(MetalDevice& device, const MetalDynamicRasterState& state,
                                                       const MetalPipeline& pipeline,
                                                       const MetalPassTargets& targets);

template <typename RenderEncoderT>
inline void ApplyDynamicRasterToEncoder(RenderEncoderT* encoder, MetalDevice& device,
                                        const MetalDynamicRasterState& state, const MetalPipeline& pipeline,
                                        MTL::TriangleFillMode fillMode, const MetalPassTargets& targets)
{
    if (MTL::DepthStencilState* depthState = SelectDynamicDepthStencilState(device, state, pipeline, targets))
    {
        encoder->setDepthStencilState(depthState);
    }
    encoder->setCullMode(state.CullMode);
    encoder->setFrontFacingWinding(state.Winding);
    encoder->setTriangleFillMode(fillMode);
    encoder->setDepthClipMode(state.DepthClipMode);
    if (state.DepthBiasEnable)
    {
        encoder->setDepthBias(state.DepthBiasConstant, state.DepthBiasSlope, state.DepthBiasClamp);
    }
    else
    {
        encoder->setDepthBias(0.0f, 0.0f, 0.0f);
    }
}

/// Bytes of one draw record: VkDrawIndexedIndirectCommand, which is also
/// MTLDrawIndexedPrimitivesIndirectArguments.
inline constexpr uint32_t kMetalDrawRecordBytes = 5 * sizeof(uint32_t);

/// Fills the color, depth and stencil attachments from `desc`. MTLRenderPassDescriptor and
/// MTL4RenderPassDescriptor share these attachment types. A custom attachment view becomes a
/// texture view that the device releases with the frame. A target that does not resolve is dropped.
MetalPassTargets ConfigureRenderPassAttachments(MetalDevice& device, const RenderPassDesc& desc,
                                                MTL::RenderPassColorAttachmentDescriptorArray* colors,
                                                MTL::RenderPassDepthAttachmentDescriptor* depth,
                                                MTL::RenderPassStencilAttachmentDescriptor* stencil);

/// The depth-stencil state that `pipeline` binds in a pass with `targets`, or null when the pass has
/// no depth attachment: a depth-writing state there is a Metal validation error. A read-only depth
/// pass forces writes off.
MTL::DepthStencilState* SelectDepthStencilState(MetalDevice& device, const MetalPipeline& pipeline,
                                                const MetalPassTargets& targets);

/// Threads per threadgroup of a compute dispatch: the SPIR-V workgroup size, or one row of the
/// execution width for a hand-written kernel without one.
MTL::Size ComputeThreadsPerThreadgroup(const MetalPipeline& pipeline);

/// The byte offset of the push constant range named `name`. False, with one log, when the pipeline
/// has no such range.
bool FindPushRangeOffset(const MetalPipeline& pipeline, const char* name, uint32_t& outOffset);

/// GE_METAL_VALIDATE_BINDINGS=1: logs where the slots of the bound set differ from the layout that
/// the pipeline was translated against.
void ValidateSetAgainstPipeline(uint32_t setIndex, const MetalDescriptorSet& set, const MetalPipeline& pipeline);

/// Debug builds: asserts that the set declares writable each storage binding that the pipeline writes.
void AssertSetDeclaresShaderWrites(uint32_t setIndex, const MetalDescriptorSet& set, const MetalPipeline& pipeline);

/// The Vulkan valid-usage rules of vkCmdDrawIndexedIndirectCount that keep the translate kernel's
/// reads inside the caller's buffers. Returns why the draw is invalid, or null.
const char* FindIndirectCountDrawError(const MetalBuffer* records, const MetalBuffer* count,
                                       const MTL::Buffer* indices, uint32_t maxDrawCount, uint32_t stride,
                                       size_t recordsOffset, size_t countOffset);

/// Metal returns command buffers, encoders, pass descriptors and strings autoreleased, and an
/// encoder keeps its command buffer alive. A recording thread can have no pool that drains, so a
/// call that receives such an object holds this pool for its scope.
inline NS::SharedPtr<NS::AutoreleasePool> MakeCallAutoreleasePool()
{
    return NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
}

} // namespace GameEngine::Rendering
