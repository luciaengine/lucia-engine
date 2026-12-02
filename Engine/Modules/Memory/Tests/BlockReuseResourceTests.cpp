#include "Memory/BlockReuseResource.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <vector>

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

TEST(BlockReuseResourceTests, EveryReturnedBlockIsHandedOutAgain)
{
    constexpr std::size_t kBlockCount = 64;
    constexpr std::size_t kBlockBytes = 4096;
    constexpr std::size_t kBlockAlignment = 16;
    BlockReuseResource resource;
    std::vector<void*> firstBatch;
    for (std::size_t index = 0; index < kBlockCount; ++index)
        firstBatch.push_back(resource.allocate(kBlockBytes, kBlockAlignment));
    for (void* block : firstBatch)
        resource.deallocate(block, kBlockBytes, kBlockAlignment);

    std::vector<void*> secondBatch;
    for (std::size_t index = 0; index < kBlockCount; ++index)
        secondBatch.push_back(resource.allocate(kBlockBytes, kBlockAlignment));

    std::sort(firstBatch.begin(), firstBatch.end());
    std::sort(secondBatch.begin(), secondBatch.end());
    EXPECT_EQ(firstBatch, secondBatch);
    for (void* block : secondBatch)
        resource.deallocate(block, kBlockBytes, kBlockAlignment);
}
