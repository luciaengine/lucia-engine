#include "Rendering/Core/EulerianFlowSolver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using GameEngine::Mathematics::Vector2;
using GameEngine::Mathematics::Vector4;

TEST(EulerianFlowSolver, ComputesLayoutAndDispatchSchedule)
{
    EulerianFlowParams params{};
    params.GridAndCellSize = Vector4(9.0f, 5.0f, 7.0f, 0.125f);
    params.OriginAndDeltaTime = Vector4(0.0f, 0.0f, 0.0f, 0.5f);
    params.InflowAndSpeedLimit = Vector4(0.25f, 0.0f, 0.0f, 0.0f);
    params.Options = Vector4(0.0f, 0.0f, 0.0f, 0.0f);

    std::string error;
    const auto layout = ComputeEulerianFlowLayout(params, &error);
    ASSERT_TRUE(layout.has_value()) << error;
    EXPECT_EQ(layout->CellCount, 315u);
    EXPECT_EQ(layout->GroupCountX, 2u);
    EXPECT_EQ(layout->GroupCountY, 2u);
    EXPECT_EQ(layout->GroupCountZ, 2u);
    EXPECT_EQ(layout->FieldBufferBytes, 315u * 16u);
    EXPECT_EQ(layout->PressureBufferBytes, 315u * 8u);

    const auto schedule = BuildEulerianFlowSchedule(8u);
    ASSERT_EQ(schedule.size(), 11u);
    for (const EulerianFlowDispatch& d : schedule)
    {
        EXPECT_NE(d.ReadVelocitySlot, d.WriteVelocitySlot);
        EXPECT_NE(d.ReadFieldSlot, d.WriteFieldSlot);
        EXPECT_NE(d.ReadPressureSlot, d.WritePressureSlot);
    }
}

TEST(EulerianFlowSolver, RejectsInvalidParameters)
{
    EulerianFlowParams params{};
    params.GridAndCellSize = Vector4(4.0f, 4.0f, 4.0f, 0.1f);
    params.OriginAndDeltaTime = Vector4(0.0f, 0.0f, 0.0f, 0.05f);

    std::string error;
    params.GridAndCellSize.x = 2.0f;
    EXPECT_FALSE(ComputeEulerianFlowLayout(params, &error).has_value());

    params.GridAndCellSize.x = 4.5f;
    EXPECT_FALSE(ComputeEulerianFlowLayout(params, &error).has_value());

    params.GridAndCellSize.x = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ComputeEulerianFlowLayout(params, &error).has_value());

    params.GridAndCellSize.x = 4.0f;
    params.Options.y = 2.0f;
    EXPECT_FALSE(ComputeEulerianFlowLayout(params, &error).has_value());
}

TEST(EulerianFlowSolver, StepPreservesSolidCellsAndAppliesSpeedCap)
{
    EulerianFlowParams params{};
    params.GridAndCellSize = Vector4(5.0f, 5.0f, 5.0f, 0.25f);
    params.OriginAndDeltaTime = Vector4(0.0f, 0.0f, 0.0f, 0.02f);
    params.InflowAndSpeedLimit = Vector4(2.0f, 0.0f, 0.0f, 1.0f);
    params.Options = Vector4(0.0f, 1.0f, 0.0f, 0.0f);

    const auto layout = ComputeEulerianFlowLayout(params);
    ASSERT_TRUE(layout.has_value());
    const uint32 n = layout->CellCount;

    std::vector<Vector4> velocity(n, Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<Vector4> field(n, Vector4(0.0f, 0.0f, 0.0f, 0.0f));
    std::vector<Vector2> pressure(n, Vector2(0.0f, 0.0f));

    // Mark the center cell as a solid obstacle (w < -1.5).
    const uint32 centerIdx = 2u + 5u * (2u + 5u * 2u);
    velocity[centerIdx] = Vector4(0.0f, 0.0f, 0.0f, -2.0f);
    field[centerIdx] = Vector4(1.0f, 0.5f, 0.25f, 1.0f);

    std::string error;
    ASSERT_TRUE(StepEulerianFlowCpu(params, 8u, velocity, field, pressure, &error)) << error;

    EXPECT_FLOAT_EQ(velocity[centerIdx].x, 0.0f);
    EXPECT_FLOAT_EQ(velocity[centerIdx].y, 0.0f);
    EXPECT_FLOAT_EQ(velocity[centerIdx].z, 0.0f);
    EXPECT_FLOAT_EQ(pressure[centerIdx].y, kEulerianFlowSolidPressureMarker);

    for (const Vector4& v : velocity)
    {
        const float speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        EXPECT_LE(speed, 1.001f);
    }
}
