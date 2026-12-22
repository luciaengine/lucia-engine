#include "Rendering/Core/BodyShadeGrid.h"

#include <gtest/gtest.h>

#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using GameEngine::Mathematics::Vector3;

TEST(BodyShadeGrid, EmptyCapsulesReturnUnoccluded)
{
    const BodyShadeGridData grid = BuildBodyShadeGrid({});
    EXPECT_EQ(grid.BodyCount, 0u);
    EXPECT_EQ(grid.CapsuleCount, 0u);
    EXPECT_FLOAT_EQ(EvaluateBodyShadeCpu(grid, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f)), 1.0f);
}

TEST(BodyShadeGrid, DarkensGroundDirectlyUnderCapsuleAndFadesWithDistance)
{
    const BodyShadeCapsule capsules[] = {
        {Vector3(0.0f, 0.25f, 0.0f), Vector3(0.0f, 1.6f, 0.0f), 0.22f, 42u},
    };
    BodyShadeGridConfig config{};
    config.MaxReachMeters = 2.0f;
    config.Strength = 0.8f;
    const BodyShadeGridData grid = BuildBodyShadeGrid(capsules, config);

    ASSERT_EQ(grid.BodyCount, 1u);
    ASSERT_EQ(grid.CapsuleCount, 1u);

    const float under = EvaluateBodyShadeCpu(grid, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    const float mid = EvaluateBodyShadeCpu(grid, Vector3(0.8f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    const float far = EvaluateBodyShadeCpu(grid, Vector3(5.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    const float selfExcluded = EvaluateBodyShadeCpu(grid, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f), 42u);

    EXPECT_LT(under, 0.85f);
    EXPECT_LT(under, mid);
    EXPECT_FLOAT_EQ(far, 1.0f);
    EXPECT_FLOAT_EQ(selfExcluded, 1.0f);
}

TEST(BodyShadeGrid, CapsBodiesAtMaxLimit)
{
    std::vector<BodyShadeCapsule> capsules;
    capsules.reserve(kBodyShadeMaxBodies + 10u);
    for (uint32 i = 0; i < kBodyShadeMaxBodies + 10u; ++i)
    {
        capsules.push_back({
            Vector3(static_cast<float>(i) * 0.5f, 0.2f, 0.0f),
            Vector3(static_cast<float>(i) * 0.5f, 1.5f, 0.0f),
            0.15f,
            i + 1u
        });
    }
    const BodyShadeGridData grid = BuildBodyShadeGrid(capsules);
    EXPECT_EQ(grid.BodyCount, kBodyShadeMaxBodies);
    EXPECT_EQ(grid.CapsuleCount, kBodyShadeMaxBodies);
    EXPECT_EQ(grid.BitmaskStrideWords, 2u);
}
