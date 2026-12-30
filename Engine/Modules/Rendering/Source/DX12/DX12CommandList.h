#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine::Rendering
{

class DX12Device;
class DX12RayTracingPipeline;

// DirectX 12 command list with per-frame allocator pool, batched transition/UAV
// barriers, RTV/DSV render-pass binding, root-constant and descriptor-table
// binding, indirect execution, copy/readback helpers, and graceful DXR no-ops.
class DX12CommandList final : public CommandList
{
  public:
    DX12CommandList(DX12Device& device, IDevice::QueueType queue);
    ~DX12CommandList() override;

    DX12CommandList(const DX12CommandList&) = delete;
    DX12CommandList& operator=(const DX12CommandList&) = delete;

    void Begin() override;
    void End() override;

    void SetPipeline(PipelineHandle pipeline) override;
    void SetVertexBuffer(BufferHandle buffer, uint32_t slot = 0) override;
    void SetIndexBuffer(BufferHandle buffer, IndexType indexType = IndexType::Uint16) override;
    void SetConstants(uint32_t slot, size_t size, const void* data) override;
    void SetConstants(uint32_t slot, uint32_t offset, size_t size, const void* data) override;
    bool SetPushConstantsByName(const char* rangeName, const void* data, size_t size, uint32_t offset = 0) override;
    bool SetPushConstantsById(uint32_t rangeId, const void* data, size_t size, uint32_t offset = 0) override;

    void BindDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet, PipelineHandle pipeline) override;

    void Draw(uint32_t vertexCount, uint32_t instanceCount = 1) override;
    void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance = 0) override;
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount = 1) override;
    void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset,
                     uint32_t firstInstance = 0) override;
    void DrawMeshTasks(uint32_t taskCount) override;
    void DrawMeshTasksIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes = 0) override;
    void DrawIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirect(BufferHandle commandBuffer, uint32_t drawCount, uint32_t stride) override;
    void DrawIndexedIndirectCount(BufferHandle commandBuffer, BufferHandle countBuffer, uint32_t maxDrawCount,
                                  uint32_t stride, size_t commandBufferOffset = 0,
                                  size_t countBufferOffset = 0) override;
    void DrawIndexedIndirectWithConstantCount(BufferHandle commandBuffer, BufferHandle countBuffer,
                                              uint32_t drawCount, uint32_t stride,
                                              size_t commandBufferOffset) override;

    void Dispatch(uint32_t x, uint32_t y = 1, uint32_t z = 1) override;
    void DispatchIndirect(BufferHandle argsBuffer, size_t argsOffsetBytes = 0) override;

    void BindRayTracingPipeline(IRayTracingPipeline* pipeline) override;
    void BindRayTracingDescriptorSet(uint32_t set, DescriptorSetHandle descriptorSet) override;
    void TraceRays(const DispatchRaysDesc& desc) override;

    void CopyBuffer(BufferHandle src, BufferHandle dst, size_t size, size_t srcOffset = 0,
                    size_t dstOffset = 0) override;
    void CopyTexture(TextureHandle src, TextureHandle dst) override;
    bool CopyDepthArrayLayer(TextureHandle src, TextureHandle dst, uint32_t layer) override;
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
    void ClearColorImageSubresource(TextureHandle texture, uint32_t mip, uint32_t layer,
                                    const ColorLinear& color) override;
    void CopyBufferToTextureSubresource(BufferHandle srcBuffer, TextureHandle dstTexture, uint32_t mip, uint32_t layer,
                                        uint32_t width, uint32_t height, size_t srcOffsetBytes = 0,
                                        size_t srcRowPitchBytes = 0, uint32_t depth = 1, size_t srcSlicePitchBytes = 0,
                                        uint32_t dstX = 0, uint32_t dstY = 0,
                                        ResourceState currentState = ResourceState::Undefined) override;
    void BlitImageMip(TextureHandle texture, uint32_t srcMip, uint32_t dstMip, uint32_t layer = 0) override;

    void BeginRenderPass(const RenderPassDesc& desc) override;
    void EndRenderPass() override;

    void SetViewport(float x, float y, float width, float height) override;
    void SetScissor(uint32_t x, uint32_t y, uint32_t width, uint32_t height) override;
    void SetDepthBounds(float minDepth, float maxDepth) override;
    void SetPrimitiveTopology(PrimitiveTopology topology) override;
    void SetShadingRate(ShadingRate rate,
                        ShadingRateCombiner primitiveCombiner = ShadingRateCombiner::Keep,
                        ShadingRateCombiner imageCombiner = ShadingRateCombiner::Keep) override;

    void Barrier(const ResourceBarrier& barrier) override;
    void BarrierBatch(const std::vector<ResourceBarrier>& barriers) override;

    void BeginEvent(const char* name) override;
    void EndEvent() override;
    void SetMarker(const char* name) override;

    void GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight) override;

    ID3D12GraphicsCommandList* GetNativeCommandList() const noexcept { return m_CommandList.Get(); }
    IDevice::QueueType GetQueueType() const noexcept { return m_QueueType; }
    bool IsRecorded() const noexcept { return m_Recorded; }

  private:
    void FlushBarriers();
    void BindActiveDescriptorHeaps();
    void ApplyPushConstants(uint32_t offsetBytes, size_t sizeBytes, const void* data);
    bool EnsureNativeObjects();
    D3D12_COMMAND_LIST_TYPE GetCommandListType() const noexcept;

    DX12Device& m_Device;
    IDevice::QueueType m_QueueType;

    std::array<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>, IDevice::kMaxSupportedFramesInFlight> m_Allocators;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> m_CommandList;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList1> m_CommandList1;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> m_CommandList4;
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList5_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList5> m_CommandList5;
#endif
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList6> m_CommandList6;
#endif
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> m_CommandList7;
#endif

    uint32_t m_ActiveAllocatorSlot = 0;
    bool m_IsRecording = false;
    bool m_Recorded = false;
    bool m_InRenderPass = false;
    bool m_DescriptorHeapsBound = false;
    bool m_IsRayTracingPipelineBound = false;
    bool m_LoggedMeshNoop = false;
    bool m_LoggedDxrNoop = false;

    std::vector<D3D12_RESOURCE_BARRIER> m_PendingBarriers;
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList7_INTERFACE_DEFINED__)
    std::vector<D3D12_BUFFER_BARRIER> m_PendingBufferBarriers;
    std::vector<D3D12_TEXTURE_BARRIER> m_PendingTextureBarriers;
    std::vector<D3D12_GLOBAL_BARRIER> m_PendingGlobalBarriers;
#endif

    struct PendingResolve
    {
        TextureHandle SrcTexture{};
        TextureHandle DstTexture{};
        uint32_t SrcSubresource = 0u;
        uint32_t DstSubresource = 0u;
        DXGI_FORMAT Format = DXGI_FORMAT_UNKNOWN;
    };

    PipelineHandle m_CurrentPipeline{};
    DX12RayTracingPipeline* m_CurrentRayTracingPipeline = nullptr;
    bool m_IsComputePipelineBound = false;
    bool m_BoundShadingRateImage = false;
    std::vector<uint32_t> m_ActiveVertexStrides;
    std::vector<PendingResolve> m_PendingResolves;
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
