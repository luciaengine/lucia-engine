#include "Engine/Rendering/Impostors/ImpostorAtlasCache.h"

#include <algorithm>
#include <bit>
#include <limits>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr uint32 kMinimumMipTileSize = 4;
constexpr uint64 kColorBytesPerPixel = 4;        // RGBA8
constexpr uint64 kNormalDepthBytesPerPixel = 8;  // RGBA16F
constexpr uint64 kSurfaceBytesPerPixel = 4;      // RGBA8 (roughness, metallic, AO, transmission)

uint64 AtlasBytesForLevels(const ImpostorAtlasKey& key, uint32 mipCount)
{
    const uint64 frames = static_cast<uint64>(key.FramesPerSide) * key.FramesPerSide;
    uint64 pixels = 0;
    for (uint32 mip = 0; mip < mipCount; ++mip)
    {
        const uint64 side = key.FrameSize >> mip;
        pixels += side * side;
    }
    const uint64 pole = key.Layout == Mathematics::OctahedralLayout::Hemisphere &&
        key.FramesPerSide == 8u && key.FrameSize == 128u ? 1u : 0u;
    const uint64 stripBytes = (frames + pole) * kImpostorStripTexelsPerView * kColorBytesPerPixel;
    return frames * pixels * (kColorBytesPerPixel + kNormalDepthBytesPerPixel + kSurfaceBytesPerPixel) + stripBytes;
}

} // namespace

uint32 ImpostorAtlasMipCount(const ImpostorAtlasKey& key)
{
    if (!key.FilterMips || key.FrameSize < kMinimumMipTileSize || !std::has_single_bit(key.FrameSize))
        return 1;
    return std::bit_width(key.FrameSize / kMinimumMipTileSize);
}

uint64 ImpostorAtlasBytes(const ImpostorAtlasKey& key)
{
    return AtlasBytesForLevels(key, ImpostorAtlasMipCount(key));
}

ImpostorAtlasCache::ImpostorAtlasCache(uint64 budgetBytes)
    : m_BudgetBytes(budgetBytes)
{
}

ImpostorAtlasCache::State ImpostorAtlasCache::GetState(const ImpostorAtlasKey& key) const
{
    const Entry* entry = m_Entries.Find(key);
    return entry ? entry->Status : State::Absent;
}

ImpostorAtlasCache::State ImpostorAtlasCache::Touch(const ImpostorAtlasKey& key, uint64 frame)
{
    Entry* entry = m_Entries.Find(key);
    if (!entry)
        return State::Absent;
    entry->LastUsedFrame = frame;
    return entry->Status;
}

ImpostorAtlasCache::State ImpostorAtlasCache::Request(const ImpostorAtlasKey& key,
                                                     uint64 frame,
                                                     std::vector<ImpostorAtlasKey>& outEvicted)
{
    const State state = Touch(key, frame);
    if (state != State::Absent)
        return state;
    const uint64 bytes = ImpostorAtlasBytes(key);
    if (bytes > m_BudgetBytes)
        return State::Absent;
    if (m_UsedBytes + bytes > m_BudgetBytes)
        EvictLeastRecentlyUsed(m_UsedBytes + bytes - m_BudgetBytes, frame, outEvicted);
    if (m_UsedBytes + bytes > m_BudgetBytes)
        return State::Absent;
    m_Entries.InsertOrAssign(key, Entry{State::Pending, frame, bytes});
    m_UsedBytes += bytes;
    return State::Pending;
}

void ImpostorAtlasCache::MarkReady(const ImpostorAtlasKey& key, uint32 allocatedMipCount)
{
    Entry* entry = m_Entries.Find(key);
    if (!entry || entry->Status != State::Pending || allocatedMipCount == 0 ||
        allocatedMipCount > ImpostorAtlasMipCount(key))
        return;

    const uint64 bytes = AtlasBytesForLevels(key, allocatedMipCount);
    m_UsedBytes -= entry->ReservedBytes - bytes;
    entry->ReservedBytes = bytes;
    entry->Status = State::Ready;
}

void ImpostorAtlasCache::Clear()
{
    m_Entries.Clear();
    m_UsedBytes = 0;
}

void ImpostorAtlasCache::EvictLeastRecentlyUsed(uint64 neededBytes, uint64 frame, std::vector<ImpostorAtlasKey>& outEvicted)
{
    // Atlases used in this frame stay. Check the full eviction capacity before retiring any texture.
    uint64 evictableBytes = 0;
    for (const auto& [key, entry] : m_Entries)
    {
        if (entry.LastUsedFrame < frame)
        {
            evictableBytes += entry.ReservedBytes;
            if (evictableBytes >= neededBytes)
                break;
        }
    }
    if (evictableBytes < neededBytes)
        return;

    uint64 freed = 0;
    while (freed < neededBytes)
    {
        const ImpostorAtlasKey* oldest = nullptr;
        uint64 oldestBytes = 0;
        uint64 oldestFrame = std::numeric_limits<uint64>::max();
        for (const auto& [key, entry] : m_Entries)
        {
            if (entry.LastUsedFrame < frame && entry.LastUsedFrame < oldestFrame)
            {
                oldest = &key;
                oldestBytes = entry.ReservedBytes;
                oldestFrame = entry.LastUsedFrame;
            }
        }
        if (!oldest)
            return;
        const ImpostorAtlasKey victim = *oldest;
        freed += oldestBytes;
        m_UsedBytes -= oldestBytes;
        outEvicted.push_back(victim);
        m_Entries.Erase(victim);
    }
}

} // namespace GameEngine::Engine::Renderer
