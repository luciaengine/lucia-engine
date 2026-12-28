#include <gtest/gtest.h>

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationPose.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/InertializationNode.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Angle.h"

#include <cmath>
#include <memory>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::ToRadians;
using GameEngine::Mathematics::Vector3;

namespace
{
class MovingPoseNode final : public AnimGraphNode
{
public:
    Vector3 Position{0.0f, 0.0f, 0.0f};
    Vector3 Velocity{0.0f, 0.0f, 0.0f};
    Quaternion Rotation = Quaternion::Identity();
    Vector3 Scale{1.0f, 1.0f, 1.0f};

    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override
    {
        Position = Position + Velocity * ctx.DeltaTime;
        outPose.Resize(1u);
        outPose.Positions[0] = Position;
        outPose.Rotations[0] = Rotation;
        outPose.Scales[0] = Scale;
    }
};
} // namespace

TEST(InertializationNodeTests, QuinticCurveSatisfiesC0C1AndC2Endpoints)
{
    QuinticInertializer curve;
    curve.Configure(2.0f, 3.5f, 0.4f, 0.05f, 1.0f);

    EXPECT_NEAR(curve.Evaluate(0.0f), 2.0f, 1e-5f);
    EXPECT_NEAR(curve.EvaluateVelocity(0.0f), 3.5f, 1e-4f);
    EXPECT_NEAR(curve.EvaluateAcceleration(0.0f), curve.A0, 1e-4f);

    EXPECT_NEAR(curve.Evaluate(curve.Duration), 0.0f, 1e-5f);
    EXPECT_NEAR(curve.EvaluateVelocity(curve.Duration), 0.0f, 1e-4f);
    EXPECT_NEAR(curve.EvaluateAcceleration(curve.Duration), 0.0f, 1e-4f);

    // Finite-difference slope at t=0 matches initial velocity V0.
    constexpr float kEps = 1e-3f;
    const float fdVel = (curve.Evaluate(kEps) - curve.Evaluate(0.0f)) / kEps;
    EXPECT_NEAR(fdVel, 3.5f, 0.05f);
}

TEST(InertializationNodeTests, HalfLifeDecaysZeroVelocityOffsetToHalfAtMidpoint)
{
    QuinticInertializer curve;
    constexpr float kHalfLife = 0.2f;
    curve.Configure(4.0f, 0.0f, kHalfLife * 2.0f, 0.05f, 1.0f);
    EXPECT_NEAR(curve.Evaluate(kHalfLife), 2.0f, 1e-4f);
}

TEST(InertializationNodeTests, NodePreservesC0AndC1ContinuityAcrossSwitch)
{
    auto nodeA = std::make_unique<MovingPoseNode>();
    nodeA->Position = Vector3(0.0f, 0.0f, 0.0f);
    nodeA->Velocity = Vector3(4.0f, 0.0f, 0.0f);
    nodeA->Rotation = Quaternion::Identity();

    auto nodeB = std::make_unique<MovingPoseNode>();
    nodeB->Position = Vector3(5.0f, 2.0f, -1.0f);
    nodeB->Rotation = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(90.0f));
    nodeB->Scale = Vector3(1.5f, 1.5f, 1.5f);

    InertializationNode inertial;
    inertial.SetMinDuration(0.05f);
    inertial.SetMaxDuration(0.8f);
    inertial.SetHalfLife(0.15f);
    inertial.AddInput(std::move(nodeA));
    inertial.AddInput(std::move(nodeB));

    EvaluationContext ctx{};
    ctx.DeltaTime = 1.0f / 60.0f;
    AnimationPose out;
    out.Resize(1u);

    // Warm up history on moving input A.
    inertial.Evaluate(ctx, out);
    inertial.Evaluate(ctx, out);
    const Vector3 preSwitchPos = out.Positions[0];
    const Quaternion preSwitchRot = out.Rotations[0];

    // Switch to distant input B with zero-dt probe to confirm exact C0 continuity.
    inertial.SetActiveInput(1u, 0.3f);
    ctx.DeltaTime = 0.0f;
    inertial.Evaluate(ctx, out);
    EXPECT_TRUE(inertial.IsTransitioning());
    EXPECT_NEAR(out.Positions[0].x, preSwitchPos.x, 1e-4f);
    EXPECT_NEAR(out.Positions[0].y, preSwitchPos.y, 1e-4f);
    EXPECT_NEAR(out.Positions[0].z, preSwitchPos.z, 1e-4f);
    EXPECT_LT(AngleBetweenRadians(out.Rotations[0], preSwitchRot), 1e-4f);

    // Next step continues forward along +X (C1 continuity against Velocity.x = +4.0).
    ctx.DeltaTime = 1.0f / 60.0f;
    inertial.Evaluate(ctx, out);
    EXPECT_GT(out.Positions[0].x, preSwitchPos.x);
    const float firstStepVel = (out.Positions[0].x - preSwitchPos.x) / ctx.DeltaTime;
    EXPECT_NEAR(firstStepVel, 4.0f, 1.5f);

    // After duration completes, output matches target B exactly.
    for (int i = 0; i < 40; ++i)
        inertial.Evaluate(ctx, out);
    EXPECT_FALSE(inertial.IsTransitioning());
    EXPECT_NEAR(out.Positions[0].x, 5.0f, 1e-4f);
    EXPECT_NEAR(out.Positions[0].y, 2.0f, 1e-4f);
    EXPECT_NEAR(out.Scales[0].x, 1.5f, 1e-4f);
    EXPECT_LT(AngleBetweenRadians(out.Rotations[0], Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(90.0f))), 1e-3f);
}
