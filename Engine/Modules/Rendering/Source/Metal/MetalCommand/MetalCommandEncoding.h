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
                                       const MetalBuffer* indices, uint32_t maxDrawCount, uint32_t stride,
                                       size_t recordsOffset, size_t countOffset);

/// Metal returns command buffers, encoders, pass descriptors and strings autoreleased, and an
/// encoder keeps its command buffer alive. A recording thread can have no pool that drains, so a
/// call that receives such an object holds this pool for its scope.
inline NS::SharedPtr<NS::AutoreleasePool> MakeCallAutoreleasePool()
{
    return NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
}

} // namespace GameEngine::Rendering
