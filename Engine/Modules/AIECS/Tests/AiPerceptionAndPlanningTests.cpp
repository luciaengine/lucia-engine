#include "AIECS/AiPerceptionAndPlanningSystem.h"
#include "AIECS/Components/AiAgent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

using namespace GameEngine;

TEST(AiPerceptionAndPlanningTests, TracksSightConeAndVisibleEntities)
{
    ECS::World world;
    AIECS::AiPerceptionAndPlanningSystem system;

    Components::Transform observerTransform =
        Components::Transform::FromTRS(Mathematics::WorldPosition{0.0, 0.0, 0.0},
                                       Mathematics::Quaternion::Identity(),
                                       Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    const ECS::EntityHandle observer = world.Create(observerTransform, Components::AiAgent{}).GetHandle();

    Components::Transform frontTransform =
        Components::Transform::FromTRS(Mathematics::WorldPosition{0.0, 0.0, 8.0},
                                       Mathematics::Quaternion::Identity(),
                                       Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    const ECS::EntityHandle frontTarget = world.Create(frontTransform).GetHandle();

    Components::Transform rearTransform =
        Components::Transform::FromTRS(Mathematics::WorldPosition{0.0, 0.0, -8.0},
                                       Mathematics::Quaternion::Identity(),
                                       Mathematics::Vector3{1.0f, 1.0f, 1.0f});
    const ECS::EntityHandle rearTarget = world.Create(rearTransform).GetHandle();

    AI::PerceptionConfig config;
    config.SightRange = 20.0f;
    config.SightHalfAngleDegrees = 45.0f;
    config.PeripheralHalfAngleDegrees = 60.0f;
    config.IgnoreSameTeam = true;
    system.SetSensorConfig(world, observer, config, 0u);
    system.SetTargetProfile(world, frontTarget, 1u, 1.0f);
    system.SetTargetProfile(world, rearTarget, 1u, 1.0f);

    system.Update(world, 0.5f);

    const std::vector<ECS::EntityHandle> visible = system.QueryVisibleEntities(world, observer);
    ASSERT_EQ(visible.size(), 1u);
    EXPECT_EQ(visible[0], frontTarget);

    const AI::AgentAwarenessState* awareness = system.GetAgentAwareness(world, observer);
    ASSERT_NE(awareness, nullptr);
    EXPECT_TRUE(awareness->HasLineOfSight);
    EXPECT_GT(awareness->Awareness, 0.0f);
}

TEST(AiPerceptionAndPlanningTests, ProcessesReportedNoiseEvents)
{
    ECS::World world;
    AIECS::AiPerceptionAndPlanningSystem system;

    const ECS::EntityHandle observer =
        world.Create(Components::Transform{}, Components::AiAgent{}).GetHandle();
    const ECS::EntityHandle source = world.Create(Components::Transform{}).GetHandle();

    AI::PerceptionConfig config;
    config.HearingRange = 18.0f;
    config.HearingSensitivity = 1.0f;
    config.IgnoreSameTeam = true;
    system.SetSensorConfig(world, observer, config, 0u);

    system.ReportNoiseEvent(world, source, Mathematics::Vector3{0.0f, 0.0f, -5.0f}, 12.0f, 1.0f, 1u);
    system.Update(world, 0.25f);

    const AI::AgentAwarenessState* awareness = system.GetAgentAwareness(world, observer);
    ASSERT_NE(awareness, nullptr);
    EXPECT_TRUE(awareness->HeardStimulusThisStep);
    EXPECT_EQ(awareness->LastStimulusSourceId, source.Bits());
    EXPECT_GT(awareness->LastHearingStrength, 0.0f);
}

TEST(AiPerceptionAndPlanningTests, EvaluatesGoapAndHtnPlans)
{
    constexpr uint32 kHasWeapon = 0u;
    constexpr uint32 kTargetDown = 1u;

    AI::GoapWorldState start;
    start.Set(kHasWeapon, false);
    start.Set(kTargetDown, false);

    AI::GoapWorldState goal;
    goal.Set(kTargetDown, true);

    AI::GoapAction pickup;
    pickup.Name = "Pickup";
    pickup.Cost = 1.0f;
    pickup.Preconditions.Set(kHasWeapon, false);
    pickup.Effects.Set(kHasWeapon, true);

    AI::GoapAction attack;
    attack.Name = "Attack";
    attack.Cost = 2.0f;
    attack.Preconditions.Set(kHasWeapon, true);
    attack.Effects.Set(kTargetDown, true);

    const std::array<AI::GoapAction, 2> actions{pickup, attack};
    const AI::GoapPlanResult goap = AIECS::AiPerceptionAndPlanningSystem::EvaluateGoapPlan(start, goal, actions);
    ASSERT_TRUE(goap.Found);
    ASSERT_EQ(goap.ActionIndices.size(), 2u);
    EXPECT_EQ(goap.ActionIndices[0], 0u);
    EXPECT_EQ(goap.ActionIndices[1], 1u);

    AI::HtnDomain domain;
    AI::HtnPrimitiveTask move;
    move.Name = "Move";
    const uint32 moveIdx = domain.AddPrimitive(std::move(move));

    AI::HtnCompoundTask root;
    root.Name = "Root";
    AI::HtnMethod method;
    method.Name = "DoMove";
    method.Subtasks.push_back(AI::HtnTaskRef::Primitive(moveIdx));
    root.Methods.push_back(std::move(method));
    const uint32 rootIdx = domain.AddCompound(std::move(root));

    const AI::HtnPlanResult htn =
        AIECS::AiPerceptionAndPlanningSystem::EvaluateHtnPlan(domain, AI::HtnWorldState{}, rootIdx);
    ASSERT_TRUE(htn.Found);
    ASSERT_EQ(htn.PrimitiveTaskIndices.size(), 1u);
    EXPECT_EQ(htn.PrimitiveTaskIndices[0], moveIdx);
}
