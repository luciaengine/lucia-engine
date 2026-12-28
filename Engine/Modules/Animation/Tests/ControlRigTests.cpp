#include <gtest/gtest.h>

#include "Animation/AnimationPose.h"
#include "Animation/ControlRig.h"
#include "Animation/PoseUtilities.h"
#include "Mathematics/Angle.h"

#include <vector>

using namespace GameEngine::Animation;
using GameEngine::Mathematics::Quaternion;
using GameEngine::Mathematics::ToRadians;
using GameEngine::Mathematics::Vector3;

TEST(ControlRigTests, RejectsCyclesAndPinTypeMismatches)
{
    ControlRig rig;

    ControlRigNode addA{};
    addA.Type = ControlRigNodeType::MathOp;
    addA.MathOp = ControlRigMathOp::Add;
    addA.DefaultValue = 0.0f;

    ControlRigNode addB = addA;
    const uint32_t idA = rig.AddNode(addA);
    const uint32_t idB = rig.AddNode(addB);

    ASSERT_TRUE(rig.Connect(idA, idB, ControlRigPin::InputA));
    EXPECT_TRUE(rig.WouldCreateCycle(idB, idA));
    ASSERT_TRUE(rig.Connect(idB, idA, ControlRigPin::InputA));
    EXPECT_FALSE(rig.Compile());
    EXPECT_FALSE(rig.GetLastError().empty());

    AnimationPose pose;
    pose.Resize(1u);
    EXPECT_FALSE(rig.Evaluate(pose, {-1}, 1.0f / 60.0f));

    ControlRigNode vecParam{};
    vecParam.Type = ControlRigNodeType::Parameter;
    vecParam.DefaultValue = Vector3(1.0f, 2.0f, 3.0f);
    const uint32_t vecId = rig.AddNode(vecParam);
    EXPECT_FALSE(rig.Connect(vecId, idA, ControlRigPin::Weight));
}

TEST(ControlRigTests, EvaluatesTypedMathAimTwoBoneIKConstraintParentBlendAndSpring)
{
    ControlRig rig;

    // 0: Root, 1: ArmRoot, 2: Elbow, 3: Hand, 4: Head, 5: Prop, 6: SpringBone
    AnimationPose pose;
    pose.Resize(7u);
    pose.Positions[0] = Vector3(0.0f, 0.0f, 0.0f);
    pose.Positions[1] = Vector3(0.0f, 1.0f, 0.0f);
    pose.Positions[2] = Vector3(1.0f, 0.0f, 0.0f);
    pose.Positions[3] = Vector3(1.0f, 0.0f, 0.0f);
    pose.Positions[4] = Vector3(0.0f, 1.5f, 0.0f);
    pose.Positions[5] = Vector3(0.0f, 0.0f, 0.0f);
    pose.Positions[6] = Vector3(0.0f, 0.0f, 0.0f);
    const std::vector<int32_t> parents = {-1, 0, 1, 2, 0, 0, 0};

    ControlRigNode baseTarget{};
    baseTarget.Type = ControlRigNodeType::Parameter;
    baseTarget.DefaultValue = Vector3(0.5f, 1.0f, 0.0f);
    const uint32_t baseTargetId = rig.AddNode(baseTarget);

    ControlRigNode offsetTarget{};
    offsetTarget.Type = ControlRigNodeType::Parameter;
    offsetTarget.DefaultValue = Vector3(0.5f, 1.0f, 0.0f);
    const uint32_t offsetTargetId = rig.AddNode(offsetTarget);

    ControlRigNode sumTarget{};
    sumTarget.Type = ControlRigNodeType::MathOp;
    sumTarget.MathOp = ControlRigMathOp::Add;
    sumTarget.DefaultValue = Vector3(0.0f, 0.0f, 0.0f);
    const uint32_t sumTargetId = rig.AddNode(sumTarget);

    ControlRigNode ikNode{};
    ikNode.Type = ControlRigNodeType::TwoBoneIK;
    ikNode.RootBone = 1u;
    ikNode.MidBone = 2u;
    ikNode.TipBone = 3u;
    const uint32_t ikId = rig.AddNode(ikNode);

    ControlRigNode aimNode{};
    aimNode.Type = ControlRigNodeType::Aim;
    aimNode.BoneIndex = 4u;
    aimNode.AimAxis = Vector3(0.0f, 0.0f, 1.0f);
    const uint32_t aimId = rig.AddNode(aimNode);

    ControlRigNode blendWeight{};
    blendWeight.Type = ControlRigNodeType::Parameter;
    blendWeight.DefaultValue = 0.5f;
    const uint32_t blendWeightId = rig.AddNode(blendWeight);

    ControlRigNode parentBlend{};
    parentBlend.Type = ControlRigNodeType::ParentSpaceBlend;
    parentBlend.BoneIndex = 5u;
    parentBlend.ParentBoneA = 1u;
    parentBlend.ParentBoneB = 4u;
    const uint32_t parentBlendId = rig.AddNode(parentBlend);

    ControlRigNode springNode{};
    springNode.Type = ControlRigNodeType::Spring;
    springNode.BoneIndex = 6u;
    springNode.Stiffness = 80.0f;
    springNode.Damping = 10.0f;
    const uint32_t springId = rig.AddNode(springNode);

    ASSERT_TRUE(rig.Connect(baseTargetId, sumTargetId, ControlRigPin::InputA));
    ASSERT_TRUE(rig.Connect(offsetTargetId, sumTargetId, ControlRigPin::InputB));
    ASSERT_TRUE(rig.Connect(sumTargetId, ikId, ControlRigPin::Target));
    ASSERT_TRUE(rig.Connect(sumTargetId, aimId, ControlRigPin::Target));
    ASSERT_TRUE(rig.Connect(blendWeightId, parentBlendId, ControlRigPin::Weight));
    ASSERT_TRUE(rig.Connect(sumTargetId, springId, ControlRigPin::Target));

    ASSERT_TRUE(rig.Compile());
    ASSERT_TRUE(rig.Evaluate(pose, parents, 1.0f / 60.0f));

    const WorldSpacePose world = PoseUtilities::ComputeWorldSpace(pose, parents);
    // Sum target is (1, 2, 0), reachable from arm root (0, 1, 0) with chain length 2.
    EXPECT_NEAR((world.Positions[3] - Vector3(1.0f, 2.0f, 0.0f)).Length(), 0.0f, 0.05f);
    // Prop blended halfway between arm root (0, 1, 0) and head (0, 1.5, 0) -> (0, 1.25, 0).
    EXPECT_NEAR(world.Positions[5].y, 1.25f, 0.02f);

    // Move target and verify spring lags behind before settling.
    rig.SetParameter(offsetTargetId, Vector3(2.5f, 1.0f, 0.0f));
    ASSERT_TRUE(rig.Evaluate(pose, parents, 1.0f / 60.0f));
    EXPECT_LT(pose.Positions[6].x, 2.9f);
    for (int i = 0; i < 60; ++i)
        ASSERT_TRUE(rig.Evaluate(pose, parents, 1.0f / 60.0f));
    EXPECT_NEAR(pose.Positions[6].x, 3.0f, 0.05f);
}
