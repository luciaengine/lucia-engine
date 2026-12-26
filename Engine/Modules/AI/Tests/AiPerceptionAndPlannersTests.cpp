#include "AI/ActionPlanners.h"
#include "AI/PerceptionSystem.h"

#include <gtest/gtest.h>

#include <cmath>
#include <vector>

namespace GameEngine::AI
{
namespace
{

// ---------- PerceptionSystem Tests ----------

TEST(PerceptionSystemTests, SightConePeripheralFalloffRangeAndOcclusion)
{
    PerceptionAgent agent;
    agent.Id = 1;
    agent.Position = {0.0f, 0.0f, 0.0f};
    agent.Forward = {0.0f, 0.0f, 1.0f};
    agent.Team = 0;
    agent.Config.SightRange = 20.0f;
    agent.Config.SightHalfAngleDegrees = 30.0f;
    agent.Config.PeripheralHalfAngleDegrees = 60.0f;

    PerceptionTarget direct;
    direct.Id = 2;
    direct.Position = {0.0f, 0.0f, 10.0f};
    direct.Team = 1;

    // Angle = 45 deg (midpoint of peripheral band [30, 60] -> factor ~0.5)
    PerceptionTarget peripheral = direct;
    peripheral.Position = {10.0f * std::sin(0.78539816f), 0.0f, 10.0f * std::cos(0.78539816f)};

    // Angle = 75 deg (outside peripheral cone)
    PerceptionTarget outside = direct;
    outside.Position = {10.0f * std::sin(1.30899694f), 0.0f, 10.0f * std::cos(1.30899694f)};

    // Beyond range
    PerceptionTarget tooFar = direct;
    tooFar.Position = {0.0f, 0.0f, 25.0f};

    const float32 directStrength = PerceptionSystem::EvaluateSight(agent, direct);
    const float32 peripheralStrength = PerceptionSystem::EvaluateSight(agent, peripheral);
    const float32 outsideStrength = PerceptionSystem::EvaluateSight(agent, outside);
    const float32 tooFarStrength = PerceptionSystem::EvaluateSight(agent, tooFar);

    EXPECT_NEAR(directStrength, 0.75f, 1.0e-3f); // 1.0 * (1 - 0.5 * 10/20)
    EXPECT_NEAR(peripheralStrength, directStrength * 0.5f, 1.0e-2f);
    EXPECT_FLOAT_EQ(outsideStrength, 0.0f);
    EXPECT_FLOAT_EQ(tooFarStrength, 0.0f);

    // Line-of-sight occlusion blocks sight completely.
    const float32 occluded = PerceptionSystem::EvaluateSight(
        agent, direct, [](const Mathematics::Vector3&, const Mathematics::Vector3&) { return false; });
    EXPECT_FLOAT_EQ(occluded, 0.0f);

    // Stealth visibility multiplier scales strength linearly.
    PerceptionTarget crouched = direct;
    crouched.Visibility = 0.4f;
    EXPECT_NEAR(PerceptionSystem::EvaluateSight(agent, crouched), directStrength * 0.4f, 1.0e-3f);
}

TEST(PerceptionSystemTests, SoundPropagationAttenuationAndWallDamping)
{
    PerceptionAgent agent;
    agent.Id = 1;
    agent.Position = {0.0f, 0.0f, 0.0f};
    agent.Team = 0;
    agent.Config.HearingRange = 16.0f;
    agent.Config.HearingSensitivity = 1.0f;

    SoundStimulus closeSound{2, 1, {4.0f, 0.0f, 0.0f}, 16.0f, 1.0f};
    SoundStimulus farSound{2, 1, {12.0f, 0.0f, 0.0f}, 16.0f, 1.0f};
    SoundStimulus outOfRange{2, 1, {20.0f, 0.0f, 0.0f}, 25.0f, 1.0f};

    const float32 closeStrength = PerceptionSystem::EvaluateSound(agent, closeSound);
    const float32 farStrength = PerceptionSystem::EvaluateSound(agent, farSound);
    const float32 outStrength = PerceptionSystem::EvaluateSound(agent, outOfRange);

    EXPECT_GT(closeStrength, farStrength);
    EXPECT_NEAR(closeStrength, 0.5625f, 1.0e-4f); // (1 - 4/16)^2
    EXPECT_NEAR(farStrength, 0.0625f, 1.0e-4f);   // (1 - 12/16)^2
    EXPECT_FLOAT_EQ(outStrength, 0.0f);

    const float32 dampedStrength = PerceptionSystem::EvaluateSound(
        agent, closeSound, [](const Mathematics::Vector3&, const Mathematics::Vector3&) { return 0.25f; });
    EXPECT_NEAR(dampedStrength, closeStrength * 0.25f, 1.0e-4f);
}

TEST(PerceptionSystemTests, AwarenessEscalatesAndDecaysAfterDelay)
{
    PerceptionSystem system;

    PerceptionAgent agent;
    agent.Id = 42;
    agent.Position = {0.0f, 0.0f, 0.0f};
    agent.Forward = {0.0f, 0.0f, 1.0f};
    agent.Team = 0;
    agent.Config.SightRange = 20.0f;
    agent.Config.SightGainRate = 2.0f;
    agent.Config.SuspiciousThreshold = 0.25f;
    agent.Config.AlertThreshold = 0.85f;
    agent.Config.DecayDelaySeconds = 1.0f;
    agent.Config.AwarenessDecayRate = 0.5f;

    PerceptionTarget enemy{7, {0.0f, 0.0f, 5.0f}, 1, 1.0f};

    // Frame 1: Unseen -> Unaware
    system.Update(std::span<const PerceptionAgent>(&agent, 1), {}, 0.1f);
    EXPECT_EQ(system.GetAwarenessLevel(42), AwarenessLevel::Unaware);

    // Sound stimulus pushes agent straight into Suspicious, and is consumed after one update.
    system.EmitSound(SoundStimulus{7, 1, {2.0f, 0.0f, 0.0f}, 12.0f, 0.6f});
    system.Update(std::span<const PerceptionAgent>(&agent, 1), {}, 0.1f);
    const AgentAwarenessState* state = system.GetAgentState(42);
    ASSERT_NE(state, nullptr);
    EXPECT_TRUE(state->HeardStimulusThisStep);
    EXPECT_EQ(state->Level, AwarenessLevel::Suspicious);

    // Next update without new sounds does not re-trigger the previous sound.
    system.Update(std::span<const PerceptionAgent>(&agent, 1), {}, 0.1f);
    EXPECT_FALSE(system.GetAgentState(42)->HeardStimulusThisStep);

    // Sustained sight escalates to Alert.
    for (int i = 0; i < 6; ++i)
    {
        system.Update(std::span<const PerceptionAgent>(&agent, 1), std::span<const PerceptionTarget>(&enemy, 1), 0.1f);
    }
    EXPECT_EQ(system.GetAwarenessLevel(42), AwarenessLevel::Alert);
    EXPECT_TRUE(system.GetAgentState(42)->HasLineOfSight);
    EXPECT_EQ(system.GetAgentState(42)->LastStimulusSourceId, 7u);

    // During grace period, awareness stays held at 1.0.
    const float32 peak = system.GetAwarenessValue(42);
    system.Update(std::span<const PerceptionAgent>(&agent, 1), {}, 0.5f);
    EXPECT_FLOAT_EQ(system.GetAwarenessValue(42), peak);

    // After delay expires, awareness decays back to Unaware.
    for (int i = 0; i < 30; ++i)
    {
        system.Update(std::span<const PerceptionAgent>(&agent, 1), {}, 0.1f);
    }
    EXPECT_EQ(system.GetAwarenessLevel(42), AwarenessLevel::Unaware);
    EXPECT_FLOAT_EQ(system.GetAwarenessValue(42), 0.0f);
}

TEST(PerceptionSystemTests, TeamFilterConfigurable)
{
    PerceptionAgent agent;
    agent.Id = 1;
    agent.Team = 0;
    agent.Position = {0.0f, 0.0f, 0.0f};
    agent.Forward = {0.0f, 0.0f, 1.0f};

    PerceptionTarget ally{2, {0.0f, 0.0f, 5.0f}, 0, 1.0f};

    agent.Config.IgnoreSameTeam = true;
    EXPECT_FLOAT_EQ(PerceptionSystem::EvaluateSight(agent, ally), 0.0f);

    agent.Config.IgnoreSameTeam = false;
    EXPECT_GT(PerceptionSystem::EvaluateSight(agent, ally), 0.5f);
}

// ---------- GoapPlanner Tests ----------

enum GoapBit : uint32
{
    kHasWood = 0,
    kHasOre = 1,
    kHasPickaxe = 2,
    kHasArmor = 3,
    kAtForge = 4,
};

TEST(ActionPlannersTests, GoapBitOperationsAndAlreadySatisfiedGoal)
{
    GoapWorldState state;
    state.Set(kHasWood, true);
    state.Set(70, true); // out-of-range bit safely ignored

    EXPECT_TRUE(state.HasBit(kHasWood));
    EXPECT_TRUE(state.Get(kHasWood));
    EXPECT_FALSE(state.HasBit(70));
    EXPECT_FALSE(state.Get(70));

    state.Clear(kHasWood);
    EXPECT_FALSE(state.HasBit(kHasWood));
    EXPECT_FALSE(state.Get(kHasWood));

    GoapWorldState start;
    start.Set(kHasArmor, true);
    GoapWorldState goal;
    goal.Set(kHasArmor, true);

    const GoapPlanResult result = GoapPlanner::Plan(start, goal, {});
    EXPECT_TRUE(result.Found);
    EXPECT_FLOAT_EQ(result.TotalCost, 0.0f);
    EXPECT_TRUE(result.ActionIndices.empty());
}

TEST(ActionPlannersTests, GoapForwardAndBackwardFindMinimumCostPlan)
{
    // Action 0: BuyArmor (cost 10) -> HasArmor
    GoapAction buyArmor;
    buyArmor.Name = "BuyArmor";
    buyArmor.Cost = 10.0f;
    buyArmor.Effects.Set(kHasArmor, true);

    // Action 1: GatherWood (cost 1) -> HasWood
    GoapAction gatherWood;
    gatherWood.Name = "GatherWood";
    gatherWood.Cost = 1.0f;
    gatherWood.Effects.Set(kHasWood, true);

    // Action 2: CraftPickaxe (cost 1, req HasWood) -> HasPickaxe
    GoapAction craftPickaxe;
    craftPickaxe.Name = "CraftPickaxe";
    craftPickaxe.Cost = 1.0f;
    craftPickaxe.Preconditions.Set(kHasWood, true);
    craftPickaxe.Effects.Set(kHasPickaxe, true);

    // Action 3: MineOre (cost 1, req HasPickaxe) -> HasOre
    GoapAction mineOre;
    mineOre.Name = "MineOre";
    mineOre.Cost = 1.0f;
    mineOre.Preconditions.Set(kHasPickaxe, true);
    mineOre.Effects.Set(kHasOre, true);

    // Action 4: ForgeArmor (cost 2, req HasOre) -> HasArmor
    GoapAction forgeArmor;
    forgeArmor.Name = "ForgeArmor";
    forgeArmor.Cost = 2.0f;
    forgeArmor.Preconditions.Set(kHasOre, true);
    forgeArmor.Effects.Set(kHasArmor, true);

    const std::vector<GoapAction> actions = {buyArmor, gatherWood, craftPickaxe, mineOre, forgeArmor};

    GoapWorldState start;
    start.Set(kHasWood, false);
    start.Set(kHasOre, false);
    start.Set(kHasPickaxe, false);
    start.Set(kHasArmor, false);

    GoapWorldState goal;
    goal.Set(kHasArmor, true);

    // Cheaper multi-step path: 1 -> 2 -> 3 -> 4 (total cost 5 < 10)
    for (GoapSearchMode mode : {GoapSearchMode::Forward, GoapSearchMode::Backward})
    {
        const GoapPlanResult plan = GoapPlanner::Plan(start, goal, actions, 256, mode);
        ASSERT_TRUE(plan.Found);
        EXPECT_NEAR(plan.TotalCost, 5.0f, 1.0e-4f);
        ASSERT_EQ(plan.ActionIndices.size(), 4u);
        EXPECT_EQ(plan.ActionIndices[0], 1u);
        EXPECT_EQ(plan.ActionIndices[1], 2u);
        EXPECT_EQ(plan.ActionIndices[2], 3u);
        EXPECT_EQ(plan.ActionIndices[3], 4u);
    }
}

TEST(ActionPlannersTests, GoapProceduralPreconditionAndExpansionCap)
{
    GoapAction blockedShortcut;
    blockedShortcut.Name = "Shortcut";
    blockedShortcut.Cost = 1.0f;
    blockedShortcut.Effects.Set(kHasArmor, true);
    blockedShortcut.ProceduralPrecondition = [](const GoapWorldState& s) { return s.Get(kAtForge); };

    GoapAction fallback;
    fallback.Name = "Fallback";
    fallback.Cost = 4.0f;
    fallback.Effects.Set(kHasArmor, true);

    const std::vector<GoapAction> actions = {blockedShortcut, fallback};
    GoapWorldState start;
    start.Set(kAtForge, false);
    GoapWorldState goal;
    goal.Set(kHasArmor, true);

    const GoapPlanResult plan = GoapPlanner::Plan(start, goal, actions, 64, GoapSearchMode::Forward);
    ASSERT_TRUE(plan.Found);
    ASSERT_EQ(plan.ActionIndices.size(), 1u);
    EXPECT_EQ(plan.ActionIndices[0], 1u);

    // Zero expansion cap fails cleanly.
    const GoapPlanResult capped = GoapPlanner::Plan(start, goal, actions, 0, GoapSearchMode::Forward);
    EXPECT_FALSE(capped.Found);
    EXPECT_EQ(capped.ExpandedNodes, 0u);
}

TEST(ActionPlannersTests, GoapMultiEffectHeuristicRemainsOptimal)
{
    GoapAction slowA;
    slowA.Name = "A";
    slowA.Cost = 2.0f;
    slowA.Effects.Set(kHasWood, true);

    GoapAction slowB;
    slowB.Name = "B";
    slowB.Cost = 2.0f;
    slowB.Effects.Set(kHasOre, true);

    GoapAction bundle;
    bundle.Name = "Bundle";
    bundle.Cost = 3.0f;
    bundle.Effects.Set(kHasWood, true);
    bundle.Effects.Set(kHasOre, true);

    const std::vector<GoapAction> actions = {slowA, slowB, bundle};
    GoapWorldState start;
    GoapWorldState goal;
    goal.Set(kHasWood, true);
    goal.Set(kHasOre, true);

    const GoapPlanResult plan = GoapPlanner::Plan(start, goal, actions, 64, GoapSearchMode::Forward);
    ASSERT_TRUE(plan.Found);
    EXPECT_NEAR(plan.TotalCost, 3.0f, 1.0e-4f);
    ASSERT_EQ(plan.ActionIndices.size(), 1u);
    EXPECT_EQ(plan.ActionIndices[0], 2u);
}

// ---------- HtnPlanner Tests ----------

TEST(ActionPlannersTests, HtnContinuationBacktrackingAndCounterRestoration)
{
    constexpr uint32 kHasStealth = 0;
    constexpr uint32 kAmmoKey = 1;

    HtnDomain domain;

    // Primitive 0: LoudRush -> consumes 2 ammo, breaks stealth
    HtnPrimitiveTask loudRush;
    loudRush.Name = "LoudRush";
    loudRush.CustomPrecondition = [](const HtnWorldState& s) { return s.GetCounter(kAmmoKey) >= 2; };
    loudRush.Effects.Set(kHasStealth, false);
    loudRush.CustomEffect = [](HtnWorldState& s) { s.SetCounter(kAmmoKey, s.GetCounter(kAmmoKey) - 2); };
    const uint32 pLoudRush = domain.AddPrimitive(loudRush);

    // Primitive 1: QuietSneak -> preserves stealth, consumes 0 ammo
    HtnPrimitiveTask quietSneak;
    quietSneak.Name = "QuietSneak";
    quietSneak.CustomEffect = [](HtnWorldState& s) { s.SetCounter(kAmmoKey, s.GetCounter(kAmmoKey)); };
    const uint32 pQuietSneak = domain.AddPrimitive(quietSneak);

    // Primitive 2: SilentTakedown -> requires stealth AND >= 2 ammo!
    // Method 1 (LoudRush) locally succeeds but breaks BOTH stealth and ammo for SilentTakedown.
    HtnPrimitiveTask silentTakedown;
    silentTakedown.Name = "SilentTakedown";
    silentTakedown.Preconditions.Set(kHasStealth, true);
    silentTakedown.CustomPrecondition = [](const HtnWorldState& s) { return s.GetCounter(kAmmoKey) >= 2; };
    const uint32 pSilentTakedown = domain.AddPrimitive(silentTakedown);

    // Compound 0: Approach (prefers LoudRush, falls back to QuietSneak)
    HtnCompoundTask approach;
    approach.Name = "Approach";
    approach.Methods.push_back(HtnMethod{"Rush", {}, {}, {HtnTaskRef::Primitive(pLoudRush)}});
    approach.Methods.push_back(HtnMethod{"Sneak", {}, {}, {HtnTaskRef::Primitive(pQuietSneak)}});
    const uint32 cApproach = domain.AddCompound(approach);

    // Compound 1: Root = [Approach, SilentTakedown]
    HtnCompoundTask root;
    root.Name = "NeutralizeTarget";
    root.Methods.push_back(HtnMethod{
        "Infiltrate",
        {},
        {},
        {HtnTaskRef::Compound(cApproach), HtnTaskRef::Primitive(pSilentTakedown)},
    });
    const uint32 cRoot = domain.AddCompound(root);

    HtnWorldState state;
    state.Flags.Set(kHasStealth, true);
    state.SetCounter(kAmmoKey, 2);

    const HtnPlanResult plan = HtnPlanner::Plan(domain, state, cRoot);
    ASSERT_TRUE(plan.Found);
    EXPECT_GT(plan.Backtracks, 0u);
    ASSERT_EQ(plan.PrimitiveTaskIndices.size(), 2u);
    EXPECT_EQ(plan.PrimitiveTaskIndices[0], pQuietSneak);
    EXPECT_EQ(plan.PrimitiveTaskIndices[1], pSilentTakedown);
}

TEST(ActionPlannersTests, HtnRespectsMaxDepthOnRecursiveCompoundTask)
{
    HtnDomain domain;
    HtnCompoundTask loop;
    loop.Name = "InfiniteLoop";
    loop.Methods.push_back(HtnMethod{"Recurse", {}, {}, {HtnTaskRef::Compound(0)}});
    const uint32 cLoop = domain.AddCompound(loop);

    const HtnPlanResult plan = HtnPlanner::Plan(domain, HtnWorldState{}, cLoop, 8, 100);
    EXPECT_FALSE(plan.Found);
    EXPECT_TRUE(plan.PrimitiveTaskIndices.empty());
}

} // namespace
} // namespace GameEngine::AI
