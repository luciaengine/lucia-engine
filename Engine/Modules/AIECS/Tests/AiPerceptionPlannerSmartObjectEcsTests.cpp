#include "AI/RecordStore.h"
#include "AIECS/AiGroupKnowledge.h"
#include "AIECS/Components/AiClock.h"
#include "AIECS/Components/AiGroup.h"
#include "AIECS/Components/AiPerceptionComponent.h"
#include "AIECS/Components/AiPlannerComponent.h"
#include "AIECS/Components/AiSmartObjectComponent.h"
#include "AIECS/Systems/AiPerceptionSystem.h"
#include "AIECS/Systems/AiPlannerSystem.h"
#include "AIECS/Systems/AiSmartObjectSystem.h"
#include "AIECS/Systems/EnvironmentQuerySystem.h"
#include "Components/Transform.h"
#include "ECS/World.h"
#include "Mathematics/MatrixOps.h"
#include "Mathematics/Quaternion.h"
#include "Types/StringId.h"

#include <gtest/gtest.h>

#include <array>
#include <vector>

using namespace GameEngine;

namespace
{

Components::WorldTransform MakeTransform(const Mathematics::WorldPosition& pos,
                                         const Mathematics::Quaternion& rot = Mathematics::Quaternion::Identity())
{
    Components::WorldTransform wt;
    wt.Position = pos;
    wt.Basis = Mathematics::Matrix3x3(glm::mat3_cast(rot.GetGLM()));
    wt.Version = 1u;
    return wt;
}

} // namespace

TEST(AiPerceptionEcsTests, SightHearingDecayAndGroupMemoryUpdates)
{
    ECS::World world;
    AIECS::RegisterAiWorldHooks(world);
    Components::AiClock clock;
    clock.Tick = 5u;
    world.SetSingleton(clock);

    Components::AiGroup groupComp;
    groupComp.RecordCapacity = 16u;
    groupComp.ForgetTicks = 100u;
    const ECS::EntityHandle groupEntity = world.CreateEntity();
    world.AddComponentImmediate<Components::AiGroup>(groupEntity, groupComp);

    Components::AiPerceptionComponent observerCfg;
    observerCfg.Team = 0u;
    observerCfg.IsObserver = true;
    observerCfg.IsDetectable = false;
    observerCfg.MemoryGroup = groupEntity;
    observerCfg.Config.SightRange = 20.0f;
    observerCfg.Config.SightGainRate = 3.0f;
    observerCfg.Config.SuspiciousThreshold = 0.25f;
    observerCfg.Config.AlertThreshold = 0.8f;
    observerCfg.Config.DecayDelaySeconds = 0.5f;
    observerCfg.Config.AwarenessDecayRate = 1.0f;
    const ECS::EntityHandle observer = world.CreateEntity();
    world.AddComponentImmediate<Components::WorldTransform>(observer, MakeTransform({0.0, 0.0, 0.0}));
    world.AddComponentImmediate<Components::AiPerceptionComponent>(observer, observerCfg);

    Components::AiPerceptionComponent targetCfg;
    targetCfg.Team = 1u;
    targetCfg.IsObserver = false;
    targetCfg.IsDetectable = true;
    targetCfg.Visibility = 1.0f;
    const ECS::EntityHandle target = world.CreateEntity();
    world.AddComponentImmediate<Components::WorldTransform>(target, MakeTransform({0.0, 0.0, 6.0}));
    world.AddComponentImmediate<Components::AiPerceptionComponent>(target, targetCfg);

    AIECS::AiPerceptionSystem perceptionSystem;
    for (int i = 0; i < 4; ++i)
        perceptionSystem.Update(world, 0.2f);

    const auto* obsAfterSight = world.GetComponent<Components::AiPerceptionComponent>(observer);
    ASSERT_NE(obsAfterSight, nullptr);
    EXPECT_EQ(obsAfterSight->Level, AI::AwarenessLevel::Alert);
    EXPECT_TRUE(obsAfterSight->HasLineOfSight);
    EXPECT_EQ(obsAfterSight->LastStimulusSource, target);
    EXPECT_NEAR(obsAfterSight->LastKnownPosition.z, 6.0f, 1.0e-3f);

    // Sighting was recorded in MemoryGroup's RecordStore.
    const AI::RecordStore* records = AIECS::FindGroupRecords(world, groupEntity);
    ASSERT_NE(records, nullptr);
    EXPECT_NE(records->Find(target.Bits()), AI::RecordStore::kNoRecord);

    // Block LOS and let awareness decay past the grace delay back to Unaware.
    perceptionSystem.SetLineOfSightCallback([](const Mathematics::Vector3&, const Mathematics::Vector3&) {
        return false;
    });
    for (int i = 0; i < 20; ++i)
        perceptionSystem.Update(world, 0.1f);
    EXPECT_EQ(world.GetComponent<Components::AiPerceptionComponent>(observer)->Level, AI::AwarenessLevel::Unaware);

    // World-queued sound raises awareness and writes a hearing stimulus.
    AI::SoundStimulus sound;
    sound.SourceId = target.Bits();
    sound.Team = 1u;
    sound.Position = {2.0f, 0.0f, 0.0f};
    sound.Radius = 15.0f;
    sound.Loudness = 0.7f;
    AIECS::AiPerceptionSystem::EmitWorldSound(world, sound);
    perceptionSystem.Update(world, 0.1f);

    const auto* obsAfterSound = world.GetComponent<Components::AiPerceptionComponent>(observer);
    ASSERT_NE(obsAfterSound, nullptr);
    EXPECT_TRUE(obsAfterSound->HeardStimulusThisStep);
    EXPECT_FALSE(obsAfterSound->HasLineOfSight);
    EXPECT_NEAR(obsAfterSound->LastKnownPosition.x, 2.0f, 1.0e-3f);
    EXPECT_GE(obsAfterSound->Level, AI::AwarenessLevel::Suspicious);
}

TEST(AiPlannerEcsTests, GoapPlanExecutesAndReplansOnFailureAndGoalChange)
{
    enum Bit : uint32
    {
        kHasWood = 0,
        kHasTool = 1,
        kBuiltShelter = 2,
        kShortcutFailed = 3,
    };

    ECS::World world;
    AIECS::AiPlannerSystem planner;

    // Action 0: GatherWood
    AI::GoapAction gatherWood;
    gatherWood.Name = "GatherWood";
    gatherWood.Cost = 1.0f;
    gatherWood.Effects.Set(kHasWood, true);

    // Action 1: BuildFast (cheaper, fails once on execution)
    AI::GoapAction buildFast;
    buildFast.Name = "BuildFast";
    buildFast.Cost = 1.0f;
    buildFast.Preconditions.Set(kHasWood, true);
    buildFast.Effects.Set(kBuiltShelter, true);
    buildFast.ProceduralPrecondition = [](const AI::GoapWorldState& s) { return !s.Get(kShortcutFailed); };

    // Action 2: CraftTool (fallback path)
    AI::GoapAction craftTool;
    craftTool.Name = "CraftTool";
    craftTool.Cost = 2.0f;
    craftTool.Preconditions.Set(kHasWood, true);
    craftTool.Effects.Set(kHasTool, true);

    // Action 3: BuildSturdy (requires tool)
    AI::GoapAction buildSturdy;
    buildSturdy.Name = "BuildSturdy";
    buildSturdy.Cost = 2.0f;
    buildSturdy.Preconditions.Set(kHasTool, true);
    buildSturdy.Effects.Set(kBuiltShelter, true);

    std::vector<uint32> executedActions;
    const auto succeed = [&executedActions](uint32 actionIdx) -> AIECS::GoapActionExecutor {
        return [&executedActions, actionIdx](ECS::World&, ECS::EntityHandle, AI::GoapWorldState&, float32) {
            executedActions.push_back(actionIdx);
            return AIECS::AiPlannerActionStatus::Succeeded;
        };
    };
    const AIECS::GoapActionExecutor failFast = [&executedActions](ECS::World&,
                                                                   ECS::EntityHandle,
                                                                   AI::GoapWorldState& flags,
                                                                   float32) {
        executedActions.push_back(1u);
        flags.Set(kShortcutFailed, true);
        return AIECS::AiPlannerActionStatus::Failed;
    };

    const uint32 domainId = planner.RegisterGoapDomain(
        {gatherWood, buildFast, craftTool, buildSturdy},
        {succeed(0u), failFast, succeed(2u), succeed(3u)});

    Components::AiPlannerComponent comp;
    comp.Mode = Components::AiPlannerMode::Goap;
    comp.DomainId = domainId;
    comp.CurrentFlags.Set(kHasWood, false);
    comp.CurrentFlags.Set(kHasTool, false);
    comp.CurrentFlags.Set(kBuiltShelter, false);
    comp.CurrentFlags.Set(kShortcutFailed, false);
    comp.GoalFlags.Set(kBuiltShelter, true);
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::AiPlannerComponent>(entity, comp);

    // Tick 1: plans [0, 1] and executes 0 (GatherWood).
    planner.Update(world, 0.1f);
    EXPECT_EQ(world.GetComponent<Components::AiPlannerComponent>(entity)->Status, Components::AiPlanStatus::Running);
    EXPECT_EQ(world.GetComponent<Components::AiPlannerComponent>(entity)->ActiveTaskIndex, 1u);

    // Tick 2: executes 1 (BuildFast), which fails and triggers AutoReplanOnFailure.
    planner.Update(world, 0.1f);
    EXPECT_EQ(world.GetComponent<Components::AiPlannerComponent>(entity)->Status, Components::AiPlanStatus::Failed);
    EXPECT_TRUE(world.GetComponent<Components::AiPlannerComponent>(entity)->ReplanRequested);

    // Tick 3: replans [2, 3] and executes 2 (CraftTool).
    planner.Update(world, 0.1f);
    EXPECT_EQ(world.GetComponent<Components::AiPlannerComponent>(entity)->ActiveTaskIndex, 3u);

    // Tick 4: executes 3 (BuildSturdy) -> Succeeded!
    planner.Update(world, 0.1f);
    const auto* done = world.GetComponent<Components::AiPlannerComponent>(entity);
    ASSERT_NE(done, nullptr);
    EXPECT_EQ(done->Status, Components::AiPlanStatus::Succeeded);
    EXPECT_TRUE(done->CurrentFlags.Get(kBuiltShelter));
    EXPECT_GE(done->ReplanCount, 2u);
    ASSERT_EQ(executedActions.size(), 4u);
    EXPECT_EQ(executedActions[0], 0u);
    EXPECT_EQ(executedActions[1], 1u);
    EXPECT_EQ(executedActions[2], 2u);
    EXPECT_EQ(executedActions[3], 3u);

    // Changing GoalFlags triggers automatic replanning.
    auto* writable = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
    writable->GoalFlags.Set(kBuiltShelter, false);
    planner.Update(world, 0.1f);
    EXPECT_EQ(world.GetComponent<Components::AiPlannerComponent>(entity)->Status, Components::AiPlanStatus::Failed);
}

TEST(AiPlannerEcsTests, HtnPlanExecutesWithCountersAndEffects)
{
    constexpr uint32 kAmmoKey = 10u;
    constexpr uint32 kTargetDownBit = 0u;

    ECS::World world;
    AI::HtnDomain domain;

    AI::HtnPrimitiveTask reload;
    reload.Name = "Reload";
    reload.CustomEffect = [](AI::HtnWorldState& s) { s.SetCounter(kAmmoKey, 3); };
    const uint32 pReload = domain.AddPrimitive(reload);

    AI::HtnPrimitiveTask fire;
    fire.Name = "Fire";
    fire.CustomPrecondition = [](const AI::HtnWorldState& s) { return s.GetCounter(kAmmoKey) > 0; };
    fire.Effects.Set(kTargetDownBit, true);
    fire.CustomEffect = [](AI::HtnWorldState& s) { s.SetCounter(kAmmoKey, s.GetCounter(kAmmoKey) - 1); };
    const uint32 pFire = domain.AddPrimitive(fire);

    AI::HtnCompoundTask engage;
    engage.Name = "Engage";
    engage.Methods.push_back(AI::HtnMethod{"ShootNow", {}, {}, {AI::HtnTaskRef::Primitive(pFire)}});
    engage.Methods.push_back(
        AI::HtnMethod{"ReloadThenShoot", {}, {}, {AI::HtnTaskRef::Primitive(pReload), AI::HtnTaskRef::Primitive(pFire)}});
    const uint32 cEngage = domain.AddCompound(engage);

    std::vector<uint32> ran;
    AIECS::AiPlannerSystem planner;
    const uint32 domainId = planner.RegisterHtnDomain(
        std::move(domain),
        {
            [&ran, pReload](ECS::World&, ECS::EntityHandle, AI::HtnWorldState&, float32) {
                ran.push_back(pReload);
                return AIECS::AiPlannerActionStatus::Succeeded;
            },
            [&ran, pFire](ECS::World&, ECS::EntityHandle, AI::HtnWorldState&, float32) {
                ran.push_back(pFire);
                return AIECS::AiPlannerActionStatus::Succeeded;
            },
        });

    Components::AiPlannerComponent comp;
    comp.Mode = Components::AiPlannerMode::Htn;
    comp.DomainId = domainId;
    comp.RootCompoundIndex = cEngage;
    comp.CurrentFlags.Set(kTargetDownBit, false);
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate<Components::AiPlannerComponent>(entity, comp);
    planner.SetEntityCounter(entity, kAmmoKey, 0);

    planner.Update(world, 0.1f);
    planner.Update(world, 0.1f);

    const auto* after = world.GetComponent<Components::AiPlannerComponent>(entity);
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(after->Status, Components::AiPlanStatus::Succeeded);
    EXPECT_TRUE(after->CurrentFlags.Get(kTargetDownBit));
    EXPECT_EQ(planner.GetEntityCounter(entity, kAmmoKey), 2);
    ASSERT_EQ(ran.size(), 2u);
    EXPECT_EQ(ran[0], pReload);
    EXPECT_EQ(ran[1], pFire);
}

TEST(AiSmartObjectEcsTests, SyncsTransformsClaimsTimeoutsAndCleansUpOnDestroy)
{
    constexpr AI::SmartObjectTag kRepairTag = "Repair"_sid;
    constexpr AI::SmartObjectTag kHealTag = "Heal"_sid;

    ECS::World world;
    AIECS::RegisterAiWorldHooks(world);

    Components::AiSmartObjectComponent station;
    station.SlotCount = 2u;
    station.Slots[0].SlotType = 1u;
    station.Slots[0].LocalOffset = {2.0f, 0.0f, 0.0f};
    station.Slots[0].InteractionTags[0] = kRepairTag;
    station.Slots[0].TagCount = 1u;
    station.Slots[0].ReservationTimeoutSeconds = 2.0f;
    station.Slots[0].EntryCooldownSeconds = 1.0f;

    station.Slots[1].SlotType = 2u;
    station.Slots[1].LocalOffset = {0.0f, 0.0f, 2.0f};
    station.Slots[1].InteractionTags[0] = kHealTag;
    station.Slots[1].TagCount = 1u;
    station.Slots[1].ReservationTimeoutSeconds = 2.0f;

    // Rotate 90 deg around +Y so local (2,0,0) maps to (0,0,-2).
    const Mathematics::Quaternion rotY90 =
        Mathematics::Quaternion::FromAxisAngle({0.0f, 1.0f, 0.0f}, 3.14159265f * 0.5f);
    const ECS::EntityHandle stationEntity = world.CreateEntity();
    world.AddComponentImmediate<Components::WorldTransform>(stationEntity, MakeTransform({10.0, 0.0, 5.0}, rotY90));
    world.AddComponentImmediate<Components::AiSmartObjectComponent>(stationEntity, station);

    Components::AiSmartObjectAgentComponent repairActorCfg;
    repairActorCfg.ActorTags[0] = kRepairTag;
    repairActorCfg.TagCount = 1u;
    const ECS::EntityHandle actorA = world.CreateEntity();
    world.AddComponentImmediate<Components::AiSmartObjectAgentComponent>(actorA, repairActorCfg);
    const ECS::EntityHandle actorB = world.CreateEntity();
    world.AddComponentImmediate<Components::AiSmartObjectAgentComponent>(actorB, repairActorCfg);

    AIECS::AiSmartObjectSystem smartObjectSystem;
    smartObjectSystem.Update(world, 0.016f);

    AI::SmartObjectSlotMatch claimedA;
    ASSERT_TRUE(AIECS::AiSmartObjectSystem::ClaimBestSlot(world, actorA, {10.0f, 0.0f, 5.0f}, 10.0f, {}, 1u, claimedA));
    EXPECT_NEAR(claimedA.WorldPosition.x, 10.0f, 1.0e-3f);
    EXPECT_NEAR(claimedA.WorldPosition.z, 3.0f, 1.0e-3f);

    // Second repair actor cannot double-claim the occupied slot.
    AI::SmartObjectSlotMatch claimedB;
    EXPECT_FALSE(AIECS::AiSmartObjectSystem::ClaimBestSlot(world, actorB, {10.0f, 0.0f, 5.0f}, 10.0f, {}, 1u, claimedB));

    // Timeout expires reservation and clears actor A's ClaimedSlot component field.
    smartObjectSystem.Update(world, 2.5f);
    EXPECT_FALSE(world.GetComponent<Components::AiSmartObjectAgentComponent>(actorA)->ClaimedSlot.IsValid());

    // Cooldown expires after 1s; actor A claims again.
    smartObjectSystem.Update(world, 1.5f);
    ASSERT_TRUE(AIECS::AiSmartObjectSystem::ClaimBestSlot(world, actorA, {10.0f, 0.0f, 5.0f}, 10.0f, {}, 1u, claimedA));
    EXPECT_TRUE(world.GetComponent<Components::AiSmartObjectAgentComponent>(actorA)->ClaimedSlot.IsValid());

    // Destroying actor A releases its slot deterministically via RegisterOnRemove.
    world.DestroyEntityImmediate(actorA);
    AI::SmartObjectRegistry* registry = AIECS::AiSmartObjectSystem::FindRegistry(world);
    ASSERT_NE(registry, nullptr);
    AI::SmartObjectSlotStatus status;
    ASSERT_TRUE(registry->GetSlotStatus(claimedA.Handle, status));
    EXPECT_EQ(status.State, AI::SmartObjectSlotState::Cooldown);

    // Destroying the smart object unregisters it deterministically via RegisterOnRemove.
    world.DestroyEntityImmediate(stationEntity);
    EXPECT_EQ(AIECS::AiSmartObjectSystem::FindRegistry(world), nullptr);
}

TEST(EnvironmentQueryEcsTests, QueuedWorldQueriesExecuteAndDrainDeterministically)
{
    ECS::World world;
    AIECS::EnvironmentQuerySystem eqsSystem;

    AI::EqsQuery query;
    query.Generator.Type = AI::EqsGeneratorType::Grid;
    query.Generator.GridHalfExtent = 4.0f;
    query.Generator.GridSpacing = 2.0f;
    query.SelectionMode = AI::EqsSelectionMode::Best;

    AI::EqsTest preferTargetProximity;
    preferTargetProximity.Type = AI::EqsTestType::Distance;
    preferTargetProximity.Reference = AI::EqsReferencePoint::Target;
    preferTargetProximity.MinValue = 0.0f;
    preferTargetProximity.MaxValue = 10.0f;
    preferTargetProximity.Equation = AI::EqsScoringEquation::InverseLinear;
    preferTargetProximity.FilterMode = AI::EqsFilterMode::ScoreOnly;
    query.Tests = {preferTargetProximity};

    AI::EnvironmentQueryContext ctx;
    ctx.QuerierPosition = {0.0f, 0.0f, 0.0f};
    ctx.TargetPosition = {4.0f, 0.0f, 4.0f};
    ctx.HasTarget = true;

    bool callbackInvoked = false;
    uint64 receivedId = 0u;
    Mathematics::Vector3 bestPos;
    const uint64 reqId = eqsSystem.EnqueueQuery(query, ctx, [&](uint64 id, const AI::EqsQueryResult& result) {
        callbackInvoked = true;
        receivedId = id;
        ASSERT_NE(result.Best(), nullptr);
        bestPos = result.Best()->Position;
    });

    EXPECT_EQ(eqsSystem.GetPendingCount(), 1u);
    eqsSystem.Update(world, 0.016f);
    EXPECT_EQ(eqsSystem.GetPendingCount(), 0u);
    EXPECT_TRUE(callbackInvoked);
    EXPECT_EQ(receivedId, reqId);
    EXPECT_NEAR(bestPos.x, 4.0f, 1.0e-3f);
    EXPECT_NEAR(bestPos.z, 4.0f, 1.0e-3f);
}
