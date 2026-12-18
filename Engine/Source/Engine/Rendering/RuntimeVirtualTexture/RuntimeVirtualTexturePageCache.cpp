#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTexturePageCache.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace GameEngine::Engine::Renderer
{
namespace
{

uint32 FloatBits(float value)
{
    uint32 bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

} // namespace

RuntimeVirtualTexturePageCache::RuntimeVirtualTexturePageCache(const RuntimeVirtualTextureDesc& desc)
    : m_Mapping(desc)
{
    if (!m_Mapping.IsValid())
        return;
    m_Slots.resize(desc.PhysicalPages);
    for (RuntimeVirtualTextureSlot& slot : m_Slots)
    {
        slot.Generation = m_NextGeneration++;
        slot.Key.Mip = std::numeric_limits<uint32>::max();
    }
}

uint32 RuntimeVirtualTexturePageCache::ResidentPageCount() const
{
    uint32 count = 0u;
    for (const RuntimeVirtualTextureSlot& slot : m_Slots)
        count += slot.Resident ? 1u : 0u;
    return count;
}

uint32 RuntimeVirtualTexturePageCache::DirtyPageCount() const
{
    uint32 count = 0u;
    for (const RuntimeVirtualTextureSlot& slot : m_Slots)
        count += (slot.Resident && slot.Dirty) ? 1u : 0u;
    return count;
}

uint32 RuntimeVirtualTexturePageCache::FindPhysicalLayer(const RuntimeVirtualTexturePageKey& key) const
{
    for (uint32 layer = 0u; layer < static_cast<uint32>(m_Slots.size()); ++layer)
    {
        const RuntimeVirtualTextureSlot& slot = m_Slots[layer];
        if (slot.Resident && slot.Key == key)
            return layer;
    }
    return kRuntimeVirtualTextureInvalidLayer;
}

const RuntimeVirtualTextureSlot* RuntimeVirtualTexturePageCache::Slot(uint32 physicalLayer) const
{
    return physicalLayer < m_Slots.size() ? &m_Slots[physicalLayer] : nullptr;
}

int32 RuntimeVirtualTexturePageCache::RequestPage(const RuntimeVirtualTexturePageKey& key,
                                                  uint32 frameIndex)
{
    if (!IsValid() || key.Mip >= m_Mapping.MipCount() || key.X >= m_Mapping.PagesX(key.Mip) ||
        key.Y >= m_Mapping.PagesY(key.Mip))
        return -1;

    for (uint32 layer = 0u; layer < m_Slots.size(); ++layer)
    {
        RuntimeVirtualTextureSlot& slot = m_Slots[layer];
        if (slot.Resident && slot.Key == key)
        {
            slot.LastUsedFrame = frameIndex;
            return static_cast<int32>(layer);
        }
    }

    uint32 chosen = kRuntimeVirtualTextureInvalidLayer;
    for (uint32 layer = 0u; layer < m_Slots.size(); ++layer)
    {
        if (!m_Slots[layer].Resident)
        {
            chosen = layer;
            break;
        }
    }
    if (chosen == kRuntimeVirtualTextureInvalidLayer)
    {
        uint32 bestFrame = std::numeric_limits<uint32>::max();
        for (uint32 layer = 0u; layer < m_Slots.size(); ++layer)
        {
            const RuntimeVirtualTextureSlot& slot = m_Slots[layer];
            if (slot.Pinned)
                continue;
            if (slot.LastUsedFrame < bestFrame)
            {
                bestFrame = slot.LastUsedFrame;
                chosen = layer;
            }
        }
        if (chosen == kRuntimeVirtualTextureInvalidLayer)
            return -1;
        ++m_Evictions;
    }

    RuntimeVirtualTextureSlot& slot = m_Slots[chosen];
    slot.Key = key;
    slot.Generation = m_NextGeneration++;
    slot.LastUsedFrame = frameIndex;
    slot.Resident = true;
    slot.Dirty = true;
    return static_cast<int32>(chosen);
}

void RuntimeVirtualTexturePageCache::MarkPageProjected(uint32 physicalLayer, uint64 generation)
{
    if (physicalLayer >= m_Slots.size())
        return;
    RuntimeVirtualTextureSlot& slot = m_Slots[physicalLayer];
    if (!slot.Resident || slot.Generation != generation)
        return;
    slot.Dirty = false;
}

void RuntimeVirtualTexturePageCache::SetPagePinned(uint32 physicalLayer, bool pinned)
{
    if (physicalLayer < m_Slots.size() && m_Slots[physicalLayer].Resident)
        m_Slots[physicalLayer].Pinned = pinned;
}

void RuntimeVirtualTexturePageCache::MarkDirty(RuntimeVirtualTextureSlot& slot)
{
    if (!slot.Resident)
        return;
    slot.Dirty = true;
    slot.Generation = m_NextGeneration++;
    ++m_Invalidations;
}

void RuntimeVirtualTexturePageCache::InvalidatePage(const RuntimeVirtualTexturePageKey& key)
{
    for (RuntimeVirtualTextureSlot& slot : m_Slots)
    {
        if (slot.Resident && slot.Key == key)
        {
            MarkDirty(slot);
            return;
        }
    }
}

void RuntimeVirtualTexturePageCache::InvalidateWorldBounds(const Mathematics::Vector3& boundsMin,
                                                           const Mathematics::Vector3& boundsMax)
{
    if (!m_Mapping.IsValid())
        return;
    for (RuntimeVirtualTextureSlot& slot : m_Slots)
    {
        if (slot.Resident && m_Mapping.PageIntersectsWorldBounds(slot.Key, boundsMin, boundsMax))
            MarkDirty(slot);
    }
}

void RuntimeVirtualTexturePageCache::InvalidateAll()
{
    for (RuntimeVirtualTextureSlot& slot : m_Slots)
        MarkDirty(slot);
}

uint32 RuntimeVirtualTexturePageCache::RequestPagesForWorldBounds(
    const Mathematics::Vector3& boundsMin, const Mathematics::Vector3& boundsMax, uint32 desiredMip,
    uint32 frameIndex, uint32 maxRequests, std::vector<RuntimeVirtualTexturePageRequest>& outRequests)
{
    if (!IsValid() || maxRequests == 0u || m_Mapping.MipCount() == 0u)
        return 0u;
    const uint32 clampedDesired = std::min(desiredMip, m_Mapping.MipCount() - 1u);
    // Stop at the working set that fits. Replacing an earlier request would
    // invalidate its generation before dispatch and discard the coarse fallback.
    uint32 remainingSlots = PhysicalPages();
    uint32 added = 0u;
    for (uint32 mip = m_Mapping.MipCount(); mip-- > clampedDesired && added < maxRequests;)
    {
        uint32 x0 = 0u;
        uint32 y0 = 0u;
        uint32 x1 = 0u;
        uint32 y1 = 0u;
        if (!m_Mapping.PageRectForWorldBounds(boundsMin, boundsMax, mip, x0, y0, x1, y1))
            continue;
        for (uint32 y = y0; y <= y1 && added < maxRequests; ++y)
        {
            for (uint32 x = x0; x <= x1 && added < maxRequests; ++x)
            {
                if (remainingSlots == 0u)
                    return added;
                --remainingSlots;
                const RuntimeVirtualTexturePageKey key{mip, x, y};
                const uint32 existing = FindPhysicalLayer(key);
                if (existing != kRuntimeVirtualTextureInvalidLayer)
                {
                    RuntimeVirtualTextureSlot& resident = m_Slots[existing];
                    resident.LastUsedFrame = frameIndex;
                    if (!resident.Dirty || resident.Pinned)
                        continue;
                    outRequests.push_back(RuntimeVirtualTexturePageRequest{key, existing,
                                                                          resident.Generation});
                    ++added;
                    continue;
                }
                const int32 layer = RequestPage(key, frameIndex);
                if (layer < 0)
                    return added;
                const RuntimeVirtualTextureSlot& slot = m_Slots[static_cast<uint32>(layer)];
                outRequests.push_back(RuntimeVirtualTexturePageRequest{key, static_cast<uint32>(layer),
                                                                      slot.Generation});
                ++added;
            }
        }
    }
    return added;
}

bool RuntimeVirtualTexturePageCache::PackPageTableWords(uint32 version, std::vector<uint32>& outWords) const
{
    if (!IsValid())
        return false;
    const RuntimeVirtualTextureDesc& desc = m_Mapping.Desc();
    const uint32 mipCount = m_Mapping.MipCount();
    outWords.assign(m_Mapping.TableWordCount(), kRuntimeVirtualTextureInvalidLayer);

    outWords[0] = kRuntimeVirtualTextureTableMagic;
    outWords[1] = version;
    outWords[2] = desc.PageSize;
    outWords[3] = desc.Gutter;
    outWords[4] = m_Mapping.PhysicalSize();
    outWords[5] = mipCount;
    outWords[6] = static_cast<uint32>(m_Slots.size());
    outWords[7] = m_Mapping.PagesX(0u);
    outWords[8] = m_Mapping.PagesY(0u);
    outWords[9] = static_cast<uint32>(desc.Projection);
    outWords[10] = FloatBits(desc.WorldMin.x);
    outWords[11] = FloatBits(desc.WorldMin.y);
    outWords[12] = FloatBits(desc.WorldMin.z);
    outWords[13] = FloatBits(desc.WorldMax.x - desc.WorldMin.x);
    outWords[14] = FloatBits(desc.WorldMax.y - desc.WorldMin.y);
    outWords[15] = FloatBits(desc.WorldMax.z - desc.WorldMin.z);

    uint32 directoryBase = kRuntimeVirtualTextureTableHeaderWords;
    uint32 entryBase = directoryBase + kRuntimeVirtualTextureMipDirectoryWords * mipCount;
    for (uint32 mip = 0u; mip < mipCount; ++mip)
    {
        outWords[directoryBase + mip * kRuntimeVirtualTextureMipDirectoryWords + 0u] = m_Mapping.PagesX(mip);
        outWords[directoryBase + mip * kRuntimeVirtualTextureMipDirectoryWords + 1u] = m_Mapping.PagesY(mip);
        outWords[directoryBase + mip * kRuntimeVirtualTextureMipDirectoryWords + 2u] = entryBase;
        entryBase += m_Mapping.PagesX(mip) * m_Mapping.PagesY(mip);
    }

    // Scatter resident layers directly into the cleared virtual page table.
    for (uint32 layer = 0u; layer < m_Slots.size(); ++layer)
    {
        const auto& slot = m_Slots[layer];
        if (!slot.Resident || slot.Dirty)
            continue;
        const uint32 directory = directoryBase + slot.Key.Mip * kRuntimeVirtualTextureMipDirectoryWords;
        const uint32 entry = outWords[directory + 2u] + slot.Key.Y * outWords[directory] + slot.Key.X;
        outWords[entry] = layer;
    }
    return true;
}

} // namespace GameEngine::Engine::Renderer
