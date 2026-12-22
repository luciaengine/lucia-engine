#include <gtest/gtest.h>

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationGraph/AnimationGraphPlayer.h"
#include "Animation/AnimationGraph/AnimationGraphSerializer.h"
#include "Animation/AnimationPose.h"
#include "Animation/BoneSpringSolver.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/BoneSpringNode.h"
#include "Animation/Nodes/ClipPlayerNode.h"
#include "Animation/PoseUtilities.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Memory/AllocationCountScope.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::Vector3;

namespace
{

class StaticPoseNode final : public AnimGraphNode
{
public:
    AnimationPose Pose;

    void Evaluate(EvaluationContext& /*ctx*/, AnimationPose& outPose) override
    {
        outPose.CopyFrom(Pose);
    }
};

void BuildVerticalChain(AnimationPose& outPose, std::vector<int32_t>& outParents)
{
    outPose.Resize(3u);
    outPose.Positions[0] = Vector3(0.0f, 1.0f, 0.0f);
    outPose.Positions[1] = Vector3(0.0f, -0.3f, 0.0f);
    outPose.Positions[2] = Vector3(0.0f, -0.3f, 0.0f);
    outParents = {-1, 0, 1};
}

} // namespace

TEST(BoneSpringTests, LagAndSettleOnRootMotion)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    seg1.Stiffness = 40.0f;
    seg1.Damping = 6.0f;
    seg1.GravityScale = 0.0f;

    BoneSpringSolver solver;
    solver.Configure({&seg1, 1u});

    BoneSpringEnvironment env{};
    env.Gravity = Vector3(0.0f, 0.0f, 0.0f);

    AnimationPose pose;
    pose.CopyFrom(restPose);
    solver.Solve(pose, parents, 1.0f / 60.0f, env);

    // Move root abruptly along +X: child tip should trail behind at lower X.
    AnimationPose movedPose;
    movedPose.CopyFrom(restPose);
    movedPose.Positions[0].x = 2.0f;
    solver.Solve(movedPose, parents, 1.0f / 60.0f, env);

    ASSERT_EQ(solver.GetStates().size(), 1u);
    const Vector3 laggedTip = solver.GetStates()[0].TipPosition;
    EXPECT_LT(laggedTip.x, 1.95f);

    // Hold root stationary at X = 2.0: spring settles back beneath X = 2.0.
    for (int step = 0; step < 90; ++step)
    {
        movedPose.CopyFrom(restPose);
        movedPose.Positions[0].x = 2.0f;
        solver.Solve(movedPose, parents, 1.0f / 60.0f, env);
    }

    const Vector3 settledTip = solver.GetStates()[0].TipPosition;
    EXPECT_NEAR(settledTip.x, 2.0f, 0.03f);
    EXPECT_NEAR(settledTip.y, 0.4f, 0.03f);
}

TEST(BoneSpringTests, GravityAndWindDeflectionAndLargeDtStability)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    seg1.Stiffness = 28.0f;
    seg1.Damping = 5.0f;
    seg1.GravityScale = 1.0f;
    seg1.WindScale = 2.0f;

    BoneSpringConfig seg2 = seg1;
    seg2.BoneIndex = 2u;
    const BoneSpringConfig configs[2] = {seg1, seg2};

    BoneSpringSolver solver;
    solver.Configure(configs);

    BoneSpringEnvironment env{};
    env.Gravity = Vector3(0.0f, -9.81f, 0.0f);
    env.WindVelocity = Vector3(6.0f, 0.0f, 0.0f);

    AnimationPose pose;
    for (int step = 0; step < 60; ++step)
    {
        pose.CopyFrom(restPose);
        solver.Solve(pose, parents, 1.0f / 60.0f, env);
    }

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(pose, parents);
    const Vector3 rotatedTipDir = world.Rotations[1].Rotate(Vector3(0.0f, -1.0f, 0.0f));
    EXPECT_GT(rotatedTipDir.x, 0.1f); // wind blew hanging chain toward +X

    // Inject a 0.5 s hitch spike; substepping keeps tip state finite and bounded.
    pose.CopyFrom(restPose);
    solver.Solve(pose, parents, 0.5f, env);
    for (const BoneSpringState& st : solver.GetStates())
    {
        EXPECT_TRUE(std::isfinite(st.TipPosition.x));
        EXPECT_TRUE(std::isfinite(st.TipPosition.y));
        EXPECT_TRUE(std::isfinite(st.TipPosition.z));
        EXPECT_TRUE(std::isfinite(st.TipVelocity.LengthSquared()));
    }
}

TEST(BoneSpringTests, AngularConeLimitClampsExtremeDeflection)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    constexpr float kMaxAngle = 0.35f; // ~20 degrees
    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.4f, 0.0f);
    seg1.Stiffness = 5.0f;
    seg1.Damping = 1.0f;
    seg1.WindScale = 25.0f;
    seg1.MaxAngleRadians = kMaxAngle;

    BoneSpringSolver solver;
    solver.Configure({&seg1, 1u});

    BoneSpringEnvironment env{};
    env.WindVelocity = Vector3(40.0f, 0.0f, 0.0f);

    AnimationPose pose;
    for (int step = 0; step < 30; ++step)
    {
        pose.CopyFrom(restPose);
        solver.Solve(pose, parents, 1.0f / 60.0f, env);
    }

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(pose, parents);
    const Vector3 restDir(0.0f, -1.0f, 0.0f);
    const Vector3 actualDir = world.Rotations[1].Rotate(restDir).Normalize();
    const float cosAngle = std::clamp(Vector3::Dot(restDir, actualDir), -1.0f, 1.0f);
    const float actualAngle = std::acos(cosAngle);
    EXPECT_LE(actualAngle, kMaxAngle + 1e-3f);
    EXPECT_GT(actualAngle, kMaxAngle - 0.05f);
}

TEST(BoneSpringTests, CapsuleAndSphereCollisionPushesBoneOut)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    seg1.Stiffness = 20.0f;
    seg1.Damping = 4.0f;
    seg1.CollisionRadius = 0.04f;
    seg1.MaxAngleRadians = 1.57f;

    // Capsule attached to root bone 0 right beneath bone 1 rest tip (world y = 0.4).
    BoneSpringCollider capsule{};
    capsule.Type = BoneSpringCollider::Shape::Capsule;
    capsule.AttachBoneIndex = 0;
    capsule.PointA = Vector3(0.0f, -0.75f, 0.0f);
    capsule.PointB = Vector3(0.0f, -0.50f, 0.0f);
    capsule.Radius = 0.14f;

    BoneSpringSolver solver;
    solver.Configure({&seg1, 1u}, {&capsule, 1u});

    BoneSpringEnvironment env{};
    env.WindVelocity = Vector3(0.0f, 0.0f, 0.0f);

    AnimationPose pose;
    for (int step = 0; step < 25; ++step)
    {
        pose.CopyFrom(restPose);
        solver.Solve(pose, parents, 1.0f / 60.0f, env);
    }

    const Vector3 tip = solver.GetStates()[0].TipPosition;
    // Tip must be pushed out at least col.Radius + seg1.CollisionRadius from capsule segment y in [0.25, 0.50] at (0, y, 0).
    const float clampedY = std::clamp(tip.y, 0.25f, 0.50f);
    const Vector3 closestOnAxis(0.0f, clampedY, 0.0f);
    const float distToCapsuleAxis = (tip - closestOnAxis).Length();
    EXPECT_GE(distToCapsuleAxis, capsule.Radius + seg1.CollisionRadius - 1e-3f);
}

TEST(BoneSpringTests, TeleportResetsWithoutVelocitySpike)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    seg1.Stiffness = 30.0f;
    seg1.Damping = 4.0f;

    BoneSpringSolver solver;
    solver.Configure({&seg1, 1u});

    BoneSpringEnvironment env{};
    env.TeleportDistanceThreshold = 5.0f;

    AnimationPose pose;
    pose.CopyFrom(restPose);
    solver.Solve(pose, parents, 1.0f / 60.0f, env);

    // Teleport root +50 m along X: solver snaps cleanly with zero velocity spike.
    pose.CopyFrom(restPose);
    pose.Positions[0].x = 50.0f;
    solver.Solve(pose, parents, 1.0f / 60.0f, env);

    ASSERT_EQ(solver.GetStates().size(), 1u);
    EXPECT_NEAR(solver.GetStates()[0].TipPosition.x, 50.0f, 1e-4f);
    EXPECT_NEAR(solver.GetStates()[0].TipPosition.y, 0.4f, 1e-4f);
    EXPECT_NEAR(solver.GetStates()[0].TipVelocity.Length(), 0.0f, 1e-5f);
}

TEST(BoneSpringTests, BoneSpringNodeZeroSteadyStateAllocations)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);

    auto source = std::make_unique<StaticPoseNode>();
    source->Pose.CopyFrom(restPose);

    BoneSpringConfig seg1{};
    seg1.BoneIndex = 1u;
    seg1.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    seg1.Stiffness = 32.0f;
    seg1.Damping = 6.0f;
    seg1.WindScale = 1.5f;

    BoneSpringEnvironment env{};
    env.WindVelocity = Vector3(4.0f, 0.0f, 0.0f);

    BoneSpringCollider sphere{};
    sphere.Type = BoneSpringCollider::Shape::Sphere;
    sphere.AttachBoneIndex = -1;
    sphere.PointA = Vector3(0.2f, 0.4f, 0.0f);
    sphere.Radius = 0.1f;

    BoneSpringNode node;
    node.SetSource(std::move(source));
    node.SetParentIndices(parents);
    node.SetConfigs({&seg1, 1u});
    node.SetColliders({&sphere, 1u});
    node.SetEnvironment(env);
    node.SetWeight(1.0f);

    EvaluationContext ctx{};
    ctx.DeltaTime = 1.0f / 60.0f;

    AnimationPose outPose;
    outPose.CopyFrom(restPose);

    // Warmup populates scratch capacities.
    node.Evaluate(ctx, outPose);
    node.Evaluate(ctx, outPose);

    std::uint64_t allocationsObserved = 0u;
    {
        GameEngine::Memory::AllocationCountScope scope(GameEngine::Memory::CountWindow::ThisThread);
        for (int step = 0; step < 10; ++step)
            node.Evaluate(ctx, outPose);
        allocationsObserved = scope.Count();
    }

    EXPECT_EQ(allocationsObserved, 0u);
    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(outPose, parents);
    EXPECT_GT(world.Rotations[1].Rotate(Vector3(0.0f, -1.0f, 0.0f)).x, 0.05f);
}

TEST(BoneSpringTests, BoneSpringNodeRoundTripsThroughAnimationGraphSerializer)
{
    auto springNode = std::make_unique<BoneSpringNode>();
    springNode->SetSource(std::make_unique<ClipPlayerNode>());
    springNode->SetParentIndices({-1, 0, 1});
    springNode->SetWeight(0.85f);

    BoneSpringEnvironment env{};
    env.Gravity = Vector3(0.0f, -12.0f, 0.0f);
    env.WindVelocity = Vector3(3.5f, 0.0f, -1.0f);
    env.MaxStepDeltaTime = 1.0f / 120.0f;
    env.MaxSubsteps = 6u;
    env.TeleportDistanceThreshold = 8.0f;
    springNode->SetEnvironment(env);

    BoneSpringConfig cfg1{};
    cfg1.BoneIndex = 1u;
    cfg1.TipOffset = Vector3(0.0f, -0.35f, 0.0f);
    cfg1.Stiffness = 45.0f;
    cfg1.Damping = 7.0f;
    cfg1.WindScale = 1.8f;
    cfg1.MaxAngleRadians = 0.75f;
    BoneSpringConfig cfg2 = cfg1;
    cfg2.BoneIndex = 2u;
    const BoneSpringConfig configs[2] = {cfg1, cfg2};
    springNode->SetConfigs(configs);

    BoneSpringCollider colSphere{};
    colSphere.Type = BoneSpringCollider::Shape::Sphere;
    colSphere.AttachBoneIndex = 0;
    colSphere.PointA = Vector3(0.1f, -0.2f, 0.0f);
    colSphere.Radius = 0.15f;
    BoneSpringCollider colCapsule{};
    colCapsule.Type = BoneSpringCollider::Shape::Capsule;
    colCapsule.AttachBoneIndex = 1;
    colCapsule.PointA = Vector3(0.0f, 0.0f, 0.0f);
    colCapsule.PointB = Vector3(0.0f, -0.3f, 0.0f);
    colCapsule.Radius = 0.08f;
    const BoneSpringCollider colliders[2] = {colSphere, colCapsule};
    springNode->SetColliders(colliders);

    AnimationGraphPlayer player;
    player.RootNode = std::move(springNode);

    const nlohmann::json serialized = AnimationGraphSerializer::Serialize(player);
    ASSERT_TRUE(serialized.contains("rootNode"));
    EXPECT_EQ(serialized["rootNode"].value("type", ""), "BoneSpring");

    std::unique_ptr<AnimationGraphPlayer> roundTripped = AnimationGraphSerializer::Deserialize(serialized);
    ASSERT_NE(roundTripped, nullptr);
    auto* rtSpring = dynamic_cast<BoneSpringNode*>(roundTripped->RootNode.get());
    ASSERT_NE(rtSpring, nullptr);
    EXPECT_NE(dynamic_cast<const ClipPlayerNode*>(rtSpring->GetSource()), nullptr);

    EXPECT_FLOAT_EQ(rtSpring->GetWeight(), 0.85f);
    ASSERT_EQ(rtSpring->GetParentIndices().size(), 3u);
    EXPECT_EQ(rtSpring->GetParentIndices()[2], 1);
    EXPECT_FLOAT_EQ(rtSpring->GetEnvironment().Gravity.y, -12.0f);
    EXPECT_FLOAT_EQ(rtSpring->GetEnvironment().WindVelocity.x, 3.5f);
    EXPECT_EQ(rtSpring->GetEnvironment().MaxSubsteps, 6u);

    ASSERT_EQ(rtSpring->GetSolver().GetConfigs().size(), 2u);
    EXPECT_EQ(rtSpring->GetSolver().GetConfigs()[0].BoneIndex, 1u);
    EXPECT_FLOAT_EQ(rtSpring->GetSolver().GetConfigs()[0].Stiffness, 45.0f);
    EXPECT_FLOAT_EQ(rtSpring->GetSolver().GetConfigs()[1].MaxAngleRadians, 0.75f);

    ASSERT_EQ(rtSpring->GetSolver().GetColliders().size(), 2u);
    EXPECT_EQ(rtSpring->GetSolver().GetColliders()[0].Type, BoneSpringCollider::Shape::Sphere);
    EXPECT_EQ(rtSpring->GetSolver().GetColliders()[1].Type, BoneSpringCollider::Shape::Capsule);
    EXPECT_FLOAT_EQ(rtSpring->GetSolver().GetColliders()[1].Radius, 0.08f);
}

TEST(BoneSpringTests, NonFiniteDtChildScaleAndDuplicateBoneConfigAreSafe)
{
    AnimationPose restPose;
    std::vector<int32_t> parents;
    BuildVerticalChain(restPose, parents);
    // Child bone's own scale must not shift its world position in parent space.
    restPose.Scales[1] = Vector3(5.0f, 5.0f, 5.0f);

    BoneSpringConfig cfg{};
    cfg.BoneIndex = 1u;
    cfg.TipOffset = Vector3(0.0f, -0.3f, 0.0f);
    cfg.Stiffness = 30.0f;
    cfg.Damping = 4.0f;
    cfg.GravityScale = 1.0f;

    BoneSpringEnvironment env{};
    env.Gravity = Vector3(0.0f, -9.81f, 0.0f);

    // 1. Non-finite dt must not poison tip state or rotations.
    {
        BoneSpringSolver solver;
        solver.Configure({&cfg, 1u});
        AnimationPose pose;
        pose.CopyFrom(restPose);
        solver.Solve(pose, parents, std::numeric_limits<float>::quiet_NaN(), env);
        solver.Solve(pose, parents, 1.0f / 60.0f, env);
        EXPECT_TRUE(std::isfinite(solver.GetStates()[0].TipPosition.x));
        EXPECT_TRUE(std::isfinite(solver.GetStates()[0].TipPosition.y));
        EXPECT_TRUE(std::isfinite(solver.GetStates()[0].TipPosition.z));
        EXPECT_TRUE(std::isfinite(pose.Rotations[1].GetGLM().w));
    }

    // 2. Child local scale must not displace bone root (expected root y = 1.0 - 0.3 = 0.7).
    {
        BoneSpringSolver solver;
        solver.Configure({&cfg, 1u});
        AnimationPose pose;
        pose.CopyFrom(restPose);
        solver.Solve(pose, parents, 1.0f / 60.0f, env);
        EXPECT_NEAR(solver.GetStates()[0].LastRootPosition.y, 0.7f, 1.0e-4f);
    }

    // 3. Duplicate BoneIndex configs must not overwrite the solved bone rotation with Identity.
    {
        AnimationPose windPose;
        std::vector<int32_t> windParents;
        BuildVerticalChain(windPose, windParents);
        BoneSpringConfig dup[2] = {cfg, cfg};
        BoneSpringEnvironment windEnv = env;
        windEnv.WindVelocity = Vector3(8.0f, 0.0f, 0.0f);

        BoneSpringSolver singleSolver;
        singleSolver.Configure({&cfg, 1u});
        AnimationPose singlePose;
        singlePose.CopyFrom(windPose);

        BoneSpringSolver dupSolver;
        dupSolver.Configure(dup);
        AnimationPose dupPose;
        dupPose.CopyFrom(windPose);

        for (int i = 0; i < 10; ++i)
        {
            singlePose.CopyFrom(windPose);
            dupPose.CopyFrom(windPose);
            singleSolver.Solve(singlePose, windParents, 1.0f / 60.0f, windEnv);
            dupSolver.Solve(dupPose, windParents, 1.0f / 60.0f, windEnv);
        }
        EXPECT_NEAR(dupPose.Rotations[1].GetGLM().z, singlePose.Rotations[1].GetGLM().z, 1.0e-4f);
        EXPECT_NEAR(dupPose.Rotations[1].GetGLM().w, singlePose.Rotations[1].GetGLM().w, 1.0e-4f);
    }
}
