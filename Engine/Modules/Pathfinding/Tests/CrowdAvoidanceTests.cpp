#include "Pathfinding/FlowField.h"
#include "Pathfinding/OrcaCrowdSolver.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::Pathfinding
{
namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

float32 DistanceXZ(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    const float32 dx = a.x - b.x;
    const float32 dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

Mathematics::Vector3 DesiredVelocityToward(const Mathematics::Vector3& pos,
                                           const Mathematics::Vector3& goal,
                                           float32 speed)
{
    const float32 dx = goal.x - pos.x;
    const float32 dz = goal.z - pos.z;
    const float32 dist = std::sqrt(dx * dx + dz * dz);
    if (dist <= 0.1f)
    {
        return {};
    }
    const float32 desiredSpeed = std::min(speed, dist * 2.0f);
    return {dx / dist * desiredSpeed, 0.0f, dz / dist * desiredSpeed};
}

// ---------- OrcaCrowdSolver Tests ----------

TEST(OrcaCrowdSolverTests, HeadOnSwapAvoidsCollisionAndReachesGoals)
{
    std::vector<OrcaAgent> agents(2);
    agents[0].Id = 1;
    agents[0].Position = {-6.0f, 1.5f, 0.0f};
    agents[0].Velocity = {2.5f, 0.25f, 0.0f};
    agents[0].Radius = 0.5f;
    agents[0].MaxSpeed = 2.5f;
    agents[0].TimeHorizon = 3.0f;

    agents[1].Id = 2;
    agents[1].Position = {6.0f, -0.5f, 0.0f};
    agents[1].Velocity = {-2.5f, 0.0f, 0.0f};
    agents[1].Radius = 0.5f;
    agents[1].MaxSpeed = 2.5f;
    agents[1].TimeHorizon = 3.0f;

    const std::vector<Mathematics::Vector3> goals = {
        {6.0f, 1.5f, 0.0f},
        {-6.0f, -0.5f, 0.0f},
    };

    const float32 dt = 0.05f;
    float32 minSeparation = std::numeric_limits<float32>::infinity();
    float32 maxLateralOffset = 0.0f;

    for (int step = 0; step < 240; ++step)
    {
        for (size_t i = 0; i < agents.size(); ++i)
        {
            agents[i].PreferredVelocity = DesiredVelocityToward(agents[i].Position, goals[i], agents[i].MaxSpeed);
        }

        OrcaCrowdSolver::SolveStep(agents, {}, dt);

        minSeparation = std::min(minSeparation, DistanceXZ(agents[0].Position, agents[1].Position));
        maxLateralOffset = std::max(maxLateralOffset, std::abs(agents[0].Position.z));
        maxLateralOffset = std::max(maxLateralOffset, std::abs(agents[1].Position.z));
    }

    EXPECT_GE(minSeparation, 0.95f); // combined radius = 1.0
    EXPECT_GT(maxLateralOffset, 0.35f);
    EXPECT_LT(DistanceXZ(agents[0].Position, goals[0]), 0.3f);
    EXPECT_LT(DistanceXZ(agents[1].Position, goals[1]), 0.3f);
    // Vertical components must stay untouched.
    EXPECT_FLOAT_EQ(agents[0].Position.y, 1.5f);
    EXPECT_FLOAT_EQ(agents[0].Velocity.y, 0.25f);
    EXPECT_FLOAT_EQ(agents[1].Position.y, -0.5f);
}

TEST(OrcaCrowdSolverTests, CrossingCrowdMaintainsSeparationAndSpeedCap)
{
    constexpr size_t kAgentCount = 8;
    constexpr float32 kStartRadius = 8.0f;
    std::vector<OrcaAgent> agents(kAgentCount);
    std::vector<Mathematics::Vector3> goals(kAgentCount);

    for (size_t i = 0; i < kAgentCount; ++i)
    {
        const float32 angle = (2.0f * kPi * static_cast<float32>(i)) / static_cast<float32>(kAgentCount);
        const float32 x = std::cos(angle) * kStartRadius;
        const float32 z = std::sin(angle) * kStartRadius;

        agents[i].Id = static_cast<uint64>(i + 1);
        agents[i].Position = {x, 0.0f, z};
        agents[i].Radius = 0.5f;
        agents[i].MaxSpeed = 2.5f;
        agents[i].MaxAcceleration = 12.0f;
        agents[i].NeighborDistance = 12.0f;
        agents[i].TimeHorizon = 3.0f;
        goals[i] = {-x, 0.0f, -z};
    }

    const float32 dt = 0.05f;
    float32 minSeparation = std::numeric_limits<float32>::infinity();

    for (int step = 0; step < 300; ++step)
    {
        for (size_t i = 0; i < kAgentCount; ++i)
        {
            agents[i].PreferredVelocity = DesiredVelocityToward(agents[i].Position, goals[i], agents[i].MaxSpeed);
        }

        OrcaCrowdSolver::SolveStep(agents, {}, dt);

        for (size_t i = 0; i < kAgentCount; ++i)
        {
            const float32 speed = std::sqrt(agents[i].Velocity.x * agents[i].Velocity.x +
                                            agents[i].Velocity.z * agents[i].Velocity.z);
            EXPECT_LE(speed, agents[i].MaxSpeed + 1.0e-3f);
            ASSERT_TRUE(std::isfinite(agents[i].Position.x));
            ASSERT_TRUE(std::isfinite(agents[i].Position.z));

            for (size_t j = i + 1; j < kAgentCount; ++j)
            {
                minSeparation = std::min(minSeparation, DistanceXZ(agents[i].Position, agents[j].Position));
            }
        }
    }

    EXPECT_GE(minSeparation, 0.90f); // combined radius = 1.0
    for (size_t i = 0; i < kAgentCount; ++i)
    {
        EXPECT_LT(DistanceXZ(agents[i].Position, goals[i]), 0.5f);
    }
}

TEST(OrcaCrowdSolverTests, StaticObstacleBlocksPenetrationInBothOrientations)
{
    for (bool flipSegment : {false, true})
    {
        OrcaObstacleSegment wall;
        wall.Start = flipSegment ? Mathematics::Vector3{5.0f, 0.0f, 2.0f}
                                 : Mathematics::Vector3{-5.0f, 0.0f, 2.0f};
        wall.End = flipSegment ? Mathematics::Vector3{-5.0f, 0.0f, 2.0f}
                               : Mathematics::Vector3{5.0f, 0.0f, 2.0f};

        std::vector<OrcaAgent> agents(1);
        agents[0].Id = 1;
        agents[0].Position = {0.0f, 0.0f, 0.0f};
        agents[0].Velocity = {0.0f, 0.0f, 2.0f};
        agents[0].PreferredVelocity = {0.8f, 0.0f, 3.0f};
        agents[0].Radius = 0.5f;
        agents[0].MaxSpeed = 3.0f;
        agents[0].TimeHorizonObstacle = 1.5f;

        const float32 dt = 0.05f;
        for (int step = 0; step < 80; ++step)
        {
            OrcaCrowdSolver::SolveStep(agents, std::span<const OrcaObstacleSegment>(&wall, 1), dt);
            EXPECT_LE(agents[0].Position.z, 2.0f - agents[0].Radius + 0.05f);
        }

        // Tangential preference slides smoothly along +X.
        EXPECT_GT(agents[0].Position.x, 2.0f);
    }
}

TEST(OrcaCrowdSolverTests, ObstacleEndpointBypassAndPointObstacle)
{
    OrcaObstacleSegment shortWall{{-1.0f, 0.0f, 3.0f}, {1.0f, 0.0f, 3.0f}};
    OrcaObstacleSegment pointObstacle{{0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, -3.0f}};
    const std::vector<OrcaObstacleSegment> obstacles = {shortWall, pointObstacle};

    std::vector<OrcaAgent> agents(1);
    agents[0].Id = 1;
    agents[0].Position = {0.0f, 0.0f, 0.0f};
    agents[0].PreferredVelocity = {2.5f, 0.0f, 2.5f};
    agents[0].Radius = 0.5f;
    agents[0].MaxSpeed = 3.5f;

    const float32 dt = 0.05f;
    for (int step = 0; step < 60; ++step)
    {
        OrcaCrowdSolver::SolveStep(agents, obstacles, dt);
        EXPECT_TRUE(std::isfinite(agents[0].Position.x));
        EXPECT_TRUE(std::isfinite(agents[0].Position.z));
    }

    // Should clear the right end of the short wall cleanly.
    EXPECT_GT(agents[0].Position.x, 2.0f);
    EXPECT_GT(agents[0].Position.z, 3.5f);
}

TEST(OrcaCrowdSolverTests, AccelerationLimitAndNonMutatingComputeVelocities)
{
    OrcaAgent agent;
    agent.Id = 1;
    agent.Position = {1.0f, 2.0f, 3.0f};
    agent.Velocity = {0.0f, 0.5f, 0.0f};
    agent.PreferredVelocity = {10.0f, 0.0f, 0.0f};
    agent.MaxSpeed = 5.0f;
    agent.MaxAcceleration = 4.0f;

    std::vector<Mathematics::Vector3> velocities;
    OrcaCrowdSolver::ComputeVelocities(std::span<const OrcaAgent>(&agent, 1), {}, 0.25f, velocities);

    ASSERT_EQ(velocities.size(), 1u);
    EXPECT_NEAR(velocities[0].x, 1.0f, 1.0e-4f); // 4.0 * 0.25 = 1.0
    EXPECT_FLOAT_EQ(velocities[0].y, 0.5f);
    EXPECT_FLOAT_EQ(velocities[0].z, 0.0f);
    EXPECT_FLOAT_EQ(agent.Position.x, 1.0f);
    EXPECT_FLOAT_EQ(agent.Position.z, 3.0f);
}

TEST(OrcaCrowdSolverTests, AsymmetricAvoidanceWeightsShiftResponsibility)
{
    std::vector<OrcaAgent> agents(2);
    agents[0].Id = 1;
    agents[0].Position = {-3.0f, 0.0f, 0.0f};
    agents[0].Velocity = {2.0f, 0.0f, 0.0f};
    agents[0].PreferredVelocity = {2.0f, 0.0f, 0.0f};
    agents[0].Radius = 0.5f;
    agents[0].MaxSpeed = 3.0f;
    agents[0].AvoidanceWeight = 0.0f; // stubborn agent does not yield

    agents[1].Id = 2;
    agents[1].Position = {3.0f, 0.0f, 0.0f};
    agents[1].Velocity = {-2.0f, 0.0f, 0.0f};
    agents[1].PreferredVelocity = {-2.0f, 0.0f, 0.0f};
    agents[1].Radius = 0.5f;
    agents[1].MaxSpeed = 3.0f;
    agents[1].AvoidanceWeight = 1.0f; // yielding agent takes full avoidance

    std::vector<Mathematics::Vector3> velocities;
    OrcaCrowdSolver::ComputeVelocities(agents, {}, 0.05f, velocities);

    EXPECT_NEAR(velocities[0].z, 0.0f, 1.0e-4f);
    EXPECT_GT(std::abs(velocities[1].z), 0.1f);
}

TEST(OrcaCrowdSolverTests, PenetratingAgentsSeparateCleanly)
{
    std::vector<OrcaAgent> agents(2);
    agents[0].Id = 1;
    agents[0].Position = {-0.1f, 0.0f, 0.0f};
    agents[0].Radius = 0.5f;
    agents[0].MaxSpeed = 4.0f;
    agents[0].MaxAcceleration = 0.0f;

    agents[1].Id = 2;
    agents[1].Position = {0.1f, 0.0f, 0.0f};
    agents[1].Radius = 0.5f;
    agents[1].MaxSpeed = 4.0f;
    agents[1].MaxAcceleration = 0.0f;

    for (int step = 0; step < 15; ++step)
    {
        OrcaCrowdSolver::SolveStep(agents, {}, 0.05f);
    }

    EXPECT_GE(DistanceXZ(agents[0].Position, agents[1].Position), 0.95f);
}

// ---------- FlowField Tests ----------

TEST(FlowFieldTests, SingleTargetIntegrationCostsAndDirections)
{
    FlowField field(FlowFieldConfig{5, 5, 2.0f, {10.0f, 0.0f, -4.0f}});
    field.BuildSingleTarget(2, 2);

    EXPECT_FLOAT_EQ(field.GetIntegrationCost(2, 2), 0.0f);
    EXPECT_NEAR(field.GetIntegrationCost(3, 2), 1.0f, 1.0e-4f);
    EXPECT_NEAR(field.GetIntegrationCost(2, 0), 2.0f, 1.0e-4f);
    EXPECT_NEAR(field.GetIntegrationCost(3, 3), std::sqrt(2.0f), 1.0e-4f);

    const Mathematics::Vector2 targetDir = field.GetDirection(2, 2);
    EXPECT_FLOAT_EQ(targetDir.x, 0.0f);
    EXPECT_FLOAT_EQ(targetDir.y, 0.0f);

    const Mathematics::Vector2 rightDir = field.GetDirection(4, 2);
    EXPECT_NEAR(rightDir.x, -1.0f, 1.0e-4f);
    EXPECT_NEAR(rightDir.y, 0.0f, 1.0e-4f);

    uint32 cx = 0;
    uint32 cz = 0;
    const Mathematics::Vector3 worldCenter = field.CellToWorldCenter(3, 1);
    EXPECT_TRUE(field.WorldToCell(worldCenter, cx, cz));
    EXPECT_EQ(cx, 3u);
    EXPECT_EQ(cz, 1u);
    EXPECT_NEAR(worldCenter.x, 17.0f, 1.0e-4f);
    EXPECT_NEAR(worldCenter.z, -1.0f, 1.0e-4f);
}

TEST(FlowFieldTests, MultiTargetAssignsNearestGoal)
{
    FlowField field(FlowFieldConfig{9, 3, 1.0f, {0.0f, 0.0f, 0.0f}});
    const std::vector<FlowFieldCell> targets = {{1, 1}, {7, 1}};
    field.Build(targets);

    EXPECT_FLOAT_EQ(field.GetIntegrationCost(1, 1), 0.0f);
    EXPECT_FLOAT_EQ(field.GetIntegrationCost(7, 1), 0.0f);

    // Cell (2, 1) flows left toward (1, 1).
    EXPECT_LT(field.GetDirection(2, 1).x, -0.9f);
    // Cell (6, 1) flows right toward (7, 1).
    EXPECT_GT(field.GetDirection(6, 1).x, 0.9f);
}

TEST(FlowFieldTests, PreventsDiagonalCornerCuttingAndDetectsUnreachable)
{
    FlowField field(FlowFieldConfig{4, 4, 1.0f, {0.0f, 0.0f, 0.0f}});
    // Diagonal wall blocking (1,0) and (0,1) isolates cell (0,0) from the rest of the grid.
    field.SetCost(1, 0, FlowField::kBlockedCost);
    field.SetCost(0, 1, FlowField::kBlockedCost);

    field.BuildSingleTarget(3, 3);

    EXPECT_FALSE(field.IsReachable(0, 0));
    EXPECT_FALSE(field.IsReachable(1, 0));
    EXPECT_FALSE(field.IsReachable(0, 1));
    EXPECT_TRUE(field.IsReachable(1, 1));
    EXPECT_FLOAT_EQ(field.GetDirection(0, 0).x, 0.0f);
    EXPECT_FLOAT_EQ(field.GetDirection(0, 0).y, 0.0f);
}

TEST(FlowFieldTests, HighCostTerrainCausesDetour)
{
    FlowField field(FlowFieldConfig{5, 5, 1.0f, {0.0f, 0.0f, 0.0f}});
    // Mud wall down the center row (z = 2) with a cheap gap at x = 4.
    for (uint32 x = 0; x < 4; ++x)
    {
        field.SetCost(x, 2, 20);
    }

    field.BuildSingleTarget(0, 4);

    // From (0, 0), going straight through mud costs ~20+ while detouring right via x=4 is cheaper.
    EXPECT_LT(field.GetIntegrationCost(0, 0), 20.0f);
    EXPECT_GT(field.GetDirection(0, 0).x, 0.5f);
}

TEST(FlowFieldTests, BilinearSampleDirectionSmoothAndIgnoresBlockedCorners)
{
    FlowField field(FlowFieldConfig{5, 5, 1.0f, {0.0f, 0.0f, 0.0f}});
    field.SetBlocked(2, 1, true);
    field.BuildSingleTarget(4, 2);

    // Sample halfway between (0,2) and (0,3) -> normalized vector pointing roughly toward (+X, 0 or -Z).
    const Mathematics::Vector2 sample = field.SampleDirection({0.5f, 0.0f, 3.0f});
    const float32 len = std::sqrt(sample.x * sample.x + sample.y * sample.y);
    EXPECT_NEAR(len, 1.0f, 1.0e-4f);
    EXPECT_GT(sample.x, 0.5f);

    // Sampling outside grid or directly inside a blocked cell yields zero.
    const Mathematics::Vector2 outOfBounds = field.SampleDirection({-1.0f, 0.0f, 2.0f});
    EXPECT_FLOAT_EQ(outOfBounds.x, 0.0f);
    EXPECT_FLOAT_EQ(outOfBounds.y, 0.0f);

    const Mathematics::Vector2 blocked = field.SampleDirection(field.CellToWorldCenter(2, 1));
    EXPECT_FLOAT_EQ(blocked.x, 0.0f);
    EXPECT_FLOAT_EQ(blocked.y, 0.0f);
}

} // namespace
} // namespace GameEngine::Pathfinding
