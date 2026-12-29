#include "PathfindingECS/Crowd/CrowdSteeringSystem.h"

#include "Components/Navigation/NavigationAgent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Pathfinding/FlowField.h"
#include "PathfindingECS/Components/NavigationAgentState.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>

using namespace GameEngine;

TEST(CrowdSteeringSystemTests, ComputesCollisionFreeSteeringForHeadOnAgents)
{
    ECS::World world;
    PathfindingECS::CrowdSteeringSystem system;

    Components::NavigationAgent agentConfig;
    agentConfig.Speed = 4.0f;
    agentConfig.Acceleration = 32.0f;
    agentConfig.Radius = 0.5f;

    Components::Transform tfA = Components::Transform::FromTRS(
        Mathematics::WorldPosition{-3.0, 0.0, 0.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    Components::NavigationAgentState stateA;
    stateA.HasDestination = true;
    stateA.Destination = Mathematics::WorldPosition{3.0, 0.0, 0.0};
    stateA.Velocity = Mathematics::Vector3{4.0f, 0.0f, 0.0f};
    const ECS::EntityHandle entityA = world.Create(agentConfig, tfA).GetHandle();
    *world.GetComponentForWrite<Components::NavigationAgentState>(entityA) = stateA;

    Components::Transform tfB = Components::Transform::FromTRS(
        Mathematics::WorldPosition{3.0, 0.0, 0.0},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    Components::NavigationAgentState stateB;
    stateB.HasDestination = true;
    stateB.Destination = Mathematics::WorldPosition{-3.0, 0.0, 0.0};
    stateB.Velocity = Mathematics::Vector3{-4.0f, 0.0f, 0.0f};
    const ECS::EntityHandle entityB = world.Create(agentConfig, tfB).GetHandle();
    *world.GetComponentForWrite<Components::NavigationAgentState>(entityB) = stateB;

    system.Update(world, 0.1f);

    EXPECT_EQ(system.GetActiveAgentCount(world), 2u);
    const Mathematics::Vector3 velA = system.GetSteeringVelocity(world, entityA);
    const Mathematics::Vector3 velB = system.GetSteeringVelocity(world, entityB);
    EXPECT_GT(velA.Length(), 0.1f);
    EXPECT_GT(velB.Length(), 0.1f);
    // Head-on agents must reduce closing speed (by slowing down and/or deflecting laterally).
    EXPECT_LT(velA.x - velB.x, 7.9f);
    EXPECT_TRUE(std::abs(velA.z) > 0.01f || velA.x < 3.9f);
    EXPECT_TRUE(std::abs(velB.z) > 0.01f || velB.x > -3.9f);
}

TEST(CrowdSteeringSystemTests, SamplesActiveFlowFieldForPreferredVelocity)
{
    ECS::World world;
    PathfindingECS::CrowdSteeringSystem system;

    Pathfinding::FlowFieldConfig cfg;
    cfg.Width = 10u;
    cfg.Height = 10u;
    cfg.CellSize = 1.0f;
    cfg.Origin = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    auto flowField = std::make_shared<Pathfinding::FlowField>(cfg);
    flowField->ClearCosts(1u);
    flowField->BuildSingleTarget(8u, 5u);
    system.SetActiveFlowField(world, flowField);

    Components::NavigationAgent agentConfig;
    agentConfig.Speed = 3.0f;
    agentConfig.Acceleration = 24.0f;
    Components::Transform tf = Components::Transform::FromTRS(
        Mathematics::WorldPosition{1.5, 0.0, 5.5},
        Mathematics::Quaternion::Identity(),
        Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    const ECS::EntityHandle entity = world.Create(agentConfig, tf).GetHandle();

    system.Update(world, 0.1f);

    Mathematics::Vector3 steering{};
    ASSERT_TRUE(system.TryGetSteeringVelocity(world, entity, steering));
    EXPECT_GT(steering.x, 0.5f);
    EXPECT_NEAR(steering.z, 0.0f, 0.25f);
}
