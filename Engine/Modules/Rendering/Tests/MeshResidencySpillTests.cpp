#include "Rendering/Core/MeshResidencySpill.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <unordered_map>
#include <vector>

namespace GameEngine::Rendering
{
namespace
{

TEST(MeshResidencySpill, TempSpillStoreRoundTripsCompressesDetectsCorruptionAndCleansUp)
{
    std::filesystem::path spillPath;
    {
        TempSpillStore store;
        std::vector<uint8_t> payload(4096, 0x2Au);
        payload[17] = 0x99u;
        payload[2048] = 0x55u;
        payload[4095] = 0x7Eu;

        const SpillHandle h = store.Spill(payload);
        ASSERT_TRUE(h.IsValid());
        EXPECT_LT(h.StoredBytes, h.OriginalBytes);
        EXPECT_TRUE(store.UsingDiskFile());
        spillPath = store.BackingFilePath();
        EXPECT_TRUE(std::filesystem::exists(spillPath));

        std::vector<uint8_t> restored;
        ASSERT_TRUE(store.Restore(h, restored));
        EXPECT_EQ(restored, payload);

        store.CorruptRecordChecksumForTesting(h);
        EXPECT_FALSE(store.Restore(h, restored));

        store.Release(h);
        EXPECT_EQ(store.SpilledRecordCount(), 0u);
    }
    if (!spillPath.empty())
    {
        EXPECT_FALSE(std::filesystem::exists(spillPath));
    }
}

TEST(MeshResidencySpill, SurfaceRowTableDeduplicatesRefCountsAndReusesFreedSlots)
{
    SurfaceRowTable table;
    const SurfaceRowDesc wood{0xFF885533u, 180u, 0u, 4u, 20u, 0u, 0u};
    const SurfaceRowDesc stone{0xFF777777u, 210u, 0u, 5u, 40u, 1u, 0u};

    SurfaceRowLease a = table.Acquire(wood);
    SurfaceRowLease b = table.Acquire(wood);
    SurfaceRowLease c = table.Acquire(stone);

    EXPECT_EQ(a.RowIndex(), b.RowIndex());
    EXPECT_NE(a.RowIndex(), c.RowIndex());
    EXPECT_EQ(table.ActiveRowCount(), 2u);
    EXPECT_EQ(table.ConsumeDirtyRows().size(), 2u);

    const uint32_t freedSlot = c.RowIndex();
    c.Reset();
    EXPECT_EQ(table.ActiveRowCount(), 1u);

    SurfaceRowLease d = table.Acquire(SurfaceRowDesc{0xFF112233u, 50u, 250u, 9u, 0u, 0u, 0u});
    EXPECT_EQ(d.RowIndex(), freedSlot);
    EXPECT_EQ(table.Capacity(), 2u);
}

TEST(MeshResidencySpill, LodResidencyControllerAppliesHysteresisBudgetAndCoarsestProtection)
{
    TempSpillStore spill(/*forceMemoryOnly=*/true);
    LodResidencyConfig cfg{};
    cfg.BringBackMultiplier = 1.15f;
    cfg.ParkMultiplier = 1.35f;
    LodResidencyController controller(cfg);

    std::unordered_map<uint64_t, std::vector<uint8_t>> cpuCopies;
    cpuCopies[1] = std::vector<uint8_t>(256, 0xABu);

    LodResidencySet set{};
    set.SetId = 1u;
    set.WorldPosition = {0.0f, 0.0f, 0.0f};
    set.Levels = {
        LodLevelEntry{100.0f, 1024u, true, {}}, // Fine LOD0 (park > 135, bring back <= 115)
        LodLevelEntry{500.0f, 128u, true, {}},  // Coarsest fallback (never evicted)
    };
    controller.RegisterSet(set);

    auto onEvict = [&](uint64_t id, uint32_t lvl) {
        EXPECT_EQ(lvl, 0u);
        return cpuCopies.at(id);
    };
    std::vector<uint8_t> restoredPayload;
    auto onRestore = [&](uint64_t, uint32_t lvl, std::span<const uint8_t> bytes) {
        EXPECT_EQ(lvl, 0u);
        restoredPayload.assign(bytes.begin(), bytes.end());
    };

    // Inside hysteresis band (125m): stays resident.
    EXPECT_EQ(controller.Update(125.0f, 0.0f, 0.0f, 1u, spill, onEvict, onRestore).EvictedLevels, 0u);

    // Beyond park threshold (150m): fine LOD0 evicted, coarsest stays resident.
    const LodResidencyStep evictStep = controller.Update(150.0f, 0.0f, 0.0f, 1u, spill, onEvict, onRestore);
    EXPECT_EQ(evictStep.EvictedLevels, 1u);
    EXPECT_EQ(controller.ResidentGpuBytes(), 128u);

    // Move back into hysteresis band (125m): stays evicted (no thrashing).
    EXPECT_EQ(controller.Update(125.0f, 0.0f, 0.0f, 1u, spill, onEvict, onRestore).RestoredLevels, 0u);

    // Move inside bring-back threshold (110m): restored bit-exactly.
    const LodResidencyStep restoreStep = controller.Update(110.0f, 0.0f, 0.0f, 1u, spill, onEvict, onRestore);
    EXPECT_EQ(restoreStep.RestoredLevels, 1u);
    EXPECT_EQ(restoredPayload, cpuCopies[1]);
    EXPECT_EQ(controller.ResidentGpuBytes(), 1152u);
}

} // namespace
} // namespace GameEngine::Rendering
