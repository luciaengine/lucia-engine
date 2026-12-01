#include "Memory/BlockReuseResource.h"

#include <gtest/gtest.h>

#include <deque>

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

TEST(BlockReuseResourceTests, DequeReusesItsBlocksAcrossBatches)
{
    constexpr int kBatchSize = 4096;
    BlockReuseResource resource;
    std::pmr::deque<int> queue(&resource);
    for (int value = 0; value < kBatchSize; ++value)
        queue.push_back(value);
    const int* firstBatchFront = &queue.front();
    while (!queue.empty())
        queue.pop_front();
    queue.shrink_to_fit();

    for (int value = 0; value < kBatchSize; ++value)
        queue.push_back(value);

    bool reusedFirstBlock = false;
    for (const int& value : queue)
        reusedFirstBlock = reusedFirstBlock || (&value == firstBatchFront);
    EXPECT_TRUE(reusedFirstBlock);
}
