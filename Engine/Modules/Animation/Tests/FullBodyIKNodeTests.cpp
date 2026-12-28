#include <gtest/gtest.h>

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationPose.h"
#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/FullBodyIKNode.h"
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

void BuildBranchingBody(AnimationPose& pose, std::vector<int32_t>& parents)
{
    // 0: Pelvis -> 1: Spine -> 2: LeftShoulder -> 3: LeftHand
    //                       -> 4: RightShoulder -> 5: RightHand
    pose.Resize(6u);
    pose.Positions[0] = Vector3(0.0f, 1.0f, 0.0f);
    pose.Positions[1] = Vector3(0.0f, 0.5f, 0.0f);
    pose.Positions[2] = Vector3(-0.3f, 0.3f, 0.0f);
    pose.Positions[3] = Vector3(-0.7f, 0.0f, 0.0f);
    pose.Positions[4] = Vector3(0.3f, 0.3f, 0.0f);
    pose.Positions[5] = Vector3(0.7f, 0.0f, 0.0f);
    parents = {-1, 0, 1, 2, 1, 4};
}
} // namespace

TEST(FullBodyIKNodeTests, ConvergesMultipleEffectorsSimultaneously)
{
    AnimationPose basePose;
    std::vector<int32_t> parents;
    BuildBranchingBody(basePose, parents);

    auto src = std::make_unique<StaticPoseNode>();
    src->Pose = basePose;

    const Vector3 leftTarget(-0.75f, 2.0f, 0.25f);
    const Vector3 rightTarget(0.8f, 1.9f, -0.2f);

    FullBodyIKNode fbik;
    fbik.SetSource(std::move(src));
    fbik.SetParentIndices(parents);
    fbik.AddEffector({3u, leftTarget, Quaternion::Identity(), 1.0f, 0.0f, 1u, 0u});
    fbik.AddEffector({5u, rightTarget, Quaternion::Identity(), 1.0f, 0.0f, 1u, 0u});
    fbik.SetMaxIterations(30u);
    fbik.SetTolerance(0.01f);

    EvaluationContext ctx{};
    AnimationPose result;
    fbik.Evaluate(ctx, result);

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(result, parents);
    EXPECT_LT((world.Positions[3] - leftTarget).Length(), 0.2f);
    EXPECT_LT((world.Positions[5] - rightTarget).Length(), 0.2f);
}

TEST(FullBodyIKNodeTests, EnforcesSwingTwistAngularLimits)
{
    BoneAngularLimit limit{};
    limit.BoneIndex = 1u;
    limit.RestLocalRotation = Quaternion::Identity();
    limit.TwistAxis = Vector3(0.0f, 1.0f, 0.0f);
    limit.MaxSwingRadians = ToRadians(25.0f);
    limit.MinTwistRadians = ToRadians(-15.0f);
    limit.MaxTwistRadians = ToRadians(15.0f);

    const Quaternion bigTwist = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), ToRadians(80.0f));
    const Quaternion clampedTwist = FullBodyIKNode::ClampBoneRotation(bigTwist, limit);
    EXPECT_NEAR(AngleBetweenRadians(Quaternion::Identity(), clampedTwist), ToRadians(15.0f), 0.01f);

    const Quaternion bigSwing = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), ToRadians(75.0f));
    const Quaternion clampedSwing = FullBodyIKNode::ClampBoneRotation(bigSwing, limit);
    EXPECT_NEAR(AngleBetweenRadians(Quaternion::Identity(), clampedSwing), ToRadians(25.0f), 0.01f);
}

TEST(FullBodyIKNodeTests, BalanceShiftPullsCenterOfMassTowardSupportCenter)
{
    AnimationPose basePose;
    std::vector<int32_t> parents;
    BuildBranchingBody(basePose, parents);
    basePose.Positions[0] = Vector3(0.5f, 1.0f, 0.0f);

    auto src = std::make_unique<StaticPoseNode>();
    src->Pose = basePose;

    FullBodyBalanceSettings balance{};
    balance.Enabled = true;
    balance.PelvisBoneIndex = 0u;
    balance.SupportCenter = Vector3(0.0f, 0.0f, 0.0f);
    balance.Weight = 1.0f;
    balance.MaxShiftDistance = 0.4f;

    FullBodyIKNode fbik;
    fbik.SetSource(std::move(src));
    fbik.SetParentIndices(parents);
    fbik.SetBalanceSettings(balance);
    fbik.AddEffector({3u, Vector3(-0.6f, 1.8f, 0.0f), Quaternion::Identity(), 0.25f, 0.0f, 0u, 2u});
    fbik.SetMaxIterations(8u);

    EvaluationContext ctx{};
    AnimationPose result;
    fbik.Evaluate(ctx, result);

    EXPECT_LT(result.Positions[0].x, basePose.Positions[0].x);
    EXPECT_LE(std::abs(result.Positions[0].x - basePose.Positions[0].x), balance.MaxShiftDistance + 1e-4f);
}
