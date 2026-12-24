#include "Components/Rendering/Camera.h"
#include "Components/Transform.h"
#include "Components/World/UpdateBudgetTarget.h"
#include "Components/World/UpdatePriority.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/World/UpdateBudget.h"
#include "Engine/World/UpdateBudgetSystem.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

using namespace GameEngine;
using GameEngine::Components::Camera;
using GameEngine::Components::Transform;
using GameEngine::Components::UpdateBudget;
using GameEngine::Components::UpdateBudgetGroup;
using GameEngine::Components::UpdateBudgetTarget;
using GameEngine::Components::UpdateGroupBudget;
using GameEngine::Components::UpdatePriority;
using GameEngine::Components::UpdateTier;
using GameEngine::Engine::WorldSystems::UpdateBudgetSystem;

namespace
{

Transform MakeTransform(float64 x, float64 y, float64 z, const Quaternion& rotation = Quaternion::Identity())
{
    return Transform::FromTRS(Mathematics::WorldPosition{x, y, z}, rotation, Mathematics::Vector3{1.0f, 1.0f, 1.0f});
}

ECS::EntityHandle CreateCamera(ECS::World& world, float64 x, float64 y, float64 z,
                               const Quaternion& rotation = Quaternion::Identity())
{
    return world.Create<Camera, Transform>(Camera{}, MakeTransform(x, y, z, rotation)).GetHandle();
}

ECS::EntityHandle CreateTarget(ECS::World& world, const UpdateBudgetTarget& target, float64 x, float64 y, float64 z)
{
    return world.Create<UpdateBudgetTarget, Transform>(target, MakeTransform(x, y, z)).GetHandle();
}

} // namespace

TEST(UpdateBudgetSystem, ScoresDistanceAndOffscreenPenaltyAgainstForwardPlusZ)
{
    ECS::World world;
    UpdateBudgetSystem system;
    // Camera at origin looking toward +Z (Lucia's left-handed forward axis).
    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget target{};
    target.Group = UpdateBudgetGroup::Character;
    target.MaxDistance = 100.0f;
    target.OffscreenPenalty = 0.5f;

    const ECS::EntityHandle inFront = CreateTarget(world, target, 0.0, 0.0, 50.0);
    const ECS::EntityHandle behind = CreateTarget(world, target, 0.0, 0.0, -50.0);

    UpdateBudgetTarget keepBehind = target;
    keepBehind.KeepImportantOffscreen = true;
    const ECS::EntityHandle kept = CreateTarget(world, keepBehind, 0.0, 0.0, -50.0);

    system.Update(world, 1.0f / 60.0f);

    const UpdatePriority* frontPrio = world.GetComponent<UpdatePriority>(inFront);
    const UpdatePriority* behindPrio = world.GetComponent<UpdatePriority>(behind);
    const UpdatePriority* keptPrio = world.GetComponent<UpdatePriority>(kept);
    ASSERT_NE(frontPrio, nullptr);
    ASSERT_NE(behindPrio, nullptr);
    ASSERT_NE(keptPrio, nullptr);

    EXPECT_NEAR(frontPrio->Score, 0.5f, 1e-4f);
    EXPECT_NEAR(behindPrio->Score, 0.25f, 1e-4f);
    EXPECT_NEAR(keptPrio->Score, 0.5f, 1e-4f);
    EXPECT_LT(behindPrio->Score, frontPrio->Score);
}

TEST(UpdateBudgetSystem, NoActiveCamerasKeepsTargetsAtFullScore)
{
    ECS::World world;
    UpdateBudgetSystem system;

    Camera paused{};
    paused.WorldDrawingPaused = true;
    world.Create<Camera, Transform>(paused, MakeTransform(0.0, 0.0, 0.0));

    UpdateBudgetTarget target{};
    target.MaxDistance = 50.0f;
    const ECS::EntityHandle entity = CreateTarget(world, target, 0.0, 0.0, 500.0);

    system.Update(world, 1.0f / 60.0f);

    const UpdatePriority* prio = world.GetComponent<UpdatePriority>(entity);
    ASSERT_NE(prio, nullptr);
    EXPECT_FLOAT_EQ(prio->Score, 1.0f);
    EXPECT_EQ(prio->Tier, UpdateTier::Full);
    EXPECT_EQ(prio->TickDivider, 1u);
}

TEST(UpdateBudgetSystem, PreservesDoublePrecisionAtLargeWorldCoordinates)
{
    ECS::World world;
    UpdateBudgetSystem system;

    constexpr float64 kOffset = 200000.0;
    CreateCamera(world, kOffset, 0.0, kOffset);

    UpdateBudgetTarget target{};
    target.MaxDistance = 100.0f;
    const ECS::EntityHandle near = CreateTarget(world, target, kOffset, 0.0, kOffset + 10.0);
    const ECS::EntityHandle far = CreateTarget(world, target, kOffset, 0.0, kOffset + 80.0);

    system.Update(world, 1.0f / 60.0f);

    const UpdatePriority* nearPrio = world.GetComponent<UpdatePriority>(near);
    const UpdatePriority* farPrio = world.GetComponent<UpdatePriority>(far);
    ASSERT_NE(nearPrio, nullptr);
    ASSERT_NE(farPrio, nullptr);

    EXPECT_NEAR(nearPrio->Score, 0.9f, 1e-4f);
    EXPECT_NEAR(farPrio->Score, 0.2f, 1e-4f);
}

TEST(UpdateBudgetSystem, EnforcesHardPerGroupBudgetCapsDeterministically)
{
    ECS::World world;
    UpdateBudget budget = UpdateBudget::Default();
    UpdateGroupBudget& characters = budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)];
    characters.MaxFull = 4u;
    characters.MaxReduced = 6u;
    characters.MaxMinimal = 5u;
    world.SetSingleton(budget);

    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget target{};
    target.Group = UpdateBudgetGroup::Character;
    target.MaxDistance = 100.0f;

    std::vector<ECS::EntityHandle> entities;
    // Place 20 close entities so distance alone would put every one in Full.
    for (int index = 0; index < 20; ++index)
        entities.push_back(CreateTarget(world, target, 0.0, 0.0, 5.0));

    UpdateBudgetSystem system;
    system.Update(world, 1.0f / 60.0f);

    std::array<uint32, 4> counts{};
    for (size_t rank = 0; rank < entities.size(); ++rank)
    {
        const UpdatePriority* prio = world.GetComponent<UpdatePriority>(entities[rank]);
        ASSERT_NE(prio, nullptr);
        EXPECT_EQ(prio->GroupRank, static_cast<uint32>(rank));
        ++counts[static_cast<size_t>(prio->Tier)];
    }

    EXPECT_EQ(counts[static_cast<size_t>(UpdateTier::Full)], 4u);
    EXPECT_EQ(counts[static_cast<size_t>(UpdateTier::Reduced)], 6u);
    EXPECT_EQ(counts[static_cast<size_t>(UpdateTier::Minimal)], 5u);
    EXPECT_EQ(counts[static_cast<size_t>(UpdateTier::Dormant)], 5u);
}

TEST(UpdateBudgetSystem, PriorityBiasPromotesBossAboveNearbyMinions)
{
    ECS::World world;
    UpdateBudget budget = UpdateBudget::Default();
    budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)].MaxFull = 1u;
    budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)].MaxReduced = 4u;
    world.SetSingleton(budget);

    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget minionTarget{};
    minionTarget.Group = UpdateBudgetGroup::Ai;
    minionTarget.MaxDistance = 100.0f;
    const ECS::EntityHandle minion = CreateTarget(world, minionTarget, 0.0, 0.0, 2.0);

    UpdateBudgetTarget bossTarget = minionTarget;
    bossTarget.PriorityBias = 0.75f;
    const ECS::EntityHandle boss = CreateTarget(world, bossTarget, 0.0, 0.0, -60.0);

    UpdateBudgetSystem system;
    system.Update(world, 1.0f / 60.0f);

    const UpdatePriority* bossPrio = world.GetComponent<UpdatePriority>(boss);
    const UpdatePriority* minionPrio = world.GetComponent<UpdatePriority>(minion);
    ASSERT_NE(bossPrio, nullptr);
    ASSERT_NE(minionPrio, nullptr);

    EXPECT_EQ(bossPrio->GroupRank, 0u);
    EXPECT_EQ(bossPrio->Tier, UpdateTier::Full);
    EXPECT_EQ(minionPrio->GroupRank, 1u);
    EXPECT_EQ(minionPrio->Tier, UpdateTier::Reduced);
}

TEST(UpdateBudgetSystem, OverrideEnabledAndDisabledEntitiesBehaveCorrectly)
{
    ECS::World world;
    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget forced{};
    forced.MaxDistance = 50.0f;
    forced.OverrideEnabled = true;
    forced.ForcedTier = UpdateTier::Full;
    const ECS::EntityHandle forcedEntity = CreateTarget(world, forced, 0.0, 0.0, 500.0);

    UpdateBudgetTarget disabledTarget{};
    disabledTarget.MaxDistance = 50.0f;
    const ECS::EntityHandle disabledEntity = CreateTarget(world, disabledTarget, 0.0, 0.0, 1.0);
    world.AddComponentImmediate(disabledEntity, ECS::Disabled{});

    UpdateBudgetSystem system;
    system.Update(world, 1.0f / 60.0f);

    const UpdatePriority* forcedPrio = world.GetComponent<UpdatePriority>(forcedEntity);
    ASSERT_NE(forcedPrio, nullptr);
    EXPECT_EQ(forcedPrio->Tier, UpdateTier::Full);
    EXPECT_EQ(forcedPrio->TickDivider, 1u);
    EXPECT_TRUE(forcedPrio->DueThisFrame);

    EXPECT_EQ(world.GetComponent<UpdatePriority>(disabledEntity), nullptr);
}

TEST(UpdateBudgetSystem, StaggersDueThisFrameAcrossFrames)
{
    ECS::World world;
    UpdateBudget budget = UpdateBudget::Default();
    UpdateGroupBudget& ai = budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Ai)];
    ai.MaxFull = 0u;
    ai.MaxReduced = 8u;
    ai.ReducedTickDivider = 2u;
    world.SetSingleton(budget);

    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget target{};
    target.Group = UpdateBudgetGroup::Ai;
    target.MaxDistance = 100.0f;

    std::vector<ECS::EntityHandle> entities;
    for (int index = 0; index < 4; ++index)
        entities.push_back(CreateTarget(world, target, 0.0, 0.0, 10.0));

    UpdateBudgetSystem system;
    std::vector<int> dueCounts(entities.size(), 0);
    for (int frame = 0; frame < 4; ++frame)
    {
        system.Update(world, 1.0f / 60.0f);
        for (size_t i = 0; i < entities.size(); ++i)
        {
            const UpdatePriority* prio = world.GetComponent<UpdatePriority>(entities[i]);
            ASSERT_NE(prio, nullptr);
            EXPECT_EQ(prio->Tier, UpdateTier::Reduced);
            EXPECT_EQ(prio->TickDivider, 2u);
            if (prio->DueThisFrame)
                ++dueCounts[i];
        }
    }

    for (const int count : dueCounts)
        EXPECT_EQ(count, 2);
}

TEST(UpdateBudgetSystem, ParallelPathHandlesLargeTargetCounts)
{
    ECS::World world;
    UpdateBudget budget = UpdateBudget::Handheld();
    world.SetSingleton(budget);
    CreateCamera(world, 0.0, 0.0, 0.0);

    UpdateBudgetTarget target{};
    target.Group = UpdateBudgetGroup::Character;
    target.MaxDistance = 200.0f;

    std::vector<ECS::EntityHandle> entities;
    for (int index = 0; index < 128; ++index)
        entities.push_back(CreateTarget(world, target, static_cast<float64>(index % 8), 0.0, static_cast<float64>(index)));

    UpdateBudgetSystem system;
    system.Update(world, 1.0f / 60.0f);

    uint32 fullCount = 0u;
    uint32 reducedCount = 0u;
    uint32 minimalCount = 0u;
    for (const ECS::EntityHandle entity : entities)
    {
        const UpdatePriority* prio = world.GetComponent<UpdatePriority>(entity);
        ASSERT_NE(prio, nullptr);
        if (prio->Tier == UpdateTier::Full)
            ++fullCount;
        else if (prio->Tier == UpdateTier::Reduced)
            ++reducedCount;
        else if (prio->Tier == UpdateTier::Minimal)
            ++minimalCount;
    }

    EXPECT_EQ(fullCount, budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)].MaxFull);
    EXPECT_EQ(reducedCount, budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)].MaxReduced);
    EXPECT_EQ(minimalCount, budget.Groups[static_cast<size_t>(UpdateBudgetGroup::Character)].MaxMinimal);
}

TEST(UpdateBudgetSystem, DeviceTierPresetsScaleMonotonically)
{
    const UpdateBudget mobile = UpdateBudget::ForTier(Components::UpdateDeviceTier::Mobile);
    const UpdateBudget handheldLow = UpdateBudget::ForTier(Components::UpdateDeviceTier::HandheldLow);
    const UpdateBudget handheld = UpdateBudget::ForTier(Components::UpdateDeviceTier::Handheld);
    const UpdateBudget compactDesktop = UpdateBudget::ForTier(Components::UpdateDeviceTier::CompactDesktop);
    const UpdateBudget desktop = UpdateBudget::ForTier(Components::UpdateDeviceTier::Desktop);

    constexpr size_t kChar = static_cast<size_t>(UpdateBudgetGroup::Character);
    constexpr size_t kAi = static_cast<size_t>(UpdateBudgetGroup::Ai);
    EXPECT_LT(mobile.Groups[kChar].MaxFull, handheldLow.Groups[kChar].MaxFull);
    EXPECT_LT(handheldLow.Groups[kChar].MaxFull, handheld.Groups[kChar].MaxFull);
    EXPECT_LT(handheld.Groups[kChar].MaxFull, compactDesktop.Groups[kChar].MaxFull);
    EXPECT_LT(compactDesktop.Groups[kChar].MaxFull, desktop.Groups[kChar].MaxFull);

    EXPECT_LT(mobile.Groups[kAi].MaxFull, handheldLow.Groups[kAi].MaxFull);
    EXPECT_LT(handheldLow.Groups[kAi].MaxFull, handheld.Groups[kAi].MaxFull);
    EXPECT_LT(handheld.Groups[kAi].MaxFull, compactDesktop.Groups[kAi].MaxFull);
    EXPECT_LT(compactDesktop.Groups[kAi].MaxFull, desktop.Groups[kAi].MaxFull);

    const UpdateBudget current = UpdateBudget::ForCurrentDevice();
    EXPECT_GT(current.Groups[kChar].MaxFull, 0u);
    EXPECT_GT(current.Groups[kAi].MaxFull, 0u);
}
