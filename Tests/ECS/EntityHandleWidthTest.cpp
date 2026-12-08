// Pins the entity handle layout and limits of the build's width: one 32-bit word by default, two
// 32-bit words with GE_ENTITY_HANDLE_64. Each test runs in both widths and states the numbers of the
// width it runs in.

#include "ECS/Entity.h"
#include "ECS/World.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::ECS;

namespace
{

// A world snapshot (World::SerializeWorld, "ECSW" v2) of `slotCount` dead slots, all on the free list,
// each at `version`. The epoch is not the world's, so the restore starts a new run of handles.
std::vector<uint8_t> DeadSlotsSnapshot(uint32_t slotCount, EntityVersion version)
{
    std::vector<uint8_t> bytes;
    const auto append = [&bytes](const auto& value)
    {
        const auto* first = reinterpret_cast<const uint8_t*>(&value);
        bytes.insert(bytes.end(), first, first + sizeof(value));
    };
    append(uint32_t{0x57435345}); // "ECSW"
    append(uint32_t{2});
    append(slotCount);
    append(slotCount);
    append(uint64_t{0x5EED});
    for (uint32_t slot = 0; slot < slotCount; ++slot)
    {
        append(version);
        append(uint32_t{0});
    }
    for (uint32_t slot = slotCount; slot > 0; --slot)
        append(EntityIndex{slot - 1u});
    return bytes;
}

} // namespace

#if GE_ENTITY_HANDLE_64
TEST(EntityHandleWidth, SixtyFourBitHandleIsAnIndexWordAndAVersionWord)
{
    EXPECT_EQ(sizeof(EntityHandle), 8u);
    EXPECT_EQ(sizeof(EntityId), 8u);
    EXPECT_EQ(kMaxEntities, 4'294'967'295u);
    EXPECT_EQ(kMaxEntityVersion, 2'147'483'647u);
    const EntityHandle handle(0x89ABCDEFu, 0x01234567u);
    EXPECT_EQ(handle.Bits(), 0x01234567'89ABCDEFull);
    EXPECT_EQ(std::bit_cast<uint64_t>(handle), handle.Bits()) << "the index word is the low word in memory";
}
#else
TEST(EntityHandleWidth, ThirtyTwoBitHandleIsTwentyIndexBitsAndTwelveVersionBits)
{
    EXPECT_EQ(sizeof(EntityHandle), 4u);
    EXPECT_EQ(sizeof(EntityId), 4u);
    EXPECT_EQ(kMaxEntities, 1'048'576u);
    EXPECT_EQ(kMaxEntityVersion, 4'095u);
    const EntityHandle handle(0xABCDEu, 0x123u);
    EXPECT_EQ(handle.Bits(), 0x123ABCDEu);
    EXPECT_EQ(std::bit_cast<uint32_t>(handle), handle.Bits()) << "the index is the low 20 bits in memory";
}
#endif

TEST(EntityHandleWidth, NullHandleIsAllBitsSetAndRoundTrips)
{
    EXPECT_EQ(EntityHandle{}.Bits(), kInvalidEntity);
    EXPECT_EQ(kInvalidEntity, static_cast<EntityId>(~EntityId{0}));
    EXPECT_FALSE(EntityHandle{}.IsValid());
    EXPECT_FALSE(EntityHandle::FromBits(kInvalidEntity).IsValid());
    const EntityHandle last(static_cast<EntityIndex>(kMaxEntities - 1u), kMaxEntityVersion);
    EXPECT_EQ(EntityHandle::FromBits(last.Bits()), last);
    EXPECT_TRUE(EntityHandle(0u, 0u).IsValid()) << "zeroed memory names slot 0, not the null handle";
}

// A slot issues versions up to kMaxEntityVersion and then retires: the next create takes another slot.
TEST(EntityHandleWidth, ASlotRetiresAfterItsLastVersion)
{
    World world(nullptr);
    world.DeserializeWorld(DeadSlotsSnapshot(1u, static_cast<EntityVersion>(kMaxEntityVersion - 1u)));

    const EntityHandle last = world.CreateEntity();
    ASSERT_TRUE(world.IsValid(last));
    EXPECT_EQ(last.Index, 0u);
    EXPECT_EQ(last.Version, kMaxEntityVersion);
    world.DestroyEntityImmediate(last);

    const EntityHandle next = world.CreateEntity();
    ASSERT_TRUE(world.IsValid(next));
    EXPECT_EQ(next.Index, 1u) << "a slot that issued its last version took another entity";
    EXPECT_FALSE(world.IsValid(last));
}

#if GE_ENTITY_HANDLE_64
// The 32-bit limit is 1,048,576 live entities; a 64-bit world goes past it.
TEST(EntityHandleWidth, SixtyFourBitWorldHoldsMoreEntitiesThanThirtyTwoBitLimit)
{
    constexpr std::size_t kThirtyTwoBitLimit = std::size_t{1} << 20;
    World world(nullptr);
    const std::vector<EntityHandle> entities = world.CreateBatchHandle(kThirtyTwoBitLimit + 1u);
    ASSERT_EQ(entities.size(), kThirtyTwoBitLimit + 1u);
    EXPECT_EQ(world.GetEntityCount(), kThirtyTwoBitLimit + 1u);
    EXPECT_TRUE(world.IsValid(entities.back()));
    EXPECT_EQ(entities.back().Index, kThirtyTwoBitLimit);
}
#endif
