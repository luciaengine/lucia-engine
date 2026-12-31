#pragma once

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/QueryPool.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Types/Types.h"

#include "../MetalIndirectCount/MetalIndirectCountEncoder.h"
#include "MetalCommandEncoding.h"
#include "../MetalQueryPool.h"
#include "../MetalEncoderTimestamps.h"

#include <Metal/Metal.hpp>

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine
{
namespace Rendering
{

class MetalDevice;
struct MetalTexture;
struct MetalDescriptorSet;
struct MetalPipeline;

// Metal command list. Metal records through per-domain encoders (render /
// blit / compute) that must be ended before switching domains, so this class
// is a small encoder state machine: the active encoder is opened lazily on
// first use and closed when the domain changes or recording ends.
class MetalCommandList : public CommandList
{
  public:
    MetalCommandList(MetalDevice& device, IDevice::QueueType queue);
    ~MetalCommandList() override;

    void Begin() override;
    void End() override;
    bool EncodeTimelineWait(IDevice::GpuSyncToken token) override;
    bool EncodeTimelineSignal(IDevice::GpuSyncToken token) override;

    void SetPipeline(PipelineHandle pipeline) override;
    void SetVertexBuffer(BufferHandle buffer, uint32_t slot = 0) override;
    void SetIndexBuffer(BufferHandle buffer, IndexType indexType = IndexType::Uint16) override;
    void SetConstants(uint32_t slot, size_t size, const void* data) override;
    void SetConstants(uint32_t slot, uint32_t offset, size_t size, const void* data) override;
    bool SetPushConstantsByName(const char* rangeName, const void* data, size_t size, uint32_t offset = 0) override;
    bool SetPushConstantsById(uint32_t rangeId, const void* data, size_t size, uint32_t offset = 0) override;

    void BindDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet, PipelineHandle pipeline) override;

    void Draw(uint32_t vertexCount, uint32_t instanceCount = 1) override;
    void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) override;
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount = 1) override;
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) override;
    void DrawMeshTasks(uint32_t taskCount) override;
    void DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes) override;
    void DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer, uint32_t maxDrawCount,
                                  uint32_t stride, size_t commandBufferOffset = 0, size_t countBufferOffset = 0) override;

    void DrawIndexedIndirectWithConstantCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                              uint32_t drawCount, uint32_t stride,
                                              size_t commandBufferOffset) override;

    void Dispatch(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes = 0) override;

    void CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset = 0, size_t dstOffset = 0) override;
    void CopyTexture(TextureHandle src, TextureHandle dst) override;
    void CopyTextureLayer(TextureHandle src, uint32_t srcLayer, TextureHandle dst, uint32_t dstLayer) override;
    bool CopyTextureRegions(TextureHandle src, TextureHandle dst,
                            std::span<const TextureRegionCopy> regions) override;
    void FillBuffer(BufferHandle dst, size_t offset, size_t size, uint32_t value) override;
    void CopyTextureToBuffer(TextureHandle srcTexture, BufferHandle dstBuffer, uint32_t width, uint32_t height,
                             uint32_t SrcX = 0, uint32_t SrcY = 0, size_t DstOffsetBytes = 0,
                             size_t dstRowPitchBytes = 0) override;
    void CopyTextureSubresourceToBuffer(TextureHandle srcTexture, uint32_t mip, uint32_t layer, BufferHandle dstBuffer,
                                        uint32_t width, uint32_t height, uint32_t SrcX = 0, uint32_t SrcY = 0,
                                        size_t DstOffsetBytes = 0, size_t dstRowPitchBytes = 0, uint32_t depth = 1,
                                        size_t dstSlicePitchBytes = 0) override;
    void ClearColorImageSubresource(TextureHandle texture, uint32_t mip, uint32_t layer, const ColorLinear& color) override;
    void CopyBufferToTextureSubresource(BufferHandle srcBuffer, TextureHandle dstTexture, uint32_t mip, uint32_t layer,
                                        uint32_t width, uint32_t height, size_t srcOffsetBytes = 0,
                                        size_t srcRowPitchBytes = 0, uint32_t depth = 1,
                                        size_t srcSlicePitchBytes = 0, uint32_t dstX = 0, uint32_t dstY = 0,
                                        ResourceState currentState = ResourceState::Undefined) override;
    void BlitImageMip(TextureHandle texture, uint32_t srcMip, uint32_t dstMip, uint32_t layer = 0) override;

    void BeginRenderPass(const RenderPassDesc& desc) override;
    void EndRenderPass() override;

    void SetViewport(float x, float y, float width, float height) override;
    void SetScissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height) override;
    void SetDepthBounds(float minDepth, float maxDepth) override;
    void SetCullMode(CullModeFlags cullMode) override;
    void SetFrontFace(FrontFace frontFace) override;
    void SetDepthBiasEnable(bool enable) override;
    void SetDepthBias(float constantFactor, float clamp, float slopeFactor) override;
    void SetDepthClampEnable(bool enable) override;
    void SetDepthTestEnable(bool enable) override;
    void SetDepthWriteEnable(bool enable) override;
    void SetDepthCompareOp(CompareOp compareOp) override;
    void SetPrimitiveTopology(PrimitiveTopology topology) override;

    // Metal tracks hazards automatically for tracked resources; engine
    // barriers are recorded as encoder-boundary hints only.
    void Barrier(const ResourceBarrier& barrier) override;
    void BarrierBatch(const std::vector<ResourceBarrier>& barriers) override;

    void BeginEvent(const char* name) override;
    void EndEvent() override;
    void SetMarker(const char* name) override;

    void GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight) override;

    // Opens (or returns) this command buffer's acceleration-structure encoder,
    // ending any other open encoder first. Used by MetalAccelerationStructures
    // to record BLAS/TLAS builds; that encoder boundary is also what orders
    // builds against prior GPU work (Metal tracks the hazards itself).
    MTL::AccelerationStructureCommandEncoder* EnsureAccelerationStructureEncoder();

    // Ends every open encoder and returns the command buffer, for a framework that encodes its own
    // passes into it (MetalFX). Commands recorded after the call open new encoders. Null when the list
    // is not recording.
    MTL::CommandBuffer* CommandBufferForExternalEncoding();

    // Ends open encoders and hands the uncommitted command buffer (+1) to the
    // caller. The submit queue owns commit and submission-level waits.
    // Returns nullptr if nothing was recorded.
    MTL::CommandBuffer* Detach();
    bool IsRecording() const { return m_IsRecording; }
    IDevice::QueueType GetQueueType() const { return m_Queue; }

    // Timestamp aliasing (see MetalQueryPool): binds the query to the encoder
    // boundary sample that matches the span end it marks — a span's begin to
    // the start of the encoder that carries the bracketed work, its end to that
    // encoder's end.
    void RecordTimestampQuery(MetalQueryPool& pool, uint32_t queryIndex, TimestampPoint point);
    // Set the active render encoder's visibility-result mode for occlusion
    // queries. `mode` is an MTL::VisibilityResultMode; `offsetBytes` indexes the
    // pass's attached visibility-result buffer. No-op outside a render pass.
    void SetVisibilityResultMode(uint32_t mode, uint64_t offsetBytes);

#if GE_DEBUG_INSTRUMENTATION
    // Resident-map probes that the descriptor set binds of this list made since its creation.
    uint64_t DebugGetResidentLookupCount() const { return m_ResidentLookupCount; }
    // Updates of the GPU-driven fence, and waits on it at the open of a compute encoder, since the list's creation.
    uint64_t DebugGetGpuDrivenFenceUpdateCount() const { return m_GpuDrivenFenceUpdateCount; }
    uint64_t DebugGetComputeGpuDrivenFenceWaitCount() const { return m_ComputeGpuDrivenFenceWaitCount; }
    uint64_t DebugGetIndirectCountTranslationCount() const { return m_IndirectCount.DebugGetTranslationCount(); }
    uint64_t DebugGetIndirectCountDirectDrawCallCount() const { return m_IndirectCount.DebugGetDirectDrawCallCount(); }
#endif

  private:
    void RecordIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride,
                               size_t commandBufferOffset);
    friend struct MetalCommandListTestAccess;

    // Reserved Metal buffer index for engine push constants. Matches the
    // SPIRV-Cross MSL default the milestone-3 translator will pin.
    static constexpr uint32_t kPushConstantBufferIndex = 30;
    static constexpr uint32_t kMaxPushConstantBytes = 128;

    void EndActiveEncoders();
    // An event (a render-graph pass) never shares a compute encoder with another event: each compute encoder holds
    // one event's dispatches and carries its name, so a GPU trace and the encoder's timestamp samples time that event alone.
    void EndComputeEncoderAtEventBoundary();
    void EndRenderEncoder();
    // A blit that writes `destination` may rewrite draw records or counts.
    void InvalidateIndirectCountTranslationIfWritten(const MetalBuffer* destination);
    MTL::BlitCommandEncoder* EnsureBlitEncoder();
    MTL::ComputeCommandEncoder* EnsureComputeEncoder();
    // Returns the Metal texture of the attachment. With useView, returns a view of the format, mips and layers
    // in viewDesc, which the device keeps with the texture (GetOrCreateAttachmentView). Returns null on failure.
    // A level or layer count of 0 gives 1, not "all remaining" as TextureViewDesc states.
    MTL::Texture* ResolveAttachmentTexture(TextureHandle handle, bool useView, const TextureViewDesc& viewDesc);
    // ClearColorImageSubresource for a texture without render-target usage.
    void ClearColorImageSubresourceByBlit(const MetalTexture& tex, uint32_t mip, uint32_t layer,
                                          const ColorLinear& color);
    void ApplyRenderState();
    void ApplyPushConstants();
    void BindDirectDescriptorSet(uint32_t setIndex, MetalDescriptorSet& descriptors, const MetalPipeline& pipeline);
    void BindMeshDescriptorSet(uint32_t setIndex, const MetalDescriptorSet& descriptors);
    void BindObjectDescriptorSet(uint32_t setIndex, const MetalDescriptorSet& descriptors);
    void CollectDescriptorResidents(const MetalDescriptorSet& descriptors,
                                    FastHashMap<MTL::Resource*, MTL::ResourceUsage>& cache);
    std::array<uint32_t, 31> m_DirectBufferSizes{};
    // Vertex-stage sizes, indexed by the compact vertex buffer table that ComputeMetalDirectBindings assigns.
    std::array<uint32_t, 31> m_DirectVertexBufferSizes{};

    // Claims start/end boundary samples for a new encoder. False when profiling is inactive or the
    // slice budget is exhausted (the encoder is then created without samples).
    bool TryBeginEncoderSamples(bool splitStages, MTL::CounterSampleBuffer*& outBuffer,
                                MetalQueryPool::EncoderSampleSlots& outSlots);

    MetalDevice& m_Device;
    IDevice::QueueType m_Queue;

    // A method that makes an autoreleased object releases it in a scoped pool before it returns, also outside a
    // frame. The owned (+1) references below keep the command buffer and the open encoder from one call to the next.
    MTL::CommandBuffer* m_CommandBuffer = nullptr; // owned (+1) while recording
    MTL::RenderCommandEncoder* m_RenderEncoder = nullptr;   // owned (+1)
    MTL::BlitCommandEncoder* m_BlitEncoder = nullptr;       // owned (+1)
    MTL::ComputeCommandEncoder* m_ComputeEncoder = nullptr; // owned (+1)
    MTL::AccelerationStructureCommandEncoder* m_AccelerationStructureEncoder = nullptr; // owned (+1)

    bool m_IsRecording = false;
    bool m_InRenderPass = false;

    PipelineHandle m_CurrentPipelineHandle{};
    // Render pipeline whose full state (PSO + DSS + cull/winding/fill/bias) is
    // currently applied to the active render encoder. Reset per encoder so a
    // fresh (stateless) encoder always re-applies; lets ApplyRenderState skip
    // the ~6 redundant Metal calls when the same PSO is re-set within a pass.
    PipelineHandle m_AppliedRenderPipeline{};
    bool m_AppliedMeshPipeline = false;
    bool m_AppliedObjectPipeline = false;
    bool m_MeshDeviceAddressesDeclared = false;
    bool m_ObjectDeviceAddressesDeclared = false;
    // What draws read from the bound pipeline, copied at SetPipeline, so that a draw does not
    // look the pipeline up again.
    MTL::PrimitiveType m_PrimitiveType = MTL::PrimitiveTypeTriangle;
    MetalDynamicRasterState m_DynamicRaster{};
    bool m_IsMeshPipeline = false;
    bool m_FragmentSamplesTextures = false;
    bool m_UsesPaddedCountedDraws = false;
    MTL::Size m_MeshThreads = MTL::Size::Make(1, 1, 1);
    MTL::Size m_ObjectThreads = MTL::Size::Make(1, 1, 1);
    BufferHandle m_IndexBuffer{};
    // Taken at SetIndexBuffer. A destroyed buffer releases its Metal object only when its frame
    // slot is recycled, so the object stays valid for a recording that ends within the frames in flight.
    MTL::Buffer* m_IndexMtlBuffer = nullptr;
    MTL::IndexType m_IndexType = MTL::IndexTypeUInt16;

    // Vulkan vertex binds persist across render-pass boundaries; Metal encoder
    // state does not. Track binds command-list-wide and reapply per encoder.
    std::array<BufferHandle, VertexBinding::Count> m_VertexBuffers{};

    std::array<uint8_t, kMaxPushConstantBytes> m_PushConstantData{};
    uint32_t m_PushConstantDirtyBytes = 0;

    // Value of RenderPassDesc::mayDrawIndirectCount for the open render pass.
    bool m_PassMayDrawIndirectCount = false;
    // Size, depth and attachment formats of the open pass. The formats gate sticky pipeline reapply
    // (Metal validates formats at bind time, Vulkan only at draw time).
    MetalPassTargets m_PassTargets;

    // Active BeginEvent name — applied as the label of encoders opened inside
    // the event so GPU fault attribution names the render-graph pass.
    std::string m_CurrentDebugEventName;

    MetalEncoderTimestamps m_Timestamps;

    // Per-encoder binding dedup. Residency declarations and argument-buffer
    // binds persist for the encoder's lifetime, so repeating them per draw is
    // pure overhead (Metal guidance: declare residency once per encoder, in
    // batches). Reset whenever a new encoder opens.
    void ResetEncoderBindingState();
    static constexpr uint32_t kMaxDescriptorSets = 8;
    // The argument table bound at each set index of the open encoder. Transient
    // sets share their frame's arena pages, so a table is its buffer and offset.
    // ResidentsVersion is the stamp of the residents that the encoder declared for the table.
    struct BoundArgumentTable
    {
        MTL::Buffer* Buffer = nullptr;
        size_t Offset = 0;
        uint64_t ResidentsVersion = 0;
        DescriptorSetHandle Handle{};
    };
    std::array<BoundArgumentTable, kMaxDescriptorSets> m_EncoderBoundSets{};
    std::array<BoundArgumentTable, kMaxDescriptorSets> m_EncoderMeshBoundSets{};
    std::array<BoundArgumentTable, kMaxDescriptorSets> m_EncoderObjectBoundSets{};
    // The usage that the open encoder declares for each resource. A new encoder clears the map, and the
    // map keeps its storage. A bind allocates only when an encoder holds more residents than any before.
    FastHashMap<MTL::Resource*, MTL::ResourceUsage> m_EncoderResidents;
    FastHashMap<MTL::Resource*, MTL::ResourceUsage> m_EncoderMeshResidents;
    FastHashMap<MTL::Resource*, MTL::ResourceUsage> m_EncoderObjectResidents;
    std::vector<MTL::Resource*> m_ScratchReadResidents;
    std::vector<MTL::Resource*> m_ScratchWriteResidents;
#if GE_DEBUG_INSTRUMENTATION
    // One list records on one thread at a time, so the count is a plain field.
    uint64_t m_ResidentLookupCount = 0;
    uint64_t m_GpuDrivenFenceUpdateCount = 0;
    uint64_t m_ComputeGpuDrivenFenceWaitCount = 0;
#endif

    // Residency-set path (MetalDevice::UsesResidencySet): no encoder declares the device-address buffers, so the
    // device fence orders a compute write to one before a later read through its address. True once a compute
    // encoder updated the fence in this command buffer; later render and compute encoders then wait on it.
    bool m_GpuDrivenFenceSignaled = false;
    // The open compute encoder bound a device-address buffer as storage, dispatched a pipeline that uses device
    // addresses, or filled a device-address buffer. Only such an encoder updates the fence at its end.
    bool m_ComputeEncoderTouchesDeviceAddresses = false;

    MetalIndirectCountEncoder m_IndirectCount;
};

} // namespace Rendering
} // namespace GameEngine
