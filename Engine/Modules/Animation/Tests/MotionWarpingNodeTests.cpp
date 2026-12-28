#include <gtest/gtest.h>

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationPose.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/MotionWarpingNode.h"
#include "Animation/PoseUtilities.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Angle.h"

#include <memory>
#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::ToRadians;
using GameEngine::Mathematics::Vector3;

namespace
{
class StaticPoseNode final : public AnimGraphNode
{
public:
    AnimationPose Pose;
    void Evaluate(EvaluationContext& /*ctx*/, AnimationPose& outPose) override { outPose.CopyFrom(Pose); }
};
} // namespace

TEST(MotionWarpingNodeTests, WarpsOrientationAndCounterRotatesSpine)
{
    AnimationPose basePose;
    basePose.Resize(3u);
    basePose.Positions[0] = Vector3(0.0f, 1.0f, 0.0f);
    basePose.Positions[1] = Vector3(0.0f, 0.4f, 0.0f);
    basePose.Positions[2] = Vector3(0.0f, 0.4f, 0.0f);
    const std::vector<int32_t> parents = {-1, 0, 1};
    const uint32_t spineBones[2] = {1u, 2u};

    auto src = std::make_unique<StaticPoseNode>();
    src->Pose = basePose;

    MotionWarpingNode warp;
    warp.SetSource(std::move(src));
    warp.SetParentIndices(parents);
    warp.SetOrientationWarpBones(0u, spineBones);
    warp.SetDesiredMovementDirection(Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f));
    warp.SetOrientationWarpWeight(1.0f);

    EXPECT_NEAR(warp.GetOrientationWarpAngle(), ToRadians(90.0f), 1e-4f);

    EvaluationContext ctx{};
    AnimationPose out;
    warp.Evaluate(ctx, out);

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(out, parents);
    const Vector3 hipForward = world.Rotations[0].Rotate(Vector3(0.0f, 0.0f, 1.0f));
    const Vector3 chestForward = world.Rotations[2].Rotate(Vector3(0.0f, 0.0f, 1.0f));
    EXPECT_NEAR(hipForward.x, 1.0f, 0.01f);
    EXPECT_NEAR(chestForward.z, 1.0f, 0.01f);
}

TEST(MotionWarpingNodeTests, ScalesStrideFootTargetsWithTwoBoneIK)
{
    AnimationPose basePose;
    basePose.Resize(4u);
    // 0: pelvis, 1: left hip, 2: left knee, 3: left foot (bent knee stride forward along +Z)
    basePose.Positions[0] = Vector3(0.0f, 1.0f, 0.0f);
    basePose.Positions[1] = Vector3(-0.15f, -0.05f, 0.0f);
    basePose.Positions[2] = Vector3(0.0f, -0.45f, 0.25f);
    basePose.Positions[3] = Vector3(0.0f, -0.45f, 0.15f);
    const std::vector<int32_t> parents = {-1, 0, 1, 2};

    auto src = std::make_unique<StaticPoseNode>();
    src->Pose = basePose;

    StrideWarpSettings stride{};
    stride.Enabled = true;
    stride.PelvisBoneIndex = 0u;
    stride.LeftHipBoneIndex = 1u;
    stride.LeftKneeBoneIndex = 2u;
    stride.LeftFootBoneIndex = 3u;
    stride.RightHipBoneIndex = 99u; // unused
    stride.RightKneeBoneIndex = 99u;
    stride.RightFootBoneIndex = 99u;
    stride.MinStrideScale = 0.5f;
    stride.MaxStrideScale = 1.5f;
    stride.Weight = 1.0f;

    MotionWarpingNode warp;
    warp.SetSource(std::move(src));
    warp.SetParentIndices(parents);
    warp.SetStrideWarpSettings(stride);
    warp.SetStrideWarpScale(0.5f);

    EvaluationContext ctx{};
    AnimationPose out;
    warp.Evaluate(ctx, out);

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(out, parents);
    EXPECT_NEAR(world.Positions[3].z, 0.2f, 0.04f);
}

TEST(MotionWarpingNodeTests, TargetSyncWindowSteersRootMotionToGoal)
{
    MotionWarpingNode warp;
    MotionWarpWindow window{};
    window.Name = "Vault";
    window.StartTime = 0.2f;
    window.EndTime = 1.2f;
    window.TargetPosition = Vector3(4.0f, 1.0f, 0.0f);
    window.TargetRotation = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(90.0f));
    warp.AddWarpWindow(window);

    RootMotionDelta authored{};
    authored.Translation = Vector3(0.1f, 0.0f, 0.0f);

    const RootMotionDelta warped = warp.WarpRootMotion(
        authored,
        Vector3(0.0f, 0.0f, 0.0f),
        Quaternion::Identity(),
        0.2f,
        0.25f);

    // alpha = 0.25 / (1.2 - 0.2) = 0.25 -> move 1/4 of remaining (4, 1, 0).
    EXPECT_NEAR(warped.Translation.x, 1.0f, 1e-4f);
    EXPECT_NEAR(warped.Translation.y, 0.25f, 1e-4f);
    EXPECT_NEAR(AngleBetweenRadians(Quaternion::Identity(), warped.Rotation), ToRadians(22.5f), 0.01f);

    // Outside the window, authored root motion passes through untouched.
    const RootMotionDelta outside = warp.WarpRootMotion(
        authored,
        Vector3(0.0f, 0.0f, 0.0f),
        Quaternion::Identity(),
        1.5f,
        0.25f);
    EXPECT_NEAR(outside.Translation.x, 0.1f, 1e-5f);
}
