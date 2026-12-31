#include <gtest/gtest.h>

#include "Rendering/Core/GpuAddressMap.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

namespace
{
using GameEngine::Rendering::GpuAddressMap;

TEST(GpuAddressMapTests, OutOfOrderInsertBoundariesAndRemoval)
{
    GpuAddressMap<uint64_t, 8> map;
    EXPECT_EQ(map.Count(), 0u);
    EXPECT_FALSE(map.Resolve(0x1000, 1).has_value());

    // Reject empty and overflowing ranges.
    EXPECT_EQ(map.Insert(0x1000, 0, 1), (GpuAddressMap<uint64_t, 8>::kInvalidSlot));
    EXPECT_EQ(map.Insert(std::numeric_limits<uint64_t>::max() - 4, 16, 2),
              (GpuAddressMap<uint64_t, 8>::kInvalidSlot));

    const uint32_t slotC = map.Insert(0x3000, 0x200, 300);
    const uint32_t slotA = map.Insert(0x1000, 0x100, 100);
    const uint32_t slotB = map.Insert(0x2000, 0x400, 200);
    ASSERT_NE(slotA, (GpuAddressMap<uint64_t, 8>::kInvalidSlot));
    ASSERT_NE(slotB, (GpuAddressMap<uint64_t, 8>::kInvalidSlot));
    ASSERT_NE(slotC, (GpuAddressMap<uint64_t, 8>::kInvalidSlot));
    EXPECT_EQ(map.Count(), 3u);

    const auto startA = map.Resolve(0x1000, 0x100);
    ASSERT_TRUE(startA.has_value());
    EXPECT_EQ(startA->Backing, 100u);
    EXPECT_EQ(startA->OffsetBytes, 0u);

    const auto endB = map.Resolve(0x23FF, 1);
    ASSERT_TRUE(endB.has_value());
    EXPECT_EQ(endB->Backing, 200u);
    EXPECT_EQ(endB->OffsetBytes, 0x3FFu);

    // Zero-length query right at exclusive end is allowed; 1-byte read past end is rejected.
    EXPECT_TRUE(map.Resolve(0x2400, 0).has_value());
    EXPECT_FALSE(map.Resolve(0x2400, 1).has_value());
    EXPECT_FALSE(map.Resolve(0x10FF, 2).has_value());
    EXPECT_FALSE(map.Resolve(0x1800, 1).has_value());

    EXPECT_TRUE(map.Remove(slotB));
    EXPECT_FALSE(map.Remove(slotB));
    EXPECT_FALSE(map.Remove(99));
    EXPECT_EQ(map.Count(), 2u);
    EXPECT_FALSE(map.Resolve(0x2100, 4).has_value());

    const uint32_t slotD = map.Insert(0x2100, 0x80, 400);
    EXPECT_EQ(slotD, slotB);
    EXPECT_EQ(map.Count(), 3u);
    const auto hitD = map.Resolve(0x2140, 0x40);
    ASSERT_TRUE(hitD.has_value());
    EXPECT_EQ(hitD->Backing, 400u);
    EXPECT_EQ(hitD->OffsetBytes, 0x40u);
}

TEST(GpuAddressMapTests, FullCapacityAndSlotReuse)
{
    GpuAddressMap<uint32_t, 64> map;
    std::array<uint32_t, 64> slots{};
    for (uint32_t i = 0; i < 64; ++i)
    {
        slots[i] = map.Insert(0x10000ull + i * 0x100ull, 0x100ull, i + 1);
        ASSERT_NE(slots[i], (GpuAddressMap<uint32_t, 64>::kInvalidSlot));
    }
    EXPECT_EQ(map.Count(), 64u);
    EXPECT_EQ(map.Insert(0x90000ull, 0x100ull, 999), (GpuAddressMap<uint32_t, 64>::kInvalidSlot));

    EXPECT_TRUE(map.Remove(slots[17]));
    const uint32_t reused = map.Insert(0x90000ull, 0x100ull, 999);
    ASSERT_EQ(reused, slots[17]);
    const auto hit = map.Resolve(0x90020ull, 0x10ull);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->Backing, 999u);
    EXPECT_EQ(hit->OffsetBytes, 0x20u);
}

TEST(GpuAddressMapTests, ConcurrentReadersNeverObserveTornRegion)
{
    GpuAddressMap<uint64_t, 64> map;
    constexpr uint64_t kStride = 0x1000ull;
    constexpr uint64_t kSize = 0x800ull;
    constexpr uint32_t kStableCount = 8;
    for (uint32_t i = 0; i < kStableCount; ++i)
    {
        const uint64_t base = 0x100000ull + i * kStride;
        ASSERT_NE(map.Insert(base, kSize, i + 1), (GpuAddressMap<uint64_t, 64>::kInvalidSlot));
    }

    std::atomic<bool> stop{false};
    std::atomic<uint64_t> errors{0};

    std::vector<std::thread> readers;
    readers.reserve(4);
    for (uint32_t t = 0; t < 4; ++t)
    {
        readers.emplace_back([&map, &stop, &errors, t]()
        {
            uint64_t iter = 0;
            while (!stop.load(std::memory_order_relaxed))
            {
                const uint32_t index = static_cast<uint32_t>((iter + t) % kStableCount);
                const uint64_t offset = (iter * 16ull) % (kSize - 16ull);
                const uint64_t addr = 0x100000ull + index * kStride + offset;
                const auto resolved = map.Resolve(addr, 16);
                if (!resolved.has_value() || resolved->Backing != index + 1 || resolved->OffsetBytes != offset)
                {
                    errors.fetch_add(1, std::memory_order_relaxed);
                    break;
                }
                ++iter;
            }
        });
    }

    for (uint32_t i = 0; i < 4000; ++i)
    {
        const uint64_t base = 0x800000ull + (i % 16) * kStride;
        const uint32_t slot = map.Insert(base, kSize, 1000u + (i % 16));
        ASSERT_NE(slot, (GpuAddressMap<uint64_t, 64>::kInvalidSlot));
        ASSERT_TRUE(map.Remove(slot));
    }
    stop.store(true, std::memory_order_relaxed);
    for (std::thread& reader : readers)
        reader.join();

    EXPECT_EQ(errors.load(std::memory_order_relaxed), 0u);
}

} // namespace
