#include "Vulkan/VulkanCommandList.h"
#include <gtest/gtest.h>
#include <vector>

namespace GameEngine::Rendering
{
namespace
{
struct Draw
{
    VkDeviceSize Offset;
    uint32_t Count;
    uint32_t Stride;
    bool operator==(const Draw&) const = default;
};

thread_local std::vector<Draw> recorded;

VKAPI_ATTR void VKAPI_CALL CaptureDraw(VkCommandBuffer, VkBuffer, VkDeviceSize offset, uint32_t count, uint32_t stride)
{
    recorded.push_back({offset, count, stride});
}

TEST(VulkanIndirectDraw, SingleDrawDevicePreservesPaddedOffsetsAboveFourGiB)
{
    constexpr VkDeviceSize offset = VkDeviceSize{1} << 32;
    recorded.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, offset, 3, 32, 1);
    EXPECT_EQ(recorded, (std::vector<Draw>{{offset, 1, 32}, {offset + 32, 1, 32}, {offset + 64, 1, 32}}));
}

TEST(VulkanIndirectDraw, BatchesUpToTheDeviceLimit)
{
    recorded.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 16, 5, 20, 3);
    EXPECT_EQ(recorded, (std::vector<Draw>{{16, 3, 20}, {76, 2, 20}}));
}

TEST(VulkanIndirectDraw, SupportedBatchRemainsOneCommand)
{
    recorded.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 5, 16, 8);
    EXPECT_EQ(recorded, (std::vector<Draw>{{0, 5, 16}}));
}

TEST(VulkanIndirectDraw, EmptyRangeRecordsNothing)
{
    recorded.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0, 16, 1);
    EXPECT_TRUE(recorded.empty());
}
} // namespace
} // namespace GameEngine::Rendering
