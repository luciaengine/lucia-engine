#include "ActiveRagdollComponent.h"
#include "ActiveRagdollSceneSchema.h"
#include "ActiveRagdollSystem.h"
#include "BalanceRecovery.h"
#include "FallBracing.h"
#include "ProceduralGait.h"

#include "Components/Transform.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::ActiveRagdoll
{
namespace
{

constexpr float kFixedDt = 1.0f / 60.0f;

TEST(ProceduralGaitTests, StrideCyclesAndAlternatesBipedFeet)
{
    ProceduralGaitPlanner planner;
    const Mathematics::Quaternion identity = Mathematics::Quaternion::Identity();
    const Mathematics::Vector3 velocity(0.0f, 0.0f, 1.4f);
    Mathematics::Vector3 root(0.0f, 0.0f, 0.0f);

    planner.Reset(root, identity);

    bool sawPhaseWrap = false;
    float previousPhase = 0.0f;
    for (int frame = 0; frame < 180; ++frame)
    {
        root = root + velocity * kFixedDt;
        const GaitOutput& out = planner.Update(kFixedDt, root, identity, velocity);

        ASSERT_EQ(out.Limbs.size(), 2u);
        EXPECT_LE(out.ActiveSteppingLimbs, 1) << "Biped opposite feet must never lift simultaneously.";
        EXPECT_FALSE(out.Limbs[0].IsStepping && out.Limbs[1].IsStepping);

        if (out.GaitPhase < previousPhase)
            sawPhaseWrap = true;
        previousPhase = out.GaitPhase;
    }

    const GaitOutput& finalOut = planner.GetOutput();
    EXPECT_TRUE(sawPhaseWrap);
    EXPECT_GE(finalOut.Limbs[0].CompletedSteps, 2);
    EXPECT_GE(finalOut.Limbs[1].CompletedSteps, 2);
}

TEST(ProceduralGaitTests, StepTriggerAndParabolicArcClearance)
{
    GaitConfig config;
    config.StepTriggerDistance = 0.25f;
    config.StepHeight = 0.16f;
    config.StepDuration = 0.30f;

    ProceduralGaitPlanner planner(config);
    const Mathematics::Quaternion identity = Mathematics::Quaternion::Identity();
    planner.Reset(Mathematics::Vector3(0.0f, 0.0f, 0.0f), identity);

    // Move root slowly past trigger distance so one foot lifts off.
    const Mathematics::Vector3 slowVel(0.0f, 0.0f, 0.5f);
    Mathematics::Vector3 root(0.0f, 0.0f, 0.28f);
    const GaitOutput& triggered = planner.Update(kFixedDt, root, identity, slowVel);
    ASSERT_EQ(triggered.ActiveSteppingLimbs, 1);

    const std::size_t steppingIndex = triggered.Limbs[0].IsStepping ? 0u : 1u;
    float peakClearance = 0.0f;
    bool landed = false;

    for (int frame = 0; frame < 40; ++frame)
    {
        root = root + slowVel * kFixedDt;
        const GaitOutput& out = planner.Update(kFixedDt, root, identity, slowVel);
        const LimbState& limb = out.Limbs[steppingIndex];
        if (limb.IsStepping)
        {
            peakClearance = std::max(peakClearance, limb.FootClearance);
            EXPECT_GE(limb.FootClearance, 0.0f);
        }
        else
        {
            EXPECT_NEAR(limb.FootClearance, 0.0f, 1.0e-4f);
            landed = true;
            break;
        }
    }

    EXPECT_TRUE(landed);
    EXPECT_GT(peakClearance, config.StepHeight * 0.85f);
    EXPECT_LE(peakClearance, config.StepHeight + 1.0e-3f);
}

TEST(ProceduralGaitTests, AdaptsToSlopeWithHipBobAndSway)
{
    constexpr float kSlopeDegrees = 20.0f;
    const float slopeRadians = kSlopeDegrees * (std::numbers::pi_v<float> / 180.0f);
    const float slopeTan = std::tan(slopeRadians);
    const Mathematics::Vector3 slopeNormal =
        Mathematics::Vector3(0.0f, std::cos(slopeRadians), -std::sin(slopeRadians)).Normalize();

    auto rampQuery = [slopeTan, slopeNormal](const Mathematics::Vector3& pos) -> GroundSample {
        return GroundSample{pos.z * slopeTan, slopeNormal, true};
    };

    ProceduralGaitPlanner planner;
    const Mathematics::Quaternion identity = Mathematics::Quaternion::Identity();
    const Mathematics::Vector3 velocity(0.0f, 0.0f, 1.2f);
    Mathematics::Vector3 root(0.0f, 0.0f, 0.0f);
    planner.Reset(root, identity, rampQuery);

    float minSway = 0.0f;
    float maxSway = 0.0f;
    float minHipDelta = 10.0f;
    float maxHipDelta = -10.0f;

    for (int frame = 0; frame < 90; ++frame)
    {
        root = root + velocity * kFixedDt;
        root.y = root.z * slopeTan;
        const GaitOutput& out = planner.Update(kFixedDt, root, identity, velocity, rampQuery);

        for (const LimbState& limb : out.Limbs)
        {
            const float groundY = limb.CurrentTarget.z * slopeTan;
            EXPECT_GE(limb.CurrentTarget.y, groundY - 1.0e-4f);
        }

        minSway = std::min(minSway, out.PelvisOffset.x);
        maxSway = std::max(maxSway, out.PelvisOffset.x);
        minHipDelta = std::min(minHipDelta, out.PelvisPosition.y - root.y);
        maxHipDelta = std::max(maxHipDelta, out.PelvisPosition.y - root.y);
    }

    const GaitOutput& finalOut = planner.GetOutput();
    EXPECT_NEAR(finalOut.SlopeAngleRadians, slopeRadians, 0.03f);
    EXPECT_GT(finalOut.SlopePitchRadians, 0.1f);
    EXPECT_GT(finalOut.PelvisPosition.y, 0.5f);
    EXPECT_GT(maxSway - minSway, 0.01f);
    EXPECT_GT(maxHipDelta - minHipDelta, 0.01f);
}

TEST(ProceduralGaitTests, SupportsQuadrupedAlternatingPairs)
{
    ProceduralGaitPlanner planner;
    planner.InitializeQuadruped(0.55f);

    const Mathematics::Quaternion identity = Mathematics::Quaternion::Identity();
    const Mathematics::Vector3 velocity(0.0f, 0.0f, 1.5f);
    Mathematics::Vector3 root(0.0f, 0.0f, 0.0f);
    planner.Reset(root, identity);

    for (int frame = 0; frame < 150; ++frame)
    {
        root = root + velocity * kFixedDt;
        const GaitOutput& out = planner.Update(kFixedDt, root, identity, velocity);
        ASSERT_EQ(out.Limbs.size(), 4u);
        EXPECT_FALSE(out.Limbs[0].IsStepping && out.Limbs[1].IsStepping);
        EXPECT_FALSE(out.Limbs[2].IsStepping && out.Limbs[3].IsStepping);
    }

    for (const LimbState& limb : planner.GetOutput().Limbs)
        EXPECT_GE(limb.CompletedSteps, 1);
}

TEST(BalanceRecoveryTests, SmallImpulseRecoversCleanly)
{
    BalanceRecoveryController controller;
    controller.ApplyImpulse(
        ContactImpulse{Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::Vector3(0.0f, 0.0f, 120.0f)});

    EXPECT_EQ(controller.GetState(), BalanceState::Recovering);
    const float initialSpeed = controller.GetSnapshot().BodyVelocity.Length();
    const float initialFootZ =
        0.5f * (controller.GetSnapshot().ChaseFootTargetLeft.z + controller.GetSnapshot().ChaseFootTargetRight.z);

    for (int frame = 0; frame < 150; ++frame)
        controller.Update(kFixedDt);

    const BalanceSnapshot& settled = controller.GetSnapshot();
    const float finalFootZ = 0.5f * (settled.ChaseFootTargetLeft.z + settled.ChaseFootTargetRight.z);

    EXPECT_EQ(settled.State, BalanceState::Balanced);
    EXPECT_LT(settled.BodyVelocity.Length(), initialSpeed * 0.1f);
    EXPECT_GT(finalFootZ, initialFootZ + 0.1f);
}

TEST(BalanceRecoveryTests, MediumImpulseTriggersDelayedTrip)
{
    BalanceRecoveryController controller;
    controller.ApplyImpulse(
        ContactImpulse{Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::Vector3(0.0f, 0.0f, 280.0f)});

    EXPECT_EQ(controller.GetState(), BalanceState::DelayedTrip);

    // Remains in DelayedTrip briefly before escalating if recovery cannot catch up.
    for (int frame = 0; frame < 4; ++frame)
        controller.Update(kFixedDt);
    EXPECT_EQ(controller.GetState(), BalanceState::DelayedTrip);

    for (int frame = 0; frame < 40; ++frame)
        controller.Update(kFixedDt);
    EXPECT_EQ(controller.GetState(), BalanceState::LostSupport);
}

TEST(BalanceRecoveryTests, LargeImpulseImmediatelyLosesSupport)
{
    BalanceRecoveryController controller;
    controller.ApplyImpulse(
        ContactImpulse{Mathematics::Vector3(0.0f, 1.0f, 0.0f), Mathematics::Vector3(0.0f, 0.0f, 520.0f)});

    EXPECT_EQ(controller.GetState(), BalanceState::LostSupport);
    controller.Update(kFixedDt);
    EXPECT_EQ(controller.GetState(), BalanceState::LostSupport);
    EXPECT_FLOAT_EQ(controller.GetSnapshot().InstabilityFactor, 1.0f);
}

TEST(BalanceRecoveryTests, SupportPolygonSignedDistanceAndContainment)
{
    const SupportPolygon2D polygon = BalanceRecoveryController::BuildSupportPolygon(
        {Mathematics::Vector3(-0.2f, 0.0f, 0.0f), Mathematics::Vector3(0.2f, 0.0f, 0.0f)}, 0.15f);

    EXPECT_TRUE(polygon.Contains(Mathematics::Vector2(0.0f, 0.0f)));
    EXPECT_LE(polygon.SignedDistanceToEdge(Mathematics::Vector2(0.0f, 0.0f)), 0.0f);

    EXPECT_FALSE(polygon.Contains(Mathematics::Vector2(0.0f, 0.8f)));
    EXPECT_NEAR(polygon.SignedDistanceToEdge(Mathematics::Vector2(0.0f, 0.8f)), 0.65f, 0.05f);
}

TEST(FallBracingTests, FallingWithLostSupportTargetsFloorAndOpensHands)
{
    FallBracingSolver solver;
    FallBracingInput input;
    input.PelvisPosition = Mathematics::Vector3(0.0f, 0.65f, 0.0f);
    input.BodyVelocity = Mathematics::Vector3(0.0f, -2.5f, 0.8f);
    input.HasLostSupport = true;
    input.InstabilityFactor = 1.0f;
    input.FloorPlane = SurfacePlane{Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                    Mathematics::Vector3(0.0f, 1.0f, 0.0f), true};
    input.LeftArm = ArmBracingInput{Mathematics::Vector3(-0.2f, 0.95f, 0.0f),
                                    Mathematics::Vector3(-0.2f, 0.65f, 0.05f),
                                    input.BodyVelocity};
    input.RightArm = ArmBracingInput{Mathematics::Vector3(0.2f, 0.95f, 0.0f),
                                     Mathematics::Vector3(0.2f, 0.65f, 0.05f),
                                     input.BodyVelocity};

    const float reach = solver.GetConfig().ArmReachLength;
    for (int frame = 0; frame < 15; ++frame)
        solver.Solve(kFixedDt, input);

    const FallBracingOutput& out = solver.GetOutput();
    EXPECT_EQ(out.ActiveMode, BracingMode::FloorBrace);
    EXPECT_LT(out.LeftArm.TargetWristPosition.y, input.LeftArm.ShoulderPosition.y);
    EXPECT_LT(out.RightArm.TargetWristPosition.y, input.RightArm.ShoulderPosition.y);
    EXPECT_LE((out.LeftArm.TargetWristPosition - input.LeftArm.ShoulderPosition).Length(), reach + 1.0e-3f);
    EXPECT_LE((out.RightArm.TargetWristPosition - input.RightArm.ShoulderPosition).Length(), reach + 1.0e-3f);
    EXPECT_LT(out.LeftArm.DesiredWristVelocity.y, 0.0f);
    EXPECT_GT(out.LeftArm.HandOpenBlend, 0.9f);
    EXPECT_GT(out.RightArm.HandOpenBlend, 0.9f);
}

TEST(FallBracingTests, WallStumbleBrakesStrictlyAlongWallNormalAndFlattensHands)
{
    FallBracingSolver solver;
    const Mathematics::Vector3 wallNormal(0.0f, 0.0f, -1.0f);
    FallBracingInput input;
    input.PelvisPosition = Mathematics::Vector3(0.0f, 0.95f, 0.0f);
    input.BodyVelocity = Mathematics::Vector3(0.0f, 0.0f, 2.2f);
    input.IsStumbling = true;
    input.WallPlane = SurfacePlane{Mathematics::Vector3(0.0f, 0.95f, 0.55f), wallNormal, true};

    // Far from wall first: wrist outside activation distance produces no braking force.
    input.LeftArm = ArmBracingInput{Mathematics::Vector3(-0.2f, 1.30f, 0.0f),
                                    Mathematics::Vector3(-0.22f, 1.25f, 0.05f),
                                    input.BodyVelocity};
    input.RightArm = ArmBracingInput{Mathematics::Vector3(0.2f, 1.30f, 0.0f),
                                     Mathematics::Vector3(0.22f, 1.25f, 0.05f),
                                     input.BodyVelocity};
    const FallBracingOutput farOut = solver.Solve(kFixedDt, input);
    EXPECT_EQ(farOut.ActiveMode, BracingMode::WallBrace);
    EXPECT_FLOAT_EQ(farOut.LeftArm.BrakingForce.Length(), 0.0f);

    // Move wrist within proximity threshold.
    input.LeftArm.CurrentWristPosition = Mathematics::Vector3(-0.22f, 1.25f, 0.35f);
    input.RightArm.CurrentWristPosition = Mathematics::Vector3(0.22f, 1.25f, 0.35f);
    const FallBracingOutput midOut = solver.Solve(kFixedDt, input);
    const float midForce = midOut.LeftArm.BrakingForce.Length();
    EXPECT_GT(midForce, 0.0f);
    EXPECT_NEAR(midOut.LeftArm.BrakingForce.x, 0.0f, 1.0e-4f);
    EXPECT_NEAR(midOut.LeftArm.BrakingForce.y, 0.0f, 1.0e-4f);
    EXPECT_LT(midOut.LeftArm.BrakingForce.z, 0.0f);

    // Move wrist even closer to wall: braking force strengthens and hand flattens open.
    input.LeftArm.CurrentWristPosition = Mathematics::Vector3(-0.22f, 1.25f, 0.50f);
    input.RightArm.CurrentWristPosition = Mathematics::Vector3(0.22f, 1.25f, 0.50f);
    for (int frame = 0; frame < 10; ++frame)
        solver.Solve(kFixedDt, input);

    const FallBracingOutput& nearOut = solver.GetOutput();
    EXPECT_GT(nearOut.LeftArm.BrakingForce.Length(), midForce);
    EXPECT_NEAR(nearOut.LeftArm.TargetPalmNormal.z, wallNormal.z, 1.0e-4f);
    EXPECT_GT(nearOut.LeftArm.HandOpenBlend, 0.9f);
    EXPECT_GT(nearOut.RightArm.HandOpenBlend, 0.9f);
}

TEST(FallBracingTests, RelaxesToZeroWhenInactive)
{
    FallBracingSolver solver;
    FallBracingInput input;
    input.HasLostSupport = true;
    input.BodyVelocity = Mathematics::Vector3(0.0f, -2.0f, 0.0f);
    input.LeftArm = ArmBracingInput{Mathematics::Vector3(-0.2f, 0.95f, 0.0f),
                                    Mathematics::Vector3(-0.2f, 0.10f, 0.0f),
                                    input.BodyVelocity};
    input.RightArm = ArmBracingInput{Mathematics::Vector3(0.2f, 0.95f, 0.0f),
                                     Mathematics::Vector3(0.2f, 0.10f, 0.0f),
                                     input.BodyVelocity};
    for (int frame = 0; frame < 15; ++frame)
        solver.Solve(kFixedDt, input);
    ASSERT_GT(solver.GetOutput().LeftArm.HandOpenBlend, 0.9f);

    input.HasLostSupport = false;
    input.InstabilityFactor = 0.0f;
    input.BodyVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    for (int frame = 0; frame < 30; ++frame)
        solver.Solve(kFixedDt, input);

    const FallBracingOutput& relaxed = solver.GetOutput();
    EXPECT_EQ(relaxed.ActiveMode, BracingMode::Inactive);
    EXPECT_FLOAT_EQ(relaxed.TotalBrakingForce.Length(), 0.0f);
    EXPECT_NEAR(relaxed.LeftArm.HandOpenBlend, 0.0f, 1.0e-3f);
    EXPECT_NEAR(relaxed.RightArm.HandOpenBlend, 0.0f, 1.0e-3f);
}

TEST(ActiveRagdollComponentTests, ComponentRegistrationFactoryAndSceneSchemaRoundTrip)
{
    ECS::ComponentRegistry::RegisterComponent<Components::ActiveRagdoll>("ActiveRagdoll");
    const Components::ActiveRagdoll defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ActiveRagdoll>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);
    RegisterActiveRagdollSceneSchemas();

    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    const auto addable = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(addable.begin(), addable.end(), typeId), addable.end());

    ECS::World world(nullptr);
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Components::ActiveRagdoll>(entity));

    Components::ActiveRagdoll modified = *world.GetComponent<Components::ActiveRagdoll>(entity);
    modified.Enabled = false;
    modified.RigMode = Components::ActiveRagdollRigMode::Quadruped;
    modified.PreviewImpulse = Components::ActiveRagdollImpulsePreset::WallStumble;
    modified.StepHeight = 0.27f;
    modified.MassKg = 92.5f;
    modified.MaxBrakingForce = 610.0f;
    world.AddComponentImmediate(entity, modified);

    const auto* stored = world.GetComponent<Components::ActiveRagdoll>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FALSE(stored->Enabled);
    EXPECT_EQ(stored->RigMode, Components::ActiveRagdollRigMode::Quadruped);
    EXPECT_EQ(stored->PreviewImpulse, Components::ActiveRagdollImpulsePreset::WallStumble);
    EXPECT_FLOAT_EQ(stored->StepHeight, 0.27f);
    EXPECT_FLOAT_EQ(stored->MassKg, 92.5f);
    EXPECT_FLOAT_EQ(stored->MaxBrakingForce, 610.0f);

    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("ActiveRagdoll");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle reloaded = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    std::string error;
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string prop = line.substr(dot + 1u, eq - (dot + 1u));
        const std::string val = line.substr(eq + 3u);
        EXPECT_TRUE(schema->ApplyProperty(world, reloaded, readCtx, prop, val, &error)) << line << ": " << error;
    }

    const auto* roundTripped = world.GetComponent<Components::ActiveRagdoll>(reloaded);
    ASSERT_NE(roundTripped, nullptr);
    EXPECT_FALSE(roundTripped->Enabled);
    EXPECT_EQ(roundTripped->RigMode, Components::ActiveRagdollRigMode::Quadruped);
    EXPECT_EQ(roundTripped->PreviewImpulse, Components::ActiveRagdollImpulsePreset::WallStumble);
    EXPECT_FLOAT_EQ(roundTripped->StepHeight, 0.27f);
    EXPECT_FLOAT_EQ(roundTripped->MassKg, 92.5f);
    EXPECT_FLOAT_EQ(roundTripped->MaxBrakingForce, 610.0f);
}

TEST(ActiveRagdollSystemTests, HeadlessSimulationTicksBalanceImpulseRecoveryAndCleanup)
{
    ECS::World world(nullptr);
    const std::uint64_t worldId = world.GetWorldId();
    ActiveRagdollSystem::ClearWorld(worldId);

    const ECS::EntityHandle entity = world.CreateEntity();
    Components::WorldTransform wt{};
    wt.Position = Mathematics::WorldPosition{0.0, 0.0, 0.0};
    wt.Basis = Mathematics::Matrix3x3::Identity();
    wt.Version = 1u;
    world.AddComponentImmediate(entity, wt);

    Components::ActiveRagdoll comp{};
    comp.Enabled = true;
    comp.RigMode = Components::ActiveRagdollRigMode::Biped;
    world.AddComponentImmediate(entity, comp);

    ActiveRagdollSystem system;
    system.Update(world, kFixedDt);

    BalanceSnapshot snap{};
    ASSERT_TRUE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));
    EXPECT_EQ(snap.State, BalanceState::Balanced);

    ASSERT_TRUE(ActiveRagdollSystem::TriggerPushImpulse(
        worldId,
        entity,
        ContactImpulse{Mathematics::Vector3{0.0f, 1.0f, 0.0f}, Mathematics::Vector3{0.0f, 0.0f, 15.0f}}));
    ASSERT_TRUE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));
    EXPECT_EQ(snap.State, BalanceState::Recovering);

    for (int i = 0; i < 150; ++i)
        system.Update(world, kFixedDt);

    ASSERT_TRUE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));
    EXPECT_EQ(snap.State, BalanceState::Balanced);

    // Disabled entities are skipped and released when not seen.
    Components::ActiveRagdoll disabled = comp;
    disabled.Enabled = false;
    world.AddComponentImmediate(entity, disabled);
    system.Update(world, kFixedDt);
    EXPECT_FALSE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));

    // Re-enable and verify explicit ClearWorld cleanup.
    world.AddComponentImmediate(entity, comp);
    system.Update(world, kFixedDt);
    ASSERT_TRUE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));
    ActiveRagdollSystem::ClearWorld(worldId);
    EXPECT_FALSE(ActiveRagdollSystem::GetLastBalanceOutput(worldId, entity, snap));
}

} // namespace
} // namespace GameEngine::ActiveRagdoll
