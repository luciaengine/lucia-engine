#include "DDGICaseKernel.h"
#include "TestDeviceHelper.h"
#include <gtest/gtest.h>

TEST(LightFunctions, ProjectsDirectionsAndEvaluatesTheAuthoredWaterPattern)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No graphics device available";
    DDGICaseKernel kernel;
    std::string error;
    ASSERT_TRUE(kernel.Load(*device, "light_function_projection_test", error)) << error;
    using Value = DDGICaseKernel::Result;
    const std::vector<Value> inputs{
        {0, 0, 0, 0}, {0, 0, 0, 3}, {0, 0, 2, 2}, {0, 0, -2, 2},
        {0.375f, 0, 1, 2}, {0, 0, 1, 1}, {0, 0, -1, 1}, {0, 0, 0, 1},
    };
    const std::vector<Value> expected{
        {1, 1, 1, 1}, {0.18f, 0.35f, 0.45f, 1}, {0.5f, 0.5f, 1, 1}, {0.5f, 0.5f, 0, 1},
        {0.75f, 0.5f, 1, 1}, {0.5f, 0.5f, 1, 1}, {1, 1, 1, 1}, {0.5f, 0.5f, 0, 1},
    };
    const auto actual = kernel.Run(inputs);
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < expected.size(); ++i)
        for (size_t channel = 0; channel < 4; ++channel)
            EXPECT_NEAR(actual[i][channel], expected[i][channel], 1e-4f) << i << " channel " << channel;
}
