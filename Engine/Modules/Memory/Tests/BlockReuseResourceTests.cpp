#include "Memory/BlockReuseResource.h"

#include <gtest/gtest.h>

#include <array>

using GameEngine::Memory::BlockReuseResource;

TEST(BlockReuseResourceTests, ReturnedBlockServesTheNextRequestOfTheSameSize)
{
    BlockReuseResource resource;
    void* first = resource.allocate(256, 16);
    resource.deallocate(first, 256, 16);

    void* second = resource.allocate(256, 16);

    EXPECT_EQ(first, second);
    resource.deallocate(second, 256, 16);
}

TEST(BlockReuseResourceTests, BlockOfAnotherSizeOrAlignmentIsNotReused)
{
    BlockReuseResource resource;
    void* kept = resource.allocate(256, 16);
    resource.deallocate(kept, 256, 16);

    void* otherSize = resource.allocate(128, 16);
    void* otherAlignment = resource.allocate(256, 64);

    EXPECT_NE(kept, otherSize);
    EXPECT_NE(kept, otherAlignment);
    resource.deallocate(otherSize, 128, 16);
    resource.deallocate(otherAlignment, 256, 64);
}

TEST(BlockReuseResourceTests, KeepsMoreThanOneFreeBlockForASizeClass)
{
    BlockReuseResource resource;
    const std::array firstBatch{resource.allocate(256, 16), resource.allocate(256, 16)};
    for (void* block : firstBatch)
        resource.deallocate(block, 256, 16);

    void* first = resource.allocate(256, 16);
    void* second = resource.allocate(256, 16);

    EXPECT_NE(first, second);
    EXPECT_TRUE(first == firstBatch[0] || first == firstBatch[1]);
    EXPECT_TRUE(second == firstBatch[0] || second == firstBatch[1]);
    resource.deallocate(first, 256, 16);
    resource.deallocate(second, 256, 16);
}
