#pragma once

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12DescriptorHeap.h"
#include "DX12Mappings.h"
#include "DX12Pipeline.h"
#include "Rendering/Core/Device.h"
#include "Types/Types.h"

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine::Rendering
{

class DX12Swapchain;
class DX12AccelerationStructures;
class DX12QueryPool;

struct MipBlitPipelineState
{
    ID3D12RootSignature* RootSignature = nullptr;
    ID3D12PipelineState* PipelineState = nullptr;
    bool Valid() const noexcept { return RootSignature != nullptr && PipelineState != nullptr; }
};

struct DX12BufferObject
{
    Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
    uint64_t SizeBytes = 0;
    uint32_t Usage = 0;
    BufferMemoryUsage MemoryUsage = BufferMemoryUsage::Auto;
    void* MappedPtr = nullptr;
    uint32_t MapRefCount = 0;
    std::string DebugName;
};

struct DX12TextureObject
{
    Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
    TextureFormat Format = TextureFormat::Unknown;
    DXGI_FORMAT NativeFormat = DXGI_FORMAT_UNKNOWN;
    uint32_t Width = 1;
    uint32_t Height = 1;
    uint32_t Depth = 1;
    uint32_t MipLevels = 1;
    uint32_t ArrayLayers = 1;
    uint32_t SampleCount = 1;
    uint32_t Usage = 0;
    bool IsSwapchainBackBuffer = false;
    DX12::DescriptorAllocation SrvAlloc{};
    DX12::DescriptorAllocation UavAlloc{};
    DX12::DescriptorAllocation RtvAlloc{};
    DX12::DescriptorAllocation DsvAlloc{};
    std::string DebugName;
};

struct DX12TextureViewObject
{
    TextureHandle OwnerTexture{};
    DX12::DescriptorAllocation SrvAlloc{};
    DX12::DescriptorAllocation UavAlloc{};
    DX12::DescriptorAllocation RtvAlloc{};
    DX12::DescriptorAllocation DsvAlloc{};
    std::string DebugName;
};

struct DX12SamplerObject
{
    DX12::DescriptorAllocation CpuAlloc{};
    std::string DebugName;
};

struct DX12DescriptorBindingEntry
{
    uint32_t Binding = 0;
    uint32_t ArrayElement = 0;
    DescriptorType Type = DescriptorType::UniformBuffer;
    std::vector<BufferHandle> Buffers;
    std::vector<size_t> BufferOffsets;
    std::vector<size_t> BufferRanges;
    std::vector<TextureHandle> Textures;
    std::vector<TextureViewHandle> TextureViews;
    std::vector<SamplerHandle> Samplers;
    std::vector<TlasSlotHandle> AccelerationStructures;
};

struct DX12DescriptorSetObject
{
    DescriptorSetLayoutDesc Layout{};
    std::vector<DX12DescriptorBindingEntry> Entries;
    bool Transient = false;
    std::string DebugName;
};

class DX12Device final : public IDevice
{
  public:
    using IDevice::Present;

    DX12Device();
    ~DX12Device() override;

    bool Initialize(const DeviceDesc& desc) override;
    void Shutdown() override;
    const RenderingDeviceCapabilities& GetCapabilities() const override { return m_Capabilities; }
    GraphicsAPI GetAPI() const override { return GraphicsAPI::DX12; }
    DeviceHealth GetDeviceHealth() const override { return m_Health.load(std::memory_order_acquire); }
    uint64_t GetDeviceRebuildGeneration() const override { return m_RebuildGeneration.load(std::memory_order_relaxed); }
    bool RebuildDevice() override;
    void TickDeviceRecovery() override;
    std::string GetHardwareDescription() const override { return m_HardwareDescription; }
    void PrintCapabilityReport() const override;

    uint32_t GetPipelinePushConstantRangeCount(PipelineHandle pipeline) const override;
    bool GetPipelinePushConstantRangeInfo(PipelineHandle pipeline, uint32_t id,
                                          PushConstantRangeInfo& outInfo) const override;
    bool FindPipelinePushConstantRangeId(PipelineHandle pipeline, const char* name, uint32_t& outId) const override;
    bool GetPipelinePushConstantInfo(PipelineHandle pipeline, PipelinePushConstantInfo& outInfo) const override;

    uint32_t GetGraphicsQueueFamilyIndex() const override { return 0u; }
    uint32_t GetComputeQueueFamilyIndex() const override { return 1u; }
    uint32_t GetTransferQueueFamilyIndex() const override { return 2u; }
    bool HasDedicatedComputeQueue() const override { return m_ComputeQueue != nullptr; }

    BufferHandle CreateBuffer(const BufferDesc& desc) override;
    TextureHandle CreateTexture(const TextureDesc& desc) override;
    SamplerHandle CreateSampler(const SamplerDesc& desc) override;
    TextureViewHandle CreateTextureView(TextureHandle texture, const TextureViewDesc& desc) override;
    void DestroyTextureView(TextureViewHandle handle) override;
    void DestroyBuffer(BufferHandle handle) override;
    void DestroyTexture(TextureHandle handle) override;
    void DestroySampler(SamplerHandle handle) override;
    void DestroyPipeline(PipelineHandle handle) override;

    void* MapBuffer(BufferHandle handle) override;
    void UnmapBuffer(BufferHandle handle) override;
    void UpdateBuffer(BufferHandle handle, size_t offset, size_t size, const void* data) override;
    bool TryWriteCoherentBuffer(BufferHandle handle, size_t offset, size_t size, const void* data) override;
    void UpdateBufferRanges(BufferHandle handle, std::span<const BufferUpdateRange> ranges) override;
    uint64_t GetBufferDeviceAddress(BufferHandle handle) override;
    BufferMemoryResidency GetBufferMemoryResidency(BufferHandle handle) const override;
    MemoryResidencyReport GetMemoryResidencyReport() const override;

    PipelineHandle CreateConcreteGraphicsPipeline(const GraphicsPipelineDesc& gd,
                                                  const PipelineFormatKey& fk) override;
    PipelineHandle CreateConcreteComputePipeline(const ComputePipelineDesc& cd) override;

    DescriptorSetHandle CreateDescriptorSet(const DescriptorSetDesc& desc) override;
    void UpdateDescriptorSet(DescriptorSetHandle descriptorSet, const DescriptorSetUpdate& update) override;
    void UpdateDescriptorSetBatch(DescriptorSetHandle descriptorSet,
                                  std::span<const DescriptorSetUpdate> updates) override;
    void DestroyDescriptorSet(DescriptorSetHandle descriptorSet) override;

    std::unique_ptr<CommandList> CreateCommandList(QueueType queue) override;
    void ExecuteCommandLists(const std::vector<CommandList*>& commandLists) override;
    void WaitForIdle() override;
    uint64_t GetIdleDrainCount() const override { return m_IdleDrainCount.load(std::memory_order_relaxed); }

    SemaphoreHandle CreateTimelineSemaphore(uint64_t initialValue = 0) override;
    void DestroySemaphore(SemaphoreHandle handle) override;
    bool GetTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t& outValue) const override;
    bool WaitTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t value, uint64_t timeoutNs = ~0ull) override;
    bool QueueSubmit(QueueType queue,
                     const std::vector<CommandList*>& cmdLists,
                     const std::vector<std::pair<SemaphoreHandle, uint64_t>>& waitSemaphores,
                     const std::vector<std::pair<SemaphoreHandle, uint64_t>>& signalSemaphores) override;
    bool WaitForSubmittedQueueWork(QueueType queue) override;
    bool IsPreviousFrameGraphicsComplete() const override;

    bool BeginFrame() override;
    void Present() override;
    void FinalizeFrame() override;
    uint32_t GetFramesInFlight() const override { return m_FramesInFlight; }
    uint32_t GetFrameIndex() const override { return m_FrameIndex; }
    uint32_t GetFrameAdvanceToken() const override { return m_FrameAdvanceToken.load(std::memory_order_relaxed); }
    void SetVsync(bool vsync) override;
    bool IsVsyncEnabled() const override { return m_Vsync; }

    WindowTargetHandle CreateWindowTarget(void* windowHandle, uint32_t width, uint32_t height) override;
    bool DestroyWindowTarget(WindowTargetHandle target) override;
    bool DrainWindowTarget(WindowTargetHandle target, uint64_t timeoutNs = ~0ull) override;
    bool SetActiveWindowTarget(WindowTargetHandle target) override;
    WindowTargetHandle GetActiveWindowTarget() const override { return m_ActiveWindowTarget; }
    bool RecreateWindowTargetSwapchain(WindowTargetHandle target, uint32_t width, uint32_t height) override;
    bool GetWindowTargetSize(WindowTargetHandle target, uint32_t& outWidth, uint32_t& outHeight) const override;
    TextureFormat GetWindowTargetSwapchainFormat(WindowTargetHandle target) const override;
    bool GetSwapchainSize(uint32_t& outWidth, uint32_t& outHeight) const override;
    bool AcquireNextImage(uint32_t& imageIndex) override;
    bool PresentImage(uint32_t imageIndex) override;
    uint32_t GetSwapchainImageCount() const override;
    TextureHandle GetSwapchainImage(uint32_t index) const override;
    TextureHandle GetCurrentSwapchainImageHandle() override;
    TextureFormat GetSwapchainTextureFormat() const override;
    bool SwapchainSupportsReadback() const override { return true; }
    HdrOutputState GetHdrOutputState() const override;
    HdrOutputMode GetActiveHdrOutputMode() const override;
    void SetHdrDisplayPeakNits(float nits) override;
    bool SetHdrOutputMode(HdrOutputMode mode, const HdrStaticMetadata* metadata = nullptr,
                          HdrSwapchainBitDepth bitDepth = HdrSwapchainBitDepth::Bit10) override;

    IQueryPool* GetQueryPool() override;
    IAccelerationStructureBackend* GetAccelerationStructureBackend() override;
    RayTracingPipelineCapabilities GetRayTracingPipelineCapabilities() const override;
    std::unique_ptr<IRayTracingPipeline> CreateRayTracingPipeline(const RayTracingPipelineDesc& desc) override;
    std::unique_ptr<ITemporalUpscaler> CreateTemporalUpscaler(const TemporalUpscalerDesc& desc) override;
    std::unique_ptr<IFrameInterpolator> CreateFrameInterpolator(const FrameInterpolatorDesc& desc) override;
    GpuToolingReport GetGpuToolingReport() const override;

    TextureFormat GetTextureFormat(TextureHandle texture) const override;
    uint32_t GetTextureSampleCount(TextureHandle texture) const override;
    uint32_t GetTextureArrayLayers(TextureHandle texture) const override;
    void GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight) const override;
    bool IsTextureAlive(TextureHandle texture) const override;
    bool IsTextureHandleLive(TextureHandle texture) const override;
    bool IsPipelineAlive(PipelineHandle pipeline) const override;
    bool IsTextureFormatSupported(TextureFormat format, uint32_t usageFlags) const override;

    void* GetNativeDeviceHandle() const override { return m_Device.Get(); }
    void* GetNativeTextureHandle(TextureHandle texture) const override;

    size_t DebugGetAllocationCount() const override;
    size_t DebugGetBufferRegistryCount() const override;
    size_t DebugGetImageRegistryCount() const override;
    size_t DebugGetAllocatedBytes() const override;
    size_t DebugGetBufferBytes() const override;
    size_t DebugGetTextureBytes() const override;
    size_t DebugGetLastRetiredBufferCount() const override { return m_LastRetiredBufferCount; }
    size_t DebugGetLastRetiredTextureCount() const override { return m_LastRetiredTextureCount; }
    ResourcePoolStats GetResourcePoolStats() const override;

    // Internal accessors for DX12CommandList and DX12Swapchain.
    ID3D12Device* GetD3D12Device() const noexcept { return m_Device.Get(); }
    IDXGIFactory4* GetDxgiFactory() const noexcept { return m_Factory.Get(); }
    ID3D12CommandQueue* GetDirectQueue() const noexcept { return m_DirectQueue.Get(); }
    ID3D12CommandQueue* GetComputeQueue() const noexcept { return m_ComputeQueue.Get(); }
    ID3D12CommandQueue* GetCopyQueue() const noexcept { return m_CopyQueue.Get(); }
    ID3D12DescriptorHeap* GetShaderVisibleResourceHeap() const noexcept { return m_ShaderResourceHeap.Get(); }
    ID3D12DescriptorHeap* GetShaderVisibleSamplerHeap() const noexcept { return m_ShaderSamplerHeap.Get(); }
    ID3D12CommandSignature* GetDrawIndirectSignature() const noexcept { return m_DrawIndirectSig.Get(); }
    ID3D12CommandSignature* GetDrawIndexedIndirectSignature() const noexcept { return m_DrawIndexedIndirectSig.Get(); }
    ID3D12CommandSignature* GetDispatchIndirectSignature() const noexcept { return m_DispatchIndirectSig.Get(); }
    ID3D12CommandSignature* GetDispatchMeshIndirectSignature() const noexcept { return m_DispatchMeshIndirectSig.Get(); }
    bool SupportsEnhancedBarriers() const noexcept { return m_SupportsEnhancedBarriers; }
    bool SupportsDirectHeapIndexing() const noexcept { return m_Capabilities.supportsBindlessResources; }
    DX12::DescriptorHeapAllocator& GetCpuResourceAllocator() noexcept { return m_CpuResourceAllocator; }
    DX12::DescriptorHeapAllocator& GetShaderResourceAllocator() noexcept { return m_ShaderResourceAllocator; }
    DX12::BindlessSlotPool& GetBindlessResourcePool() noexcept { return m_BindlessResourcePool; }
    DX12::BindlessSlotPool& GetBindlessSamplerPool() noexcept { return m_BindlessSamplerPool; }

    DX12BufferObject* GetBufferObject(BufferHandle handle);
    DX12TextureObject* GetTextureObject(TextureHandle handle);
    DX12PipelineObject* GetPipelineObject(PipelineHandle handle);

    bool AllocateRtv(DX12::DescriptorAllocation& outAlloc);
    void FreeRtv(const DX12::DescriptorAllocation& alloc);
    bool AllocateTransientRtv(DX12::DescriptorAllocation& outAlloc);
    bool AllocateTransientDsv(DX12::DescriptorAllocation& outAlloc);
    void RetireDescriptorAllocation(const DX12::DescriptorAllocation& alloc);
    bool CreateSubresourceRtv(TextureHandle texture, const TextureViewDesc& viewDesc,
                              D3D12_CPU_DESCRIPTOR_HANDLE dstHandle);
    bool CreateSubresourceDsv(TextureHandle texture, const TextureViewDesc& viewDesc, bool readOnly,
                              D3D12_CPU_DESCRIPTOR_HANDLE dstHandle);
    bool CreateSubresourceSrv(TextureHandle texture, uint32_t mip, uint32_t layer,
                              D3D12_CPU_DESCRIPTOR_HANDLE dstHandle);
    bool CreateSubresourceUav(TextureHandle texture, uint32_t mip, uint32_t layer,
                              D3D12_CPU_DESCRIPTOR_HANDLE dstHandle);
    void ResolveQueriesOnCommandList(ID3D12GraphicsCommandList* cmdList, QueueType queueType);
    ID3D12CommandSignature* GetOrCreateIndirectSignature(DX12::IndirectSignatureKind kind, uint32_t strideBytes);
    MipBlitPipelineState EnsureMipBlitPipeline();
    TextureHandle RegisterSwapchainBackBuffer(ID3D12Resource* resource, uint32_t width, uint32_t height,
                                              TextureFormat engineFormat, DXGI_FORMAT nativeFormat,
                                              const DX12::DescriptorAllocation& rtvAlloc);
    void UnregisterSwapchainBackBuffer(TextureHandle handle);
    D3D12_GPU_DESCRIPTOR_HANDLE ResolveDescriptorTableGpuHandle(DescriptorSetHandle setHandle,
                                                                const DX12::RootParameterPlan& param);
    void RecordDeviceFailure(HRESULT hr, const char* context);

  private:
    struct RetiredObject
    {
        uint64_t FenceValue = 0;
        bool IsTexture = false;
        Microsoft::WRL::ComPtr<ID3D12Resource> Resource;
        DX12::DescriptorAllocation SrvAlloc{};
        DX12::DescriptorAllocation UavAlloc{};
        DX12::DescriptorAllocation RtvAlloc{};
        DX12::DescriptorAllocation DsvAlloc{};
        DX12::DescriptorAllocation SamplerAlloc{};
        Microsoft::WRL::ComPtr<ID3D12PipelineState> PipelineState;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> RootSignature;
    };

    struct FenceState
    {
        Microsoft::WRL::ComPtr<ID3D12Fence> Fence;
        HANDLE Event = nullptr;
        uint64_t NextValue = 1;
    };

    struct DX12SemaphoreObject
    {
        Microsoft::WRL::ComPtr<ID3D12Fence> Fence;
        HANDLE Event = nullptr;
    };

    bool CreateFactoryAndSelectAdapter(const DeviceDesc& desc);
    bool CreateLogicalDevice();
    bool CreateQueuesAndFences();
    bool CreateDescriptorHeaps();
    bool CreateCommandSignatures();
    void PopulateCapabilities();
    void SignalFrameFence();
    void WaitForFence(FenceState& fenceState, uint64_t value);
    void DrainRetiredResources(uint64_t completedFenceValue);
    void LogDeviceRemovedDiagnostics();
    ID3D12CommandQueue* GetQueue(QueueType type) const noexcept;
    FenceState& GetFenceState(QueueType type) noexcept;
    DX12Swapchain* GetSwapchain(WindowTargetHandle target);
    const DX12Swapchain* GetSwapchain(WindowTargetHandle target) const;

    DeviceDesc m_Desc{};
    RenderingDeviceCapabilities m_Capabilities{};
    std::string m_HardwareDescription;
    std::atomic<DeviceHealth> m_Health{DeviceHealth::Healthy};
    std::atomic<uint64_t> m_RebuildGeneration{0u};
    std::atomic<uint64_t> m_IdleDrainCount{0};
    std::atomic<uint32_t> m_FrameAdvanceToken{0};

    Microsoft::WRL::ComPtr<IDXGIFactory4> m_Factory;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> m_Adapter;
    Microsoft::WRL::ComPtr<ID3D12Device> m_Device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_DirectQueue;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_ComputeQueue;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> m_CopyQueue;

    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_RtvHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_DsvHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_CpuResourceHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_ShaderResourceHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_CpuSamplerHeap;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_ShaderSamplerHeap;

    DX12::DescriptorHeapAllocator m_RtvAllocator;
    DX12::DescriptorHeapAllocator m_DsvAllocator;
    DX12::DescriptorHeapAllocator m_CpuResourceAllocator;
    DX12::DescriptorHeapAllocator m_ShaderResourceAllocator;
    DX12::DescriptorHeapAllocator m_CpuSamplerAllocator;
    DX12::DescriptorHeapAllocator m_ShaderSamplerAllocator;

    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_DrawIndirectSig;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_DrawIndexedIndirectSig;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_DispatchIndirectSig;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> m_DispatchMeshIndirectSig;
    std::vector<std::pair<uint64_t, Microsoft::WRL::ComPtr<ID3D12CommandSignature>>> m_CustomIndirectSigs;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> m_MipBlitRootSig;
    Microsoft::WRL::ComPtr<ID3D12PipelineState> m_MipBlitPipeline;
    bool m_MipBlitFailed = false;

    DX12RootSignatureCache m_RootSigCache;
    DX12::BindlessSlotPool m_BindlessResourcePool;
    DX12::BindlessSlotPool m_BindlessSamplerPool;
    std::unique_ptr<DX12AccelerationStructures> m_AccelerationStructures;
    std::unique_ptr<DX12QueryPool> m_QueryPool;

    FenceState m_DirectFence{};
    FenceState m_ComputeFence{};
    FenceState m_CopyFence{};
    uint64_t m_LastSubmittedDirectFence = 0u;

    uint32_t m_FramesInFlight = 3;
    uint32_t m_FrameIndex = 0;
    std::array<uint64_t, kMaxSupportedFramesInFlight> m_FrameFenceValues{};
    bool m_Vsync = true;
    bool m_UsingWarpAdapter = false;
    bool m_Initialized = false;

    D3D_FEATURE_LEVEL m_FeatureLevel = D3D_FEATURE_LEVEL_12_0;
    uint32_t m_ShaderModel = 0x60u;
    uint32_t m_HardwareRayTracingTier = 0;
    uint32_t m_HardwareMeshShaderTier = 0;
    uint32_t m_ResourceBindingTier = 0;
    bool m_SupportsEnhancedBarriers = false;
    bool m_SupportsAtomicInt64 = false;
    bool m_SupportsVariableRateShading = false;
    bool m_SupportsVariableRateShadingImage = false;
    uint32_t m_VrsTileWidth = 0u;
    uint32_t m_VrsTileHeight = 0u;
    bool m_SupportsSer = false;
    bool m_SupportsOmm = false;

    mutable std::recursive_mutex m_ResourceMutex;
    GenerationalVector<DX12BufferObject> m_Buffers;
    GenerationalVector<DX12TextureObject> m_Textures;
    GenerationalVector<DX12TextureViewObject> m_TextureViews;
    GenerationalVector<DX12SamplerObject> m_Samplers;
    GenerationalVector<DX12PipelineObject> m_Pipelines;
    GenerationalVector<DX12DescriptorSetObject> m_DescriptorSets;
    GenerationalVector<DX12SemaphoreObject> m_Semaphores;
    GenerationalVector<std::unique_ptr<DX12Swapchain>> m_WindowTargets;
    WindowTargetHandle m_ActiveWindowTarget{};

    std::vector<RetiredObject> m_RetiredObjects;
    size_t m_LastRetiredBufferCount = 0;
    size_t m_LastRetiredTextureCount = 0;
};

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
