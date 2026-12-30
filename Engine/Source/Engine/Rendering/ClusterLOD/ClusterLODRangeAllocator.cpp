#include "Engine/Rendering/ClusterLOD/ClusterLODRangeAllocator.h"

#include <algorithm>
#include <limits>

namespace GameEngine::Engine::Renderer
{

void ClusterLODRangeAllocator::Initialize(uint32 capacity)
{
    m_Capacity = capacity;
    m_FreeCount = capacity;
    m_FreeSpans.clear();
    if (capacity > 0u)
        m_FreeSpans.push_back(FreeSpan{0u, capacity});
}

void ClusterLODRangeAllocator::Reset()
{
    Initialize(m_Capacity);
}

ClusterLODRangeAllocator::Range ClusterLODRangeAllocator::Allocate(uint32 count)
{
    if (count == 0u)
        return Range{0u, 0u};
    if (count > m_FreeCount)
        return Range{};

    size_t bestIndex = m_FreeSpans.size();
    uint32 bestSize = std::numeric_limits<uint32>::max();
    for (size_t i = 0u; i < m_FreeSpans.size(); ++i)
    {
        const uint32 spanSize = m_FreeSpans[i].Count;
        if (spanSize >= count && spanSize < bestSize)
        {
            bestIndex = i;
            bestSize = spanSize;
            if (spanSize == count)
                break;
        }
    }
    if (bestIndex == m_FreeSpans.size())
        return Range{};

    const uint32 offset = m_FreeSpans[bestIndex].Start;
    if (bestSize == count)
    {
        m_FreeSpans.erase(m_FreeSpans.begin() + static_cast<ptrdiff_t>(bestIndex));
    }
    else
    {
        m_FreeSpans[bestIndex].Start += count;
        m_FreeSpans[bestIndex].Count -= count;
    }
    m_FreeCount -= count;
    return Range{offset, count};
}

ClusterLODRangeAllocator::Range ClusterLODRangeAllocator::AllocateFromBack(uint32 count)
{
    if (count == 0u)
        return Range{0u, 0u};
    if (count > m_FreeCount)
        return Range{};

    for (size_t idx = m_FreeSpans.size(); idx > 0u; --idx)
    {
        FreeSpan& span = m_FreeSpans[idx - 1u];
        if (span.Count < count)
            continue;
        const uint32 offset = span.Start + span.Count - count;
        if (span.Count == count)
            m_FreeSpans.erase(m_FreeSpans.begin() + static_cast<ptrdiff_t>(idx - 1u));
        else
            span.Count -= count;
        m_FreeCount -= count;
        return Range{offset, count};
    }
    return Range{};
}

void ClusterLODRangeAllocator::Free(uint32 offset, uint32 count)
{
    if (count == 0u || offset >= m_Capacity)
        return;
    const uint32 clampedCount = std::min(count, m_Capacity - offset);
    const auto it = std::lower_bound(m_FreeSpans.begin(), m_FreeSpans.end(), offset,
                                     [](const FreeSpan& span, uint32 value) { return span.Start < value; });
    const size_t insertIdx = static_cast<size_t>(it - m_FreeSpans.begin());
    const bool joinsPrior =
        insertIdx > 0u && m_FreeSpans[insertIdx - 1u].Start + m_FreeSpans[insertIdx - 1u].Count == offset;
    const bool joinsNext = insertIdx < m_FreeSpans.size() && offset + clampedCount == m_FreeSpans[insertIdx].Start;

    if (joinsPrior && joinsNext)
    {
        m_FreeSpans[insertIdx - 1u].Count += clampedCount + m_FreeSpans[insertIdx].Count;
        m_FreeSpans.erase(m_FreeSpans.begin() + static_cast<ptrdiff_t>(insertIdx));
    }
    else if (joinsPrior)
    {
        m_FreeSpans[insertIdx - 1u].Count += clampedCount;
    }
    else if (joinsNext)
    {
        m_FreeSpans[insertIdx].Start = offset;
        m_FreeSpans[insertIdx].Count += clampedCount;
    }
    else
    {
        m_FreeSpans.insert(m_FreeSpans.begin() + static_cast<ptrdiff_t>(insertIdx), FreeSpan{offset, clampedCount});
    }
    m_FreeCount = std::min(m_Capacity, m_FreeCount + clampedCount);
}

void ClusterLODRangeAllocator::Grow(uint32 newCapacity)
{
    if (newCapacity <= m_Capacity)
        return;
    const uint32 delta = newCapacity - m_Capacity;
    const uint32 oldCapacity = m_Capacity;
    m_Capacity = newCapacity;
    m_FreeCount += delta;
    if (!m_FreeSpans.empty() && m_FreeSpans.back().Start + m_FreeSpans.back().Count == oldCapacity)
        m_FreeSpans.back().Count += delta;
    else
        m_FreeSpans.push_back(FreeSpan{oldCapacity, delta});
}

uint32 ClusterLODRangeAllocator::LongestFreeRun() const
{
    uint32 longest = 0u;
    for (const FreeSpan& span : m_FreeSpans)
        longest = std::max(longest, span.Count);
    return longest;
}

float ClusterLODRangeAllocator::Utilization() const
{
    if (m_Capacity == 0u)
        return 0.0f;
    return static_cast<float>(UsedCount()) / static_cast<float>(m_Capacity);
}

} // namespace GameEngine::Engine::Renderer
