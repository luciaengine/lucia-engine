#include <gtest/gtest.h>

#include "../Source/Metal/MetalMappings.h"
#include "../Source/Metal/MetalSwapchain.h"

using namespace GameEngine::Rendering;

// The scene benchmark reads the present mode from the swapchain Info log line.
// The Metal line uses the Vulkan names, so one parser reads both backends.
TEST(MetalPresentModeLogField, NamesTheDisplaySyncSettingAsAVulkanPresentMode)
{
    EXPECT_EQ(MetalMappings::PresentModeLogField(true), "presentMode=FIFO displayPaced=true");
    EXPECT_EQ(MetalMappings::PresentModeLogField(false), "presentMode=IMMEDIATE displayPaced=false");
}

TEST(MetalSwapchainImmediatePool, AlwaysFindsFreeTextureOutsideInFlightAndPresentingSlots)
{
    for (uint32_t last = 0; last < MetalSwapchain::kPresentTextureCount; ++last)
    {
        for (uint32_t a = 0; a < MetalSwapchain::kPresentTextureCount; ++a)
        {
            for (uint32_t b = 0; b < MetalSwapchain::kPresentTextureCount; ++b)
            {
                for (uint32_t presenting = 0; presenting < MetalSwapchain::kPresentTextureCount; ++presenting)
                {
                    const uint32_t picked = MetalSwapchain::PickFreePresentTexture(last, a, b, presenting);
                    EXPECT_LT(picked, MetalSwapchain::kPresentTextureCount);
                    EXPECT_NE(picked, a);
                    EXPECT_NE(picked, b);
                    EXPECT_NE(picked, presenting);
                }
                const uint32_t pickedIdle =
                    MetalSwapchain::PickFreePresentTexture(last, a, b, MetalSwapchain::kNoPresentTexture);
                EXPECT_LT(pickedIdle, MetalSwapchain::kPresentTextureCount);
                EXPECT_NE(pickedIdle, a);
                EXPECT_NE(pickedIdle, b);
            }
        }
    }
}
