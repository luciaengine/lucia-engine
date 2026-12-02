#include "Vulkan/VulkanCommandList.h"
#include <vector>
#include <gtest/gtest.h>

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

thread_local std::vector<Draw> s_RecordedDraws;

VKAPI_ATTR void VKAPI_CALL CaptureDraw(VkCommandBuffer, VkBuffer, VkDeviceSize offset, uint32_t count, uint32_t stride)
{
    s_RecordedDraws.push_back({offset, count, stride});
}

TEST(VulkanIndirectDraw, SingleDrawDevicePreservesPaddedOffsetsAboveFourGiB)
{
    constexpr VkDeviceSize kBaseOffset = VkDeviceSize{1} << 32;
    s_RecordedDraws.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, kBaseOffset, 3, 32, 1);
    EXPECT_EQ(s_RecordedDraws, (std::vector<Draw>{{kBaseOffset, 1, 32}, {kBaseOffset + 32, 1, 32}, {kBaseOffset + 64, 1, 32}}));
}

TEST(VulkanIndirectDraw, BatchesUpToTheDeviceLimit)
{
    s_RecordedDraws.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 16, 5, 20, 3);
    EXPECT_EQ(s_RecordedDraws, (std::vector<Draw>{{16, 3, 20}, {76, 2, 20}}));
}

TEST(VulkanIndirectDraw, SupportedBatchRemainsOneCommand)
{
    s_RecordedDraws.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 5, 16, 8);
    EXPECT_EQ(s_RecordedDraws, (std::vector<Draw>{{0, 5, 16}}));
}

TEST(VulkanIndirectDraw, EmptyRangeRecordsNothing)
{
    s_RecordedDraws.clear();
    RecordIndirectDraws(CaptureDraw, VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0, 16, 1);
    EXPECT_TRUE(s_RecordedDraws.empty());
}
} // namespace
} // namespace GameEngine::Rendering
