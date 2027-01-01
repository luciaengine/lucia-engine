#pragma once

#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <limits>
#include <optional>
#include <type_traits>

namespace GameEngine::Rendering
{

/// Fixed-capacity, lock-free seqlock + sorted binary-search map from 64-bit GPU virtual address
/// ranges to opaque backing handles (such as buffer objects or heap indices).
///
/// Readers never block on mutexes and retry transparently if a writer updates the table mid-lookup.
/// Writers serialize against each other through an odd/even sequence counter.
template <typename BackingT, uint32_t MaxRegions = 64>
class GpuAddressMap
{
    static_assert(MaxRegions >= 1 && MaxRegions <= 64, "MaxRegions must fit in a 64-bit occupancy mask");
    static_assert(std::is_trivially_copyable_v<BackingT>, "BackingT must be trivially copyable");

  public:
    static constexpr uint32_t kInvalidSlot = UINT32_MAX;

    struct ResolvedRegion
    {
        BackingT Backing{};
        uint64_t OffsetBytes = 0;
    };

    /// Inserts a non-empty GPU address range `[baseAddress, baseAddress + sizeBytes)`.
    /// Returns the assigned slot index, or `kInvalidSlot` if full, empty, or address-overflowing.
    uint32_t Insert(uint64_t baseAddress, uint64_t sizeBytes, BackingT backing) noexcept
    {
        if (sizeBytes == 0 || baseAddress > std::numeric_limits<uint64_t>::max() - sizeBytes)
            return kInvalidSlot;

        const uint64_t previous = BeginUpdate();
        constexpr uint64_t validMask = []() constexpr noexcept
        {
            if constexpr (MaxRegions == 64)
                return ~uint64_t{0};
            else
                return (uint64_t{1} << MaxRegions) - 1;
        }();
        const uint64_t freeMask = (~m_Occupied) & validMask;
        if (freeMask == 0)
        {
            m_Sequence.store(previous + 2, std::memory_order_release);
            return kInvalidSlot;
        }

        const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
        m_Occupied |= (uint64_t{1} << slot);
        m_Regions[slot].BaseAddress.store(baseAddress, std::memory_order_relaxed);
        m_Regions[slot].SizeBytes.store(sizeBytes, std::memory_order_relaxed);
        m_Regions[slot].Backing.store(backing, std::memory_order_relaxed);

        uint32_t index = m_Count.load(std::memory_order_relaxed);
        m_Count.store(index + 1, std::memory_order_relaxed);
        while (index > 0)
        {
            const uint32_t prevSlot = m_SortedIndices[index - 1].load(std::memory_order_relaxed);
            if (m_Regions[prevSlot].BaseAddress.load(std::memory_order_relaxed) <= baseAddress)
                break;
            m_SortedIndices[index].store(prevSlot, std::memory_order_relaxed);
            --index;
        }
        m_SortedIndices[index].store(slot, std::memory_order_relaxed);
        m_Sequence.store(previous + 2, std::memory_order_release);
        return slot;
    }

    /// Removes the region associated with `slot`. Returns false if `slot` is invalid or unoccupied.
    bool Remove(uint32_t slot) noexcept
    {
        if (slot >= MaxRegions)
            return false;

        const uint64_t previous = BeginUpdate();
        if ((m_Occupied & (uint64_t{1} << slot)) == 0)
        {
            m_Sequence.store(previous + 2, std::memory_order_release);
            return false;
        }

        const uint32_t count = m_Count.load(std::memory_order_relaxed);
        uint32_t index = 0;
        for (; index < count; ++index)
        {
            if (m_SortedIndices[index].load(std::memory_order_relaxed) == slot)
                break;
        }

        if (index < count)
        {
            for (; index + 1 < count; ++index)
            {
                const uint32_t nextSlot = m_SortedIndices[index + 1].load(std::memory_order_relaxed);
                m_SortedIndices[index].store(nextSlot, std::memory_order_relaxed);
            }
            m_Count.store(count - 1, std::memory_order_relaxed);
        }
        m_Occupied &= ~(uint64_t{1} << slot);
        m_Sequence.store(previous + 2, std::memory_order_release);
        return true;
    }

    /// Lock-free lookup of `[gpuAddress, gpuAddress + rangeSizeBytes)` inside a single live region.
    std::optional<ResolvedRegion> Resolve(uint64_t gpuAddress, uint64_t rangeSizeBytes = 1) const noexcept
    {
        for (;;)
        {
            const uint64_t previous = m_Sequence.load(std::memory_order_acquire);
            if ((previous & 1u) != 0)
                continue;

            const uint32_t count = m_Count.load(std::memory_order_relaxed);
            uint32_t first = 0;
            uint32_t last = count;
            while (first < last)
            {
                const uint32_t middle = first + (last - first) / 2;
                const uint32_t midSlot = m_SortedIndices[middle].load(std::memory_order_relaxed);
                const uint64_t midBase = m_Regions[midSlot].BaseAddress.load(std::memory_order_relaxed);
                if (midBase <= gpuAddress)
                    first = middle + 1;
                else
                    last = middle;
            }

            uint64_t base = 0;
            uint64_t size = 0;
            BackingT backing{};
            bool hasCandidate = false;
            if (first > 0)
            {
                const uint32_t candidateSlot = m_SortedIndices[first - 1].load(std::memory_order_relaxed);
                base = m_Regions[candidateSlot].BaseAddress.load(std::memory_order_relaxed);
                size = m_Regions[candidateSlot].SizeBytes.load(std::memory_order_relaxed);
                backing = m_Regions[candidateSlot].Backing.load(std::memory_order_relaxed);
                hasCandidate = true;
            }

            std::atomic_thread_fence(std::memory_order_acquire);
            if (m_Sequence.load(std::memory_order_relaxed) != previous)
                continue;

            if (!hasCandidate || gpuAddress < base)
                return std::nullopt;
            const uint64_t offset = gpuAddress - base;
            if (offset > size || rangeSizeBytes > size - offset)
                return std::nullopt;
            return ResolvedRegion{backing, offset};
        }
    }

    uint32_t Count() const noexcept
    {
        return m_Count.load(std::memory_order_acquire);
    }

  private:
    struct RegionEntry
    {
        std::atomic<uint64_t> BaseAddress{0};
        std::atomic<uint64_t> SizeBytes{0};
        std::atomic<BackingT> Backing{};
    };

    uint64_t BeginUpdate() noexcept
    {
        uint64_t previous = m_Sequence.load(std::memory_order_relaxed);
        for (;;)
        {
            if ((previous & 1u) == 0 &&
                m_Sequence.compare_exchange_weak(previous, previous + 1, std::memory_order_acq_rel,
                                                 std::memory_order_relaxed))
            {
                std::atomic_thread_fence(std::memory_order_release);
                return previous;
            }
            if ((previous & 1u) != 0)
                previous = m_Sequence.load(std::memory_order_relaxed);
        }
    }

    std::array<RegionEntry, MaxRegions> m_Regions{};
    std::array<std::atomic<uint32_t>, MaxRegions> m_SortedIndices{};
    std::atomic<uint64_t> m_Sequence{0};
    std::atomic<uint32_t> m_Count{0};
    uint64_t m_Occupied = 0;
};

} // namespace GameEngine::Rendering
