#include "DX12DescriptorHeap.h"

#include <algorithm>
#include <limits>

namespace GameEngine::Rendering::DX12
{

namespace
{
bool AlignUpChecked(uint32_t value, uint32_t alignment, uint32_t& outAligned) noexcept
{
    if (alignment <= 1u)
    {
        outAligned = value;
        return true;
    }
    const uint64_t rem = value % alignment;
    if (rem == 0u)
    {
        outAligned = value;
        return true;
    }
    const uint64_t aligned = static_cast<uint64_t>(value) + (alignment - rem);
    if (aligned > std::numeric_limits<uint32_t>::max())
    {
        return false;
    }
    outAligned = static_cast<uint32_t>(aligned);
    return true;
}
} // namespace

bool DescriptorHeapAllocator::Initialize(const DescriptorHeapConfig& config)
{
    std::lock_guard<std::mutex> lock(m_Mutex);

    if (config.DescriptorSizeBytes == 0u)
    {
        return false;
    }
    if (config.TransientPerFrameCapacity > 0u && config.FramesInFlight == 0u)
    {
        return false;
    }

    const uint64_t transientTotal =
        static_cast<uint64_t>(config.TransientPerFrameCapacity) * static_cast<uint64_t>(config.FramesInFlight);
    const uint64_t total = static_cast<uint64_t>(config.PersistentCapacity) + transientTotal;
    if (total == 0u || total > std::numeric_limits<uint32_t>::max())
    {
        return false;
    }

    m_Config = config;
    if (!m_Config.ShaderVisible)
    {
        m_Config.GpuBaseHandle = 0u;
    }

    m_TotalCapacity = static_cast<uint32_t>(total);
    m_TransientBaseIndex = config.PersistentCapacity;
    m_ActiveFrameSlot = 0u;
    m_PersistentLiveCount = 0u;
    m_PersistentPeakCount = 0u;
    m_TransientWrapCount = 0u;
    m_FailedAllocations = 0u;

    m_FreeBlocks.clear();
    if (config.PersistentCapacity > 0u)
    {
        m_FreeBlocks.push_back({0u, config.PersistentCapacity});
    }

    m_TransientCursors.assign(config.TransientPerFrameCapacity > 0u ? config.FramesInFlight : 0u, 0u);
    m_Initialized = true;
    return true;
}

void DescriptorHeapAllocator::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_FreeBlocks.clear();
    m_TransientCursors.clear();
    m_Config = {};
    m_TotalCapacity = 0u;
    m_TransientBaseIndex = 0u;
    m_ActiveFrameSlot = 0u;
    m_PersistentLiveCount = 0u;
    m_PersistentPeakCount = 0u;
    m_TransientWrapCount = 0u;
    m_FailedAllocations = 0u;
    m_Initialized = false;
}

bool DescriptorHeapAllocator::IsInitialized() const noexcept
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_Initialized;
}

bool DescriptorHeapAllocator::AllocatePersistent(uint32_t count, DescriptorAllocation& outAlloc, uint32_t alignment)
{
    outAlloc = {};
    std::lock_guard<std::mutex> lock(m_Mutex);

    if (!m_Initialized || count == 0u || alignment == 0u || m_Config.PersistentCapacity == 0u)
    {
        ++m_FailedAllocations;
        return false;
    }

    for (size_t i = 0; i < m_FreeBlocks.size(); ++i)
    {
        const FreeBlock block = m_FreeBlocks[i];
        uint32_t alignedStart = 0u;
        if (!AlignUpChecked(block.Start, alignment, alignedStart))
        {
            continue;
        }
        const uint32_t blockEnd = block.Start + block.Count;
        if (alignedStart > blockEnd)
        {
            continue;
        }
        const uint32_t available = blockEnd - alignedStart;
        if (available < count)
        {
            continue;
        }

        const uint32_t allocEnd = alignedStart + count;
        const uint32_t leading = alignedStart - block.Start;
        const uint32_t trailing = blockEnd - allocEnd;

        if (leading > 0u && trailing > 0u)
        {
            m_FreeBlocks[i] = {block.Start, leading};
            m_FreeBlocks.insert(m_FreeBlocks.begin() + static_cast<std::ptrdiff_t>(i + 1), {allocEnd, trailing});
        }
        else if (leading > 0u)
        {
            m_FreeBlocks[i] = {block.Start, leading};
        }
        else if (trailing > 0u)
        {
            m_FreeBlocks[i] = {allocEnd, trailing};
        }
        else
        {
            m_FreeBlocks.erase(m_FreeBlocks.begin() + static_cast<std::ptrdiff_t>(i));
        }

        m_PersistentLiveCount += count;
        m_PersistentPeakCount = std::max(m_PersistentPeakCount, m_PersistentLiveCount);
        outAlloc = MakeAllocation(alignedStart, count, false, 0u);
        return true;
    }

    ++m_FailedAllocations;
    return false;
}

void DescriptorHeapAllocator::FreePersistent(const DescriptorAllocation& alloc)
{
    if (!alloc.IsValid() || alloc.IsTransient)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized || alloc.Kind != m_Config.Kind)
    {
        return;
    }
    const uint64_t end = static_cast<uint64_t>(alloc.Index) + alloc.Count;
    if (end > m_Config.PersistentCapacity)
    {
        return;
    }

    m_FreeBlocks.push_back({alloc.Index, alloc.Count});
    CoalesceFreeListLocked();
    m_PersistentLiveCount = (m_PersistentLiveCount >= alloc.Count) ? (m_PersistentLiveCount - alloc.Count) : 0u;
}

void DescriptorHeapAllocator::BeginFrame(uint32_t frameSlot)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized || m_TransientCursors.empty())
    {
        return;
    }
    const uint32_t wrapped = frameSlot % static_cast<uint32_t>(m_TransientCursors.size());
    if (wrapped == 0u && m_ActiveFrameSlot != 0u)
    {
        ++m_TransientWrapCount;
    }
    m_ActiveFrameSlot = wrapped;
    m_TransientCursors[m_ActiveFrameSlot] = 0u;
}

void DescriptorHeapAllocator::ResetTransientFrame(uint32_t frameSlot)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized || m_TransientCursors.empty())
    {
        return;
    }
    const uint32_t wrapped = frameSlot % static_cast<uint32_t>(m_TransientCursors.size());
    m_TransientCursors[wrapped] = 0u;
}

bool DescriptorHeapAllocator::AllocateTransient(uint32_t count, DescriptorAllocation& outAlloc, uint32_t alignment)
{
    outAlloc = {};
    std::lock_guard<std::mutex> lock(m_Mutex);

    if (!m_Initialized || count == 0u || alignment == 0u || m_TransientCursors.empty())
    {
        ++m_FailedAllocations;
        return false;
    }

    const uint32_t frameCapacity = m_Config.TransientPerFrameCapacity;
    const uint32_t sliceBase = m_TransientBaseIndex + m_ActiveFrameSlot * frameCapacity;
    const uint32_t currentAbs = sliceBase + m_TransientCursors[m_ActiveFrameSlot];

    uint32_t alignedAbs = 0u;
    if (!AlignUpChecked(currentAbs, alignment, alignedAbs))
    {
        ++m_FailedAllocations;
        return false;
    }

    const uint64_t endAbs = static_cast<uint64_t>(alignedAbs) + count;
    const uint64_t sliceEnd = static_cast<uint64_t>(sliceBase) + frameCapacity;
    if (endAbs > sliceEnd)
    {
        ++m_FailedAllocations;
        return false;
    }

    m_TransientCursors[m_ActiveFrameSlot] = static_cast<uint32_t>(endAbs - sliceBase);
    outAlloc = MakeAllocation(alignedAbs, count, true, m_ActiveFrameSlot);
    return true;
}

uint64_t DescriptorHeapAllocator::ComputeCpuHandle(uint32_t index) const noexcept
{
    return m_Config.CpuBaseHandle +
           static_cast<uint64_t>(index) * static_cast<uint64_t>(m_Config.DescriptorSizeBytes);
}

uint64_t DescriptorHeapAllocator::ComputeGpuHandle(uint32_t index) const noexcept
{
    if (!m_Config.ShaderVisible)
    {
        return 0u;
    }
    return m_Config.GpuBaseHandle +
           static_cast<uint64_t>(index) * static_cast<uint64_t>(m_Config.DescriptorSizeBytes);
}

DescriptorHeapStats DescriptorHeapAllocator::GetStats() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    DescriptorHeapStats stats{};
    stats.TotalCapacity = m_TotalCapacity;
    stats.PersistentCapacity = m_Config.PersistentCapacity;
    stats.PersistentLiveCount = m_PersistentLiveCount;
    stats.PersistentPeakCount = m_PersistentPeakCount;
    for (const FreeBlock& block : m_FreeBlocks)
    {
        stats.PersistentFreeSlots += block.Count;
    }
    stats.TransientCapacity = m_Config.TransientPerFrameCapacity *
                              static_cast<uint32_t>(m_TransientCursors.size());
    if (!m_TransientCursors.empty())
    {
        stats.TransientAllocatedInActiveFrame = m_TransientCursors[m_ActiveFrameSlot];
        for (uint32_t cursor : m_TransientCursors)
        {
            stats.TransientTotalAllocated += cursor;
        }
    }
    stats.TransientWrapCount = m_TransientWrapCount;
    stats.FailedAllocations = m_FailedAllocations;
    return stats;
}

bool DescriptorHeapAllocator::HasLeaks() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_PersistentLiveCount > 0u;
}

DescriptorAllocation DescriptorHeapAllocator::MakeAllocation(uint32_t index, uint32_t count, bool isTransient,
                                                             uint32_t frameSlot) const noexcept
{
    DescriptorAllocation alloc{};
    alloc.Kind = m_Config.Kind;
    alloc.Index = index;
    alloc.Count = count;
    alloc.CpuHandle = ComputeCpuHandle(index);
    alloc.GpuHandle = ComputeGpuHandle(index);
    alloc.ShaderVisible = m_Config.ShaderVisible;
    alloc.IsTransient = isTransient;
    alloc.FrameSlot = frameSlot;
    return alloc;
}

void DescriptorHeapAllocator::CoalesceFreeListLocked()
{
    if (m_FreeBlocks.size() <= 1u)
    {
        return;
    }
    std::sort(m_FreeBlocks.begin(), m_FreeBlocks.end(),
              [](const FreeBlock& a, const FreeBlock& b) { return a.Start < b.Start; });

    size_t write = 0u;
    for (size_t read = 1u; read < m_FreeBlocks.size(); ++read)
    {
        FreeBlock& prev = m_FreeBlocks[write];
        const FreeBlock& curr = m_FreeBlocks[read];
        const uint64_t prevEnd = static_cast<uint64_t>(prev.Start) + prev.Count;
        if (curr.Start <= prevEnd)
        {
            const uint64_t mergedEnd = std::max(prevEnd, static_cast<uint64_t>(curr.Start) + curr.Count);
            prev.Count = static_cast<uint32_t>(mergedEnd - prev.Start);
        }
        else
        {
            ++write;
            m_FreeBlocks[write] = curr;
        }
    }
    m_FreeBlocks.resize(write + 1u);
}

} // namespace GameEngine::Rendering::DX12
