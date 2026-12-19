#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTexturePageCache.h"
#include "Rendering/Core/Handle.h"

namespace GameEngine::Rendering
{
class IDevice;
}

namespace GameEngine::Engine::Renderer
{

struct RuntimeVirtualTextureGpuTableSlice
{
    Rendering::BufferHandle Buffer{};
    uint64 ByteOffset = 0u;
    uint64 ByteSize = 0u;
    uint32 FirstWord = 0u;
    uint32 WordCount = 0u;
};

/// Owns the physical RGBA8 texture2DArray that stores projected runtime virtual texture pages and
/// the per-frame page-table ring the sampling shader reads. It performs no residency decisions:
/// RuntimeVirtualTexturePageCache owns which page lives in each layer.
class RuntimeVirtualTextureGpuCache
{
  public:
    bool Initialize(Rendering::IDevice& device, const RuntimeVirtualTextureDesc& desc);
    void Release(Rendering::IDevice* device);
    void ForgetHandlesForDeviceRebuild();

    /// Uploads the packed page table of `cache` into `frameSlot`'s ring slice.
    bool SyncPageTable(Rendering::IDevice& device, uint32 frameSlot,
                       const RuntimeVirtualTexturePageCache& cache, uint32 version,
                       RuntimeVirtualTextureGpuTableSlice& outSlice) const;
    RuntimeVirtualTextureGpuTableSlice TableSliceForSlot(uint32 frameSlot, uint32 activeWords = 0u) const;

    bool IsInitialized() const { return m_Initialized; }
    const RuntimeVirtualTextureMapping& Mapping() const { return m_Mapping; }
    uint32 PhysicalPages() const { return m_PhysicalPages; }
    uint32 PhysicalSize() const { return m_Mapping.PhysicalSize(); }
    uint32 RingSlotWords() const { return m_SlotWords; }
    uint32 RingSlotCount() const { return m_RingSlotCount; }

    Rendering::TextureHandle Texture() const { return m_Texture; }
    Rendering::TextureViewHandle ArrayView() const { return m_ArrayView; }
    Rendering::TextureViewHandle StorageView() const { return m_StorageView; }
    Rendering::SamplerHandle LinearClampSampler() const { return m_ClampSampler; }
    Rendering::BufferHandle TableRingBuffer() const { return m_TableBuffer; }

  private:
    bool m_Initialized = false;
    RuntimeVirtualTextureMapping m_Mapping{};
    uint32 m_PhysicalPages = 0u;
    uint32 m_RingSlotCount = 0u;
    uint32 m_SlotWords = 0u;

    Rendering::TextureHandle m_Texture{};
    Rendering::TextureViewHandle m_ArrayView{};
    Rendering::TextureViewHandle m_StorageView{};
    Rendering::SamplerHandle m_ClampSampler{};
    Rendering::BufferHandle m_TableBuffer{};
};

} // namespace GameEngine::Engine::Renderer
