#pragma once

#include <span>

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/QueryPool.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"

#include "../MetalCommand/MetalCommandEncoding.h"
#include "../MetalIndirectCount/MetalIndirectCountEncoder.h"
#include "../MetalQueryPool.h"
#include "../MetalEncoderTimestamps.h"
#include "Metal4EncoderFences.h"
#include "Metal4Support.h"

#include <Metal/Metal.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Rendering
{

class Metal4Context;
class MetalDevice;
class MetalIndirectCommandArena;
class MetalIndirectCountResources;
struct Metal4Recording;
struct MetalTexture;

/// Command list of the Metal 4 command path. It records into MTL4 command buffers through two
/// encoder kinds: a render encoder per render pass, and one compute encoder for dispatches, copies,
/// fills and acceleration-structure builds.
///
/// Bindings go through argument tables: set `i` at buffer index `i`, vertex slot `s` at
/// MetalVertexBufferIndex(s), and the push constants at index 30 as a GPU address into upload memory
/// of this recording. The encoder copies the table at each draw and dispatch, so a table changes
/// between commands without a new encoder.
///
/// Metal 4 tracks no hazards. Barrier() orders a read of what an encoder of this list wrote by a
/// fence wait on that encoder (Metal4EncoderFences). Other transitions collect their stages, and the
/// next command waits for them with a consumer queue barrier: the earlier work of the queue finishes
/// those stages before the later stages start.
class Metal4CommandList : public CommandList
{
  public:
    Metal4CommandList(MetalDevice& device, IDevice::QueueType queue);
    ~Metal4CommandList() override;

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
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset,
                     uint32_t firstInstance) override;
    void DrawMeshTasks(uint32_t taskCount) override;
    void DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes) override;
    void DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer, uint32_t maxDrawCount,
                                  uint32_t stride, size_t commandBufferOffset = 0,
                                  size_t countBufferOffset = 0) override;

    void Dispatch(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes = 0) override;

    void CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset = 0,
                    size_t dstOffset = 0) override;
    void CopyTexture(TextureHandle src, TextureHandle dst) override;
    void CopyTextureLayer(TextureHandle src, uint32_t srcLayer, TextureHandle dst, uint32_t dstLayer) override;
    bool CopyTextureRegions(TextureHandle src, TextureHandle dst,
                            std::span<const TextureRegionCopy> regions) override;
    void FillBuffer(BufferHandle dst, size_t offset, size_t size, uint32_t value) override;
    void CopyTextureToBuffer(TextureHandle srcTexture, BufferHandle dstBuffer, uint32_t width, uint32_t height,
                             uint32_t srcX = 0, uint32_t srcY = 0, size_t dstOffsetBytes = 0,
                             size_t dstRowPitchBytes = 0) override;
    void CopyTextureSubresourceToBuffer(TextureHandle srcTexture, uint32_t mip, uint32_t layer, BufferHandle dstBuffer,
                                        uint32_t width, uint32_t height, uint32_t srcX = 0, uint32_t srcY = 0,
                                        size_t dstOffsetBytes = 0, size_t dstRowPitchBytes = 0, uint32_t depth = 1,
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

    void Barrier(const ResourceBarrier& barrier) override;
    void BarrierBatch(const std::vector<ResourceBarrier>& barriers) override;
    bool TracksPassResourceUses() const override { return true; }
    void BeginPassResourceUses(const PassResourceUse* uses, size_t count) override
    {
        m_EncoderFences.BeginPassUses(uses, count);
    }
    void EndPassResourceUses() override { m_EncoderFences.EndPassUses(); }

    void BeginEvent(const char* name) override;
    void EndEvent() override;
    void SetMarker(const char* name) override;

    void ClearRenderTarget(TextureHandle target, float r, float g, float b, float a);
    void GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight) override;

    /// The compute encoder, opened when none is open. Acceleration-structure builds record into it.
    /// Null when the list is not recording.
    MTL4::ComputeCommandEncoder* EnsureComputeEncoder();

    /// Makes the next command wait until the earlier work of the queue and of the open encoder
    /// finishes the stages `after`, for the stages `before`, with the requested cache visibility.
    /// For barriers that no ResourceState names, such as those of acceleration-structure builds.
    void StageBarrier(MTL::Stages after, MTL::Stages before,
                      MTL4::VisibilityOptions visibility = MTL4::VisibilityOptionDevice);

    /// Ends open encoders, inserts a queue-wide visibility barrier, and returns the active Metal 4
    /// command buffer for an external encoder (MetalFX4). Null when not recording.
    MTL4::CommandBuffer* BeginExternalEncoding();
    /// Inserts a queue-wide visibility barrier after external encoding (MetalFX4) completes.
    void EndExternalEncoding();

    /// Ends recording and hands the recording to the caller. Null when Begin did not run.
    std::unique_ptr<Metal4Recording> Detach();
    bool IsRecording() const { return m_IsRecording; }
    IDevice::QueueType GetQueueType() const { return m_Queue; }

    /// See MetalCommandList::RecordTimestampQuery.
    void RecordTimestampQuery(MetalQueryPool& pool, uint32_t queryIndex, TimestampPoint point);
    /// See MetalCommandList::SetVisibilityResultMode.
    void SetVisibilityResultMode(uint32_t mode, uint64_t offsetBytes);
#if GE_DEBUG_INSTRUMENTATION
    uint64_t DebugGetIndirectCountTranslationCount() const { return m_IndirectCount.DebugGetTranslationCount(); }
    uint64_t DebugGetIndirectCountDirectDrawCallCount() const { return m_IndirectCount.DebugGetDirectDrawCallCount(); }
#endif

  private:
    friend struct MetalCommandListTestAccess;

    static constexpr uint32_t kPushConstantBufferIndex = 30;
    static constexpr uint32_t kMaxPushConstantBytes = 128;
    static constexpr uint32_t kMaxBufferBindings = 31;

    void EndActiveEncoders();
    void EndRenderEncoder();
    void EndComputeEncoder();
    // Ends the command buffer of the current segment and begins the next one.
    void StartSegment();
    void EndSegment();
    // Waits in `encoder` for the barriers collected since the last command, for the stages
    // `encoderStages` that the encoder runs. Other stages stay pending for a later encoder.
    void FlushBarriers(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages);
    // Uploads the push constants when they changed and binds them in both tables.
    void FlushPushConstants();
    void ApplyRenderState();
    // Draw preamble: the render state, barriers and push constants. False outside a render pass.
    bool PrepareDraw();
    MetalIndirectCommandArena::UploadRange AllocateUpload(size_t bytes);
    void BeginEncoderTimestamps(MTL4::RenderCommandEncoder* encoder);
    void BeginEncoderTimestamps(MTL4::ComputeCommandEncoder* encoder);
    // Samples the end of the open encoder: a render encoder before endEncoding, a compute
    // encoder after it.
    void EndEncoderTimestamps();
    void LabelEncoder(MTL4::CommandEncoder* encoder) const;
    void ClearColorImageSubresourceByCopy(const MetalTexture& texture, uint32_t mip, uint32_t layer, const ColorLinear& color);
    // Keeps `allocation` resident and alive until the recording completes.
    void KeepUntilComplete(MTL::Buffer* allocation);

    MetalDevice& m_Device;
    Metal4Context& m_Context;
    IDevice::QueueType m_Queue;

    std::unique_ptr<Metal4Recording> m_Recording;
    MTL4::CommandBuffer* m_CommandBuffer = nullptr;        // the current segment's, pool-owned
    MTL4::RenderCommandEncoder* m_RenderEncoder = nullptr; // owned (+1)
    MTL4::ComputeCommandEncoder* m_ComputeEncoder = nullptr; // owned (+1)
    MTL4::ArgumentTable* m_RenderTable = nullptr;          // owned (+1)
    MTL4::ArgumentTable* m_ComputeTable = nullptr;         // owned (+1)
    MTL4::ArgumentTable* m_UtilityTable = nullptr;         // owned (+1), fill and mip blit
    std::shared_ptr<MetalIndirectCountResources> m_UploadPool;
    MetalIndirectCommandArena* m_UploadArena = nullptr;    // pool-owned, held for one recording

    bool m_IsRecording = false;
    bool m_InRenderPass = false;

    PipelineHandle m_CurrentPipelineHandle{};
    // The render pipeline whose state the open render encoder has; reset per encoder.
    PipelineHandle m_AppliedRenderPipeline{};
    MTL::PrimitiveType m_PrimitiveType = MTL::PrimitiveTypeTriangle;
    MetalDynamicRasterState m_DynamicRaster{};
    bool m_UsesPaddedCountedDraws = false;
    bool m_PassMayDrawIndirectCount = false;
    BufferHandle m_IndexBuffer{};
    MTL::Buffer* m_IndexMtlBuffer = nullptr;
    MTL::IndexType m_IndexType = MTL::IndexTypeUInt16;
    std::array<BufferHandle, VertexBinding::Count> m_VertexBuffers{};

    std::array<uint8_t, kMaxPushConstantBytes> m_PushConstantData{};
    uint32_t m_PushConstantBytes = 0;
    bool m_PushConstantsDirty = false;

    // Pending queue barriers bucketed by stage pair and visibility so independent producer/consumer
    // pairs and execution-only hazards do not merge into one cross-product stall.
    Metal4PendingBarrierBuckets m_PendingBarriers;
    // Pending fenced barriers since the last command of the open compute encoder.
    Metal4PendingBarrierBuckets m_PendingEncoderBarriers;

    MetalPassTargets m_PassTargets;
    std::string m_CurrentDebugEventName;

    MetalEncoderTimestamps m_Timestamps;
    MetalQueryPool::EncoderSampleSlots m_OpenEncoderSlots;
    bool m_OpenEncoderIsRender = false;
    bool m_OpenEncoderUsesCommandBufferTimestamps = false;

    MetalIndirectCountEncoder m_IndirectCount;
    Metal4EncoderFences m_EncoderFences;
};

} // namespace GameEngine::Rendering
