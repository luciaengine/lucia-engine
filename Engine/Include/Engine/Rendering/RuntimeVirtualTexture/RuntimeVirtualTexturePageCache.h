#pragma once

#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureMapping.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"

#include <span>
#include <vector>

namespace GameEngine::Engine::Renderer
{

struct RuntimeVirtualTextureSlot
{
    RuntimeVirtualTexturePageKey Key{};
    uint64 Generation = 0u;
    uint32 LastUsedFrame = 0u;
    bool Resident = false;
    bool Dirty = false;
    bool Pinned = false;
    bool Wanted = false;

    bool Published() const { return Resident && Wanted && !Dirty; }
};

/// CPU-side page residency for one runtime virtual texture volume. It owns physical-layer
/// assignment, LRU eviction, dirty tracking for invalidation, coarse-first page requests, and the
/// packed page table that the GPU samples. A page enters the table only after its projection
/// completes for the current generation.
class RuntimeVirtualTexturePageCache
{
  public:
    explicit RuntimeVirtualTexturePageCache(const RuntimeVirtualTextureDesc& desc);

    bool IsValid() const { return m_Mapping.IsValid() && !m_Slots.empty(); }
    const RuntimeVirtualTextureMapping& Mapping() const { return m_Mapping; }
    uint32 PhysicalPages() const { return static_cast<uint32>(m_Slots.size()); }
    uint32 ResidentPageCount() const;
    uint32 DirtyPageCount() const;
    uint32 PendingProjectionCount() const { return DirtyPageCount(); }
    uint32 EvictionCount() const { return m_Evictions; }
    uint32 InvalidationCount() const { return m_Invalidations; }
    uint32 FindPhysicalLayer(const RuntimeVirtualTexturePageKey& key) const;
    const RuntimeVirtualTextureSlot* Slot(uint32 physicalLayer) const;
    std::span<const RuntimeVirtualTextureSlot> Slots() const { return m_Slots; }

    /// Returns the physical layer of `key`, allocating or evicting the least recently used
    /// unpinned layer when needed. A new or evicted page is dirty until MarkPageProjected.
    int32 RequestPage(const RuntimeVirtualTexturePageKey& key, uint32 frameIndex);
    void MarkPageProjected(uint32 physicalLayer, uint64 generation);
    void SetPagePinned(uint32 physicalLayer, bool pinned);
    void InvalidatePage(const RuntimeVirtualTexturePageKey& key);
    void InvalidateWorldBounds(const Mathematics::Vector3& boundsMin,
                               const Mathematics::Vector3& boundsMax);
    void InvalidateAll();

    /// Reserve the ordered working set before replacing pages. Old table readers
    /// retain their pins, but new tables stop referencing pages outside the set.
    uint32 RequestPages(std::span<const RuntimeVirtualTexturePageKey> demand, uint32 frameIndex,
                        uint32 maxRequests, std::vector<RuntimeVirtualTexturePageRequest>& outRequests);

    /// Packs the GPU page table: a 16-word header, a three-word directory per mip, then one word
    /// per page with the physical layer or 0xffffffff for a missing or dirty page.
    bool PackPageTableWords(uint32 version, std::vector<uint32>& outWords) const;

  private:
    int32 Allocate(const RuntimeVirtualTexturePageKey& key, uint32 frameIndex, bool protectDemand);
    void MarkDirty(RuntimeVirtualTextureSlot& slot);

    RuntimeVirtualTextureMapping m_Mapping{};
    std::vector<RuntimeVirtualTextureSlot> m_Slots{};
    uint64 m_NextGeneration = 1u;
    uint32 m_Evictions = 0u;
    uint32 m_Invalidations = 0u;
};

} // namespace GameEngine::Engine::Renderer
