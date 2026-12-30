#pragma once

#include "Types/Types.h"

#include <vector>

namespace GameEngine::Engine::Renderer
{

/// Coalescing free-list allocator over a linear range of fixed-size GPU pool elements.
/// Supports best-fit front allocation, back-end allocation for large slabs, coalescing free,
/// and tail growth without invalidating previously handed-out offsets.
class ClusterLODRangeAllocator
{
  public:
    static constexpr uint32 kInvalidOffset = 0xFFFFFFFFu;

    struct Range
    {
        uint32 Offset = kInvalidOffset;
        uint32 Count = 0u;

        bool Valid() const { return Offset != kInvalidOffset; }
    };

    void Initialize(uint32 capacity);
    void Reset();

    /// Allocates `count` contiguous elements using best-fit from the front.
    Range Allocate(uint32 count);

    /// Allocates `count` contiguous elements from the back end to separate large slabs
    /// from small churn allocations.
    Range AllocateFromBack(uint32 count);

    /// Returns a previously allocated range and coalesces with adjacent free spans.
    void Free(uint32 offset, uint32 count);

    /// Extends capacity to `newCapacity` by appending free space at the tail;
    /// existing allocated offsets remain valid.
    void Grow(uint32 newCapacity);

    uint32 Capacity() const { return m_Capacity; }
    uint32 FreeCount() const { return m_FreeCount; }
    uint32 UsedCount() const { return m_Capacity >= m_FreeCount ? (m_Capacity - m_FreeCount) : 0u; }
    uint32 LongestFreeRun() const;
    float Utilization() const;

  private:
    struct FreeSpan
    {
        uint32 Start = 0u;
        uint32 Count = 0u;
    };

    std::vector<FreeSpan> m_FreeSpans;
    uint32 m_Capacity = 0u;
    uint32 m_FreeCount = 0u;
};

} // namespace GameEngine::Engine::Renderer
