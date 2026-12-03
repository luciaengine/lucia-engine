#include "DDGICaseKernel.h"
#include "TestDeviceHelper.h"
#include <gtest/gtest.h>

namespace
{
TEST(MaterialNodeEdges, EvaluatesAuthoredInputsOnDevice)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No graphics device available";
    DDGICaseKernel kernel;
    std::string error;
    ASSERT_TRUE(kernel.Load(*device, "material_node_edges_test", error)) << error;

    using Value = DDGICaseKernel::Result;
    struct Example
    {
        const char* Name;
        Value Input;
        Value Expected;
    };
    const Example examples[] = {
        {"Smooth Step at equal edges", {2, 2, 2, 0}, {1, 1, 1, 1}},
        {"Smooth Step descending", {1, 0, 0.25f, 0}, {0.84375f, 0.84375f, 0.84375f, 1}},
        {"Distance Fade at equal edges", {2, 2, 2, 1}, {1, 1, 1, 1}},
        {"Distance Fade descending", {1, 0, 0.25f, 1}, {0.84375f, 0.84375f, 0.84375f, 1}},
        {"Smooth Step below coincident edges", {2, 2, 1, 0}, {0, 0, 0, 1}},
        {"Smooth Step ascending", {0, 1, 0.25f, 0}, {0.15625f, 0.15625f, 0.15625f, 1}},
        {"Normalize nonzero displacement", {0, 2, 0, 2}, {0, 1, 0, 1}},
        {"Reflect with a surface normal", {1, 0, 0, 3}, {-1, 0, 0, 1}},
        {"Refract at normal incidence", {-1, 0, 0, 4}, {1, 0, 0, 1}},
        {"Normalize zero displacement", {0, 0, 0, 2}, {0, 0, 0, 1}},
        {"Reflect with no surface normal", {0, 0, 0, 3}, {1, 0, 0, 1}},
        {"Refract with no surface normal", {0, 0, 0, 4}, {1, 0, 0, 1}},
        {"Transform zero normal", {0, 0, 0, 5}, {0, 0, 0, 1}},
        {"Transform zero direction", {0, 0, 0, 6}, {0, 0, 0, 1}},
        {"Power with negative base and odd exponent", {-2, 3, 0, 7}, {-8, -8, -8, 1}},
        {"Power with negative base and negative even exponent", {-2, -2, 0, 7}, {0.25f, 0.25f, 0.25f, 1}},
        {"Triplanar normalized projection weights", {0.01f, 0, 0, 8}, {1, 0, 0, 1}},
    };
    std::vector<Value> inputs;
    for (const auto& example : examples)
        inputs.push_back(example.Input);
    const auto results = kernel.Run(inputs);
    ASSERT_EQ(results.size(), inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i)
    {
        SCOPED_TRACE(examples[i].Name);
        for (size_t channel = 0; channel < 4; ++channel)
            EXPECT_NEAR(results[i][channel], examples[i].Expected[channel], 1e-5f);
    }
}
}
