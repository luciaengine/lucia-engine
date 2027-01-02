#include <gtest/gtest.h>

#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"
#include "NekoAnimatorRuntimeBridge.h"
#include "NekoAnimatorSceneSchema.h"
#include "NekoAnimatorSystem.h"
#include "NekoLimbIK.h"
#include "NekoTimeline.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/StringUtils.h"

#include <array>
#include <cmath>
#include <string>
#include <type_traits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::NekoAnimator;

namespace
{

uint32 BuildTest22BoneSkeleton(Engine::Renderer::SkeletonStore& skStore, float worldRestOut[22][3])
{
    constexpr uint32 kBoneCount = 22u;
    const uint32 skelId = skStore.CreateSkeleton(kBoneCount);
    auto* skel = skStore.Get(skelId);
    struct BoneDef { const char* Name; int32 Parent; float Tx, Ty, Tz; };
    const BoneDef defs[kBoneCount] = {
        {"Hips",          -1,  0.00f,  0.96f, 0.00f},
        {"Spine",          0,  0.00f,  0.10f, 0.00f},
        {"Chest",          1,  0.00f,  0.18f, 0.00f},
        {"UpperChest",     2,  0.00f,  0.12f, 0.00f},
        {"Neck",           3,  0.00f,  0.15f, 0.00f},
        {"Head",           4,  0.00f,  0.10f, 0.00f},
        {"LeftShoulder",   3, -0.05f,  0.10f, 0.00f},
        {"LeftUpperArm",   6, -0.13f,  0.00f, 0.00f},
        {"LeftLowerArm",   7, -0.28f,  0.00f, 0.00f},
        {"LeftHand",       8, -0.27f,  0.00f, 0.00f},
        {"RightShoulder",  3,  0.05f,  0.10f, 0.00f},
        {"RightUpperArm", 10,  0.13f,  0.00f, 0.00f},
        {"RightLowerArm", 11,  0.28f,  0.00f, 0.00f},
        {"RightHand",     12,  0.27f,  0.00f, 0.00f},
        {"LeftUpperLeg",   0, -0.10f,  0.00f, 0.00f},
        {"LeftLowerLeg",  14,  0.00f, -0.45f, 0.00f},
        {"LeftFoot",      15,  0.00f, -0.45f, 0.00f},
        {"LeftToes",      16,  0.00f, -0.04f, 0.11f},
        {"RightUpperLeg",  0,  0.10f,  0.00f, 0.00f},
        {"RightLowerLeg", 18,  0.00f, -0.45f, 0.00f},
        {"RightFoot",     19,  0.00f, -0.45f, 0.00f},
        {"RightToes",     20,  0.00f, -0.04f, 0.11f},
    };
    skel->BoneNames.clear();
    skel->Parent.clear();
    skel->RestTranslation.clear();
    skel->BoneNames.reserve(kBoneCount);
    skel->Parent.reserve(kBoneCount);
    skel->RestTranslation.reserve(kBoneCount * 3u);
    skel->RestRotation.assign(kBoneCount * 4u, 0.0f);
    skel->RestScale.assign(kBoneCount * 3u, 1.0f);
    skel->InverseBind.assign(kBoneCount * 16u, 0.0f);
    for (uint32 i = 0; i < kBoneCount; ++i)
    {
        skel->BoneNames.emplace_back(defs[i].Name);
        skel->Parent.push_back(defs[i].Parent);
        skel->RestTranslation.push_back(defs[i].Tx);
        skel->RestTranslation.push_back(defs[i].Ty);
        skel->RestTranslation.push_back(defs[i].Tz);
        skel->RestRotation[i * 4u + 3u] = 1.0f;
        const float px = (defs[i].Parent >= 0) ? worldRestOut[defs[i].Parent][0] : 0.0f;
        const float py = (defs[i].Parent >= 0) ? worldRestOut[defs[i].Parent][1] : 0.0f;
        const float pz = (defs[i].Parent >= 0) ? worldRestOut[defs[i].Parent][2] : 0.0f;
        worldRestOut[i][0] = px + defs[i].Tx;
        worldRestOut[i][1] = py + defs[i].Ty;
        worldRestOut[i][2] = pz + defs[i].Tz;
        skel->InverseBind[i * 16u + 0u] = skel->InverseBind[i * 16u + 5u] =
            skel->InverseBind[i * 16u + 10u] = skel->InverseBind[i * 16u + 15u] = 1.0f;
        skel->InverseBind[i * 16u + 12u] = -worldRestOut[i][0];
        skel->InverseBind[i * 16u + 13u] = -worldRestOut[i][1];
        skel->InverseBind[i * 16u + 14u] = -worldRestOut[i][2];
    }
    skel->BuildBoneNameLookup();
    skel->ComputeTopologicalSort();
    skStore.SkeletonWritten(skelId);
    return skelId;
}

} // namespace

TEST(NekoAnimatorTests, TransitionsAndAppliesProceduralLayers)
{
    NekoAnimatorEvaluator evaluator;

    NekoAnimatorState idle;
    idle.Name = "Idle";
    idle.BasePose.Reset();
    idle.BasePose.SetRootTranslation(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    idle.BasePose.SetRotation(Animation::HumanBone::Hips, Mathematics::Quaternion::Identity());
    evaluator.RegisterState(idle);

    NekoAnimatorState action;
    action.Name = "Action";
    action.BasePose.Reset();
    action.BasePose.SetRootTranslation(Mathematics::Vector3(2.0f, 1.0f, 0.0f));
    action.BasePose.SetRotation(
        Animation::HumanBone::Hips,
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 1.0f));
    evaluator.RegisterState(action);

    EXPECT_FALSE(evaluator.TransitionTo("Missing", 0.25f));
    ASSERT_TRUE(evaluator.TransitionTo("Action", 0.4f));
    EXPECT_TRUE(evaluator.IsTransitioning());

    evaluator.Advance(0.2f);
    NekoProceduralParameters procedural;
    procedural.HeadYawRadians = 3.0f; // clamped to 70 deg (~1.22173)
    evaluator.SetProceduralParameters(procedural);

    Animation::CanonicalHumanoidPose pose;
    ASSERT_TRUE(evaluator.Evaluate(pose));
    EXPECT_NEAR(pose.RootTranslation.x, 1.0f, 1e-4f);
    EXPECT_EQ(pose.HasRotation[static_cast<size_t>(Animation::HumanBone::Head)], 1u);

    const float expectedHalfAngle = 1.22173048f * 0.5f;
    const glm::quat& headQ = pose.GetRotation(Animation::HumanBone::Head).GetGLM();
    EXPECT_NEAR(std::abs(headQ.y), std::sin(expectedHalfAngle), 1e-4f);

    evaluator.Advance(0.3f);
    EXPECT_FALSE(evaluator.IsTransitioning());
    ASSERT_TRUE(evaluator.Evaluate(pose));
    EXPECT_NEAR(pose.RootTranslation.x, 2.0f, 1e-4f);
}

TEST(NekoAnimatorTests, TwoBoneIKSolvesReachWithinSubMillimeter)
{
    NekoTwoBoneIKInput in;
    in.RootPos = Mathematics::Vector3(0.1f, 0.90f, 0.0f);
    in.MidPos = Mathematics::Vector3(0.1f, 0.45f, 0.0f);
    in.EndPos = Mathematics::Vector3(0.1f, 0.0f, 0.0f);
    in.TargetPos = Mathematics::Vector3(0.1f, 0.18f, 0.36f);
    in.PoleWorldPos = Mathematics::Vector3(0.1f, 0.45f, 0.80f);
    in.UpperLength = 0.45f;
    in.LowerLength = 0.45f;
    in.BlendWeight = 1.0f;

    const NekoTwoBoneIKResult res = SolveTwoBoneIK(in);
    EXPECT_FALSE(res.ClampedToMaxReach);
    EXPECT_LT(res.ReachErrorMeters, 1e-3f);
    EXPECT_NEAR((res.MidSolvedPos - in.RootPos).Length(), 0.45f, 1e-4f);
    EXPECT_NEAR((res.EndSolvedPos - res.MidSolvedPos).Length(), 0.45f, 1e-4f);
}

TEST(NekoAnimatorTests, LimbPinEliminatesFootSlideAcrossFrames)
{
    NekoLimbPinController pins;
    pins.SetPinRequested(NekoLimbId::LeftLeg, true);

    const Mathematics::Vector3 anchor(-0.10f, 0.06f, 0.0f);
    std::array<Mathematics::Vector3, 4> ends = {{{-0.5f, 1.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, anchor, {0.10f, 0.06f, 0.0f}}};
    pins.Update(0.1f, 20.0f, ends);
    EXPECT_TRUE(pins.GetState(NekoLimbId::LeftLeg).AnchorInitialized);
    EXPECT_NEAR(pins.GetState(NekoLimbId::LeftLeg).BlendWeight, 1.0f, 1e-4f);

    ends[static_cast<std::size_t>(NekoLimbId::LeftLeg)] = Mathematics::Vector3(-0.10f, 0.06f, 0.45f);
    pins.Update(0.05f, 20.0f, ends);

    Mathematics::Vector3 target{};
    float weight = 0.0f;
    ASSERT_TRUE(pins.ResolveTarget(NekoLimbId::LeftLeg, ends[2], {0.0f, 0.0f, 0.0f}, target, weight));
    EXPECT_NEAR(target.z, anchor.z, 1e-5f);
    EXPECT_NEAR(weight, 1.0f, 1e-4f);
}

TEST(NekoAnimatorTests, TimelineSupportsEditInterpolationAndStepping)
{
    NekoTimeline tl;
    tl.SeedDefaultLoopKeyframes();
    ASSERT_EQ(tl.GetKeyframeCount(), 4u);
    EXPECT_NEAR(tl.GetDurationSeconds(), 2.4f, 1e-4f);

    Animation::CanonicalHumanoidPose p;
    p.Reset();
    p.SetRootTranslation(Mathematics::Vector3(0.0f, 0.80f, 0.0f));
    tl.AddKeyframe(1.2f, p);
    EXPECT_EQ(tl.GetKeyframeCount(), 5u);

    Animation::CanonicalHumanoidPose sampled;
    ASSERT_TRUE(tl.Evaluate(1.2f, sampled));
    EXPECT_NEAR(sampled.RootTranslation.y, 0.80f, 1e-3f);

    tl.SetCurrentTime(0.0f);
    tl.StepFrames(3); // 3 frames @ 30fps = 0.1s
    EXPECT_NEAR(tl.GetCurrentTime(), 0.1f, 1e-4f);

    EXPECT_TRUE(tl.RemoveKeyframeNearest(1.2f, 0.1f));
    EXPECT_EQ(tl.GetKeyframeCount(), 4u);
}

TEST(NekoAnimatorTests, ComponentSchemaAndSystemDriveSkeletonStore)
{
    static_assert(std::is_trivially_copyable_v<Components::NekoAnimator>);
    RegisterNekoAnimatorSceneSchemas();
    EXPECT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("NekoAnimator"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    const uint32 skelId = skStore.CreateSkeleton(4u);
    auto* skel = skStore.Get(skelId);
    ASSERT_NE(skel, nullptr);
    skel->BoneNames = {"Hips", "LeftUpperLeg", "LeftLowerLeg", "LeftFoot"};
    skel->Parent = {-1, 0, 1, 2};
    skel->RestTranslation = {
        0.0f, 0.96f, 0.0f,
        -0.10f, 0.0f, 0.0f,
        0.0f, -0.45f, 0.0f,
        0.0f, -0.45f, 0.0f};
    skel->RestRotation.assign(4u * 4u, 0.0f);
    for (size_t i = 0; i < 4u; ++i)
        skel->RestRotation[i * 4u + 3u] = 1.0f;
    skel->RestScale.assign(4u * 3u, 1.0f);
    skel->InverseBind.assign(4u * 16u, 0.0f);
    for (size_t i = 0; i < 4u; ++i)
        skel->InverseBind[i * 16u + 0u] = skel->InverseBind[i * 16u + 5u] =
            skel->InverseBind[i * 16u + 10u] = skel->InverseBind[i * 16u + 15u] = 1.0f;
    skel->BuildBoneNameLookup();
    skel->ComputeTopologicalSort();
    skStore.SkeletonWritten(skelId);

    const uint32 rtId = skStore.CreateRuntime(skelId);
    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::NekoAnimator comp{};
    comp.PinLeftFoot = true;
    world.AddComponentImmediate(entity, comp);

    NekoAnimatorSystem system;
    EXPECT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    EXPECT_TRUE(rt->ExternalPoseActive);
    EXPECT_EQ(rt->CompactSkinMatrices.size(), 4u * 16u);

    NekoAnimatorSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}

TEST(NekoAnimatorTests, AutoImportedHumanoidStaysUprightWithLegsDown)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    float worldRest[22][3]{};
    const uint32 skelId = BuildTest22BoneSkeleton(skStore, worldRest);

    const uint32 rtId = skStore.CreateRuntime(skelId);
    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::NekoAnimator comp{};
    comp.StatePreset = Components::NekoAnimatorStatePreset::Idle;
    world.AddComponentImmediate(entity, comp);

    NekoAnimatorSystem system;
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    ASSERT_EQ(rt->CompactSkinMatrices.size(), 22u * 16u);

    auto transformByBone = [&](size_t boneIdx, float x, float y, float z) {
        const float* m = rt->CompactSkinMatrices.data() + boneIdx * 16u;
        return Mathematics::Vector3(
            m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14]);
    };

    const Mathematics::Vector3 chestFromSpine = transformByBone(1u, worldRest[2][0], worldRest[2][1], worldRest[2][2]);
    EXPECT_GT(chestFromSpine.y, 1.20f);
    EXPECT_LT(std::abs(chestFromSpine.z), 0.08f);

    const Mathematics::Vector3 kneeFromHip = transformByBone(14u, worldRest[15][0], worldRest[15][1], worldRest[15][2]);
    EXPECT_LT(kneeFromHip.y, 0.60f);
    EXPECT_LT(std::abs(kneeFromHip.z), 0.12f);

    const Mathematics::Vector3 elbowFromUpperArm = transformByBone(7u, worldRest[8][0], worldRest[8][1], worldRest[8][2]);
    EXPECT_LT(elbowFromUpperArm.x, -0.20f);
    EXPECT_LT(std::abs(elbowFromUpperArm.z), 0.12f);

    NekoAnimatorSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}

TEST(NekoAnimatorTests, EasingModesAndFrameTransportWorkDeterministically)
{
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::Linear, 0.5f), 0.5f, 1e-5f);
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::EaseIn, 0.5f), 0.125f, 1e-5f);
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::EaseOut, 0.5f), 0.875f, 1e-5f);
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::EaseInOut, 0.5f), 0.5f, 1e-5f);
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::Step, 0.9f), 0.0f, 1e-5f);
    EXPECT_NEAR(EvaluateEasing(Components::NekoEasingMode::Step, 1.0f), 1.0f, 1e-5f);

    NekoTimeline tl;
    tl.SetFrameRate(30.0f);
    Animation::CanonicalHumanoidPose a;
    a.Reset();
    a.SetRootTranslation(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    Animation::CanonicalHumanoidPose b;
    b.Reset();
    b.SetRootTranslation(Mathematics::Vector3(2.0f, 1.0f, 0.0f));
    tl.AddKeyframe(0.0f, a, Components::NekoEasingMode::Step);
    tl.AddKeyframe(1.0f, b, Components::NekoEasingMode::Linear);

    Animation::CanonicalHumanoidPose mid;
    ASSERT_TRUE(tl.Evaluate(0.5f, mid));
    EXPECT_NEAR(mid.RootTranslation.x, 0.0f, 1e-4f); // Step holds A until end

    tl.SetAllKeyframesEasing(Components::NekoEasingMode::EaseIn);
    ASSERT_TRUE(tl.Evaluate(0.5f, mid));
    EXPECT_NEAR(mid.RootTranslation.x, 0.25f, 1e-3f); // 2.0 * 0.5^3

    tl.JumpFirstFrame();
    EXPECT_EQ(tl.GetCurrentFrame(), 0);
    tl.JumpNextKey();
    EXPECT_EQ(tl.GetCurrentFrame(), 30);
    tl.JumpPrevKey();
    EXPECT_EQ(tl.GetCurrentFrame(), 0);
    tl.JumpLastFrame();
    EXPECT_EQ(tl.GetCurrentFrame(), 30);

    tl.SetClipLengthFrames(60);
    EXPECT_EQ(tl.GetClipLengthFrames(), 60);
}

TEST(NekoAnimatorTests, PerBoneJointEditingLimitsAndMirroring)
{
    const Mathematics::Vector3 deg(25.0f, -40.0f, 15.0f);
    const Mathematics::Quaternion q = NekoEulerDegreesToQuat(deg);
    const Mathematics::Vector3 back = NekoQuatToEulerDegrees(q);
    EXPECT_NEAR(back.x, deg.x, 0.2f);
    EXPECT_NEAR(back.y, deg.y, 0.2f);
    EXPECT_NEAR(back.z, deg.z, 0.2f);

    NekoJointLimit kneeLimit = GetDefaultJointLimit(Animation::HumanBone::LeftLowerLeg);
    bool clamped = false;
    const Mathematics::Quaternion hyperExtended = NekoEulerDegreesToQuat(Mathematics::Vector3(-60.0f, 0.0f, 0.0f));
    const Mathematics::Quaternion safeQ = ClampRotationToJointLimit(hyperExtended, kneeLimit, &clamped);
    EXPECT_TRUE(clamped);
    EXPECT_GE(NekoQuatToEulerDegrees(safeQ).x, kneeLimit.MinDeg.x - 0.5f);

    Animation::CanonicalHumanoidPose pose;
    pose.Reset();
    pose.SetRootTranslation(Mathematics::Vector3(0.4f, 0.96f, 0.0f));
    pose.SetRotation(Animation::HumanBone::LeftUpperArm, NekoEulerDegreesToQuat(Mathematics::Vector3(10.0f, 30.0f, 50.0f)));
    MirrorHumanoidPose(pose, NekoMirrorMode::LeftToRight);
    const Mathematics::Vector3 rightArmDeg = NekoQuatToEulerDegrees(pose.GetRotation(Animation::HumanBone::RightUpperArm));
    EXPECT_NEAR(rightArmDeg.x, 10.0f, 0.5f);
    EXPECT_NEAR(rightArmDeg.y, -30.0f, 0.5f);
    EXPECT_NEAR(rightArmDeg.z, -50.0f, 0.5f);

    MirrorHumanoidPose(pose, NekoMirrorMode::FlipPose);
    EXPECT_NEAR(pose.RootTranslation.x, -0.4f, 1e-4f);
}

TEST(NekoAnimatorTests, HandShapePresetsDriveCanonicalFingers)
{
    Animation::CanonicalHumanoidPose openPose;
    openPose.Reset();
    ApplyHandShapeToPose(openPose, true, Components::NekoHandShapePreset::Open, 0.0f, 0.35f);

    Animation::CanonicalHumanoidPose fistPose;
    fistPose.Reset();
    ApplyHandShapeToPose(fistPose, true, Components::NekoHandShapePreset::Fist, 1.0f, 0.0f);

    Animation::CanonicalHumanoidPose pointPose;
    pointPose.Reset();
    ApplyHandShapeToPose(pointPose, false, Components::NekoHandShapePreset::Point, 0.75f, 0.0f);

    EXPECT_EQ(fistPose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::LeftIndexProximal)], 1u);
    EXPECT_EQ(pointPose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightIndexProximal)], 1u);
    EXPECT_EQ(pointPose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightMiddleProximal)], 1u);

    const float openIdxZ = std::abs(NekoQuatToEulerDegrees(openPose.GetRotation(Animation::HumanBone::LeftIndexProximal)).z);
    const float fistIdxZ = std::abs(NekoQuatToEulerDegrees(fistPose.GetRotation(Animation::HumanBone::LeftIndexProximal)).z);
    EXPECT_GT(fistIdxZ, openIdxZ + 30.0f);

    // Point keeps index straight while curling middle finger.
    const float pointIdxZ = std::abs(NekoQuatToEulerDegrees(pointPose.GetRotation(Animation::HumanBone::RightIndexProximal)).z);
    const float pointMidZ = std::abs(NekoQuatToEulerDegrees(pointPose.GetRotation(Animation::HumanBone::RightMiddleProximal)).z);
    EXPECT_LT(pointIdxZ, 5.0f);
    EXPECT_GT(pointMidZ, 40.0f);
}

TEST(NekoAnimatorTests, SpringsAndHelperBonesEvaluateDeterministically)
{
    NekoSpringConfig scfg;
    scfg.Enabled = true;
    scfg.Stiffness = 60.0f;
    scfg.Damping = 5.0f;
    scfg.Gravity = 2.0f;
    scfg.Drag = 0.1f;

    NekoSpringRuntime rtA;
    NekoSpringRuntime rtB;
    const Mathematics::Quaternion q0 = Mathematics::Quaternion::Identity();
    const Mathematics::Quaternion q1 = NekoEulerDegreesToQuat(Mathematics::Vector3(35.0f, 0.0f, 0.0f));
    StepNekoSpring(scfg, rtA, q0, 0.016f);
    StepNekoSpring(scfg, rtB, q0, 0.016f);
    const Mathematics::Quaternion outA = StepNekoSpring(scfg, rtA, q1, 0.016f);
    const Mathematics::Quaternion outB = StepNekoSpring(scfg, rtB, q1, 0.016f);
    EXPECT_NEAR(outA.GetGLM().w, outB.GetGLM().w, 1e-6f);
    EXPECT_NEAR(outA.GetGLM().x, outB.GetGLM().x, 1e-6f);
    // Spring lag should hold initial angle behind the sudden 35 deg jump.
    EXPECT_LT(NekoQuatToEulerDegrees(outA).x, 34.0f);

    // Swing-twist decomposition & helper bone partial twist transfer.
    NekoHelperBoneConfig hcfg;
    hcfg.Enabled = true;
    hcfg.DriverBone = Animation::HumanBone::RightHand;
    hcfg.TwistRatio = 0.5f;
    hcfg.SwingRatio = 0.0f;
    hcfg.TwistAxis = Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    const Mathematics::Quaternion handTwist = NekoEulerDegreesToQuat(Mathematics::Vector3(60.0f, 0.0f, 0.0f));
    const Mathematics::Quaternion forearmOut =
        ComputeHelperBoneDrive(hcfg, Mathematics::Quaternion::Identity(), handTwist);
    EXPECT_NEAR(NekoQuatToEulerDegrees(forearmOut).x, 30.0f, 1.0f);
}

TEST(NekoAnimatorTests, AllTenActionToolsOperateOverClipRange)
{
    auto makeTravelTimeline = []() {
        NekoTimeline tl;
        tl.SetFrameRate(30.0f);
        Animation::CanonicalHumanoidPose p0;
        p0.Reset();
        p0.SetRootTranslation(Mathematics::Vector3(0.0f, 0.96f, 0.0f));
        p0.SetRotation(Animation::HumanBone::RightUpperArm, NekoEulerDegreesToQuat({0.0f, 0.0f, -60.0f}));
        Animation::CanonicalHumanoidPose p1;
        p1.Reset();
        p1.SetRootTranslation(Mathematics::Vector3(0.0f, 0.96f, 2.0f));
        p1.SetRotation(Animation::HumanBone::RightUpperArm, NekoEulerDegreesToQuat({0.0f, 0.0f, -135.0f}));
        tl.AddKeyframe(0.0f, p0);
        tl.AddKeyframe(1.0f, p1);
        return tl;
    };

    auto makeAction = [](Components::NekoActionTool tool,
                         Components::NekoBodyPart part,
                         int startF,
                         int endF,
                         float amount,
                         int spinAxis = 1) {
        NekoActionParams p{};
        p.Tool = tool;
        p.BodyPart = part;
        p.RangeStartFrame = startF;
        p.RangeEndFrame = endF;
        p.Amount = amount;
        p.SpinAxis = spinAxis;
        return p;
    };

    // 1. Spin or flip
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::SpinOrFlip, Components::NekoBodyPart::WholeBody, 0, 30, 1.0f, 1));
        EXPECT_TRUE(res.Success);
        EXPECT_GT(tl.GetKeyframeCount(), 4u);
    }
    // 2. Speed (2x faster halves duration)
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::Speed, Components::NekoBodyPart::WholeBody, 0, 30, 2.0f));
        EXPECT_TRUE(res.Success);
        EXPECT_NEAR(tl.GetDurationSeconds(), 0.5f, 0.02f);
    }
    // 3. Pause on a hit (adds hold frames)
    {
        NekoTimeline tl = makeTravelTimeline();
        tl.SetCurrentFrame(15);
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::PauseOnHit, Components::NekoBodyPart::WholeBody, 0, 30, 6.0f));
        EXPECT_TRUE(res.Success);
        EXPECT_EQ(tl.GetClipLengthFrames(), 36);
    }
    // 4. Cut out
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::CutOut, Components::NekoBodyPart::WholeBody, 10, 20, 1.0f));
        EXPECT_TRUE(res.Success);
        EXPECT_EQ(tl.GetClipLengthFrames(), 10);
    }
    // 5. Travel (0 stays on the spot)
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::Travel, Components::NekoBodyPart::WholeBody, 0, 30, 0.0f));
        EXPECT_TRUE(res.Success);
        Animation::CanonicalHumanoidPose endPose;
        ASSERT_TRUE(tl.Evaluate(1.0f, endPose));
        EXPECT_NEAR(endPose.RootTranslation.z, 0.0f, 1e-4f);
    }
    // 6. Face another way (90 deg turn rotates +Z travel into +X)
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::FaceAnotherWay, Components::NekoBodyPart::WholeBody, 0, 30, 90.0f));
        EXPECT_TRUE(res.Success);
        Animation::CanonicalHumanoidPose endPose;
        ASSERT_TRUE(tl.Evaluate(1.0f, endPose));
        EXPECT_NEAR(std::abs(endPose.RootTranslation.x), 2.0f, 0.05f);
        EXPECT_NEAR(endPose.RootTranslation.z, 0.0f, 0.05f);
    }
    // 7. Borrow from another
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::BorrowFromAnother, Components::NekoBodyPart::RightArm, 0, 30, 1.0f));
        EXPECT_TRUE(res.Success);
    }
    // 8. Join another
    {
        NekoTimeline tl = makeTravelTimeline();
        const int beforeFrames = tl.GetClipLengthFrames();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::JoinAnother, Components::NekoBodyPart::WholeBody, 0, 30, 1.0f));
        EXPECT_TRUE(res.Success);
        EXPECT_GT(tl.GetClipLengthFrames(), beforeFrames);
    }
    // 9. Hold still
    {
        NekoTimeline tl = makeTravelTimeline();
        const NekoActionResult res = tl.ApplyActionTool(
            makeAction(Components::NekoActionTool::HoldStill, Components::NekoBodyPart::RightArm, 0, 30, 1.0f));
        EXPECT_TRUE(res.Success);
        Animation::CanonicalHumanoidPose pStart;
        Animation::CanonicalHumanoidPose pEnd;
        ASSERT_TRUE(tl.Evaluate(0.0f, pStart));
        ASSERT_TRUE(tl.Evaluate(1.0f, pEnd));
        EXPECT_NEAR(NekoQuatToEulerDegrees(pStart.GetRotation(Animation::HumanBone::RightUpperArm)).z,
                    NekoQuatToEulerDegrees(pEnd.GetRotation(Animation::HumanBone::RightUpperArm)).z, 0.5f);
    }
    // 10. Find the fastest moment
    {
        NekoTimeline tl = makeTravelTimeline();
        NekoActionParams p = makeAction(
            Components::NekoActionTool::FindFastestMoment, Components::NekoBodyPart::WholeBody, 0, 30, 1.0f);
        p.TrackBone = Animation::HumanBone::RightHand;
        const NekoActionResult res = tl.ApplyActionTool(p);
        EXPECT_TRUE(res.Success);
        EXPECT_GE(res.ResultFrame, 1);
        EXPECT_GT(res.PeakSpeedMetersPerSec, 0.1f);
        EXPECT_EQ(tl.GetCurrentFrame(), res.ResultFrame);
    }
}

TEST(NekoAnimatorTests, BvhAndJsonExportImportRoundTrip)
{
    NekoTimeline src;
    src.SeedDefaultLoopKeyframes();

    std::string jsonText;
    ASSERT_TRUE(src.ExportToJson(jsonText));
    EXPECT_FALSE(jsonText.empty());

    NekoTimeline fromJson;
    std::string err;
    ASSERT_TRUE(fromJson.ImportFromJson(jsonText, &err)) << err;
    EXPECT_EQ(fromJson.GetKeyframeCount(), src.GetKeyframeCount());
    EXPECT_NEAR(fromJson.GetDurationSeconds(), src.GetDurationSeconds(), 1e-3f);

    std::string bvhText;
    ASSERT_TRUE(src.ExportToBvh(bvhText));
    EXPECT_NE(bvhText.find("HIERARCHY"), std::string::npos);
    EXPECT_NE(bvhText.find("MOTION"), std::string::npos);

    NekoTimeline fromBvh;
    ASSERT_TRUE(fromBvh.ImportFromBvh(bvhText, &err)) << err;
    EXPECT_GT(fromBvh.GetKeyframeCount(), 10u);
    Animation::CanonicalHumanoidPose orig0;
    Animation::CanonicalHumanoidPose bvh0;
    ASSERT_TRUE(src.Evaluate(0.0f, orig0));
    ASSERT_TRUE(fromBvh.Evaluate(0.0f, bvh0));
    EXPECT_NEAR(bvh0.RootTranslation.y, orig0.RootTranslation.y, 1e-2f);
}

TEST(NekoAnimatorTests, SpatialPinLockRotationMissedCustomIkAndGizmoBridge)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    float worldRest[22][3]{};
    const uint32 skelId = BuildTest22BoneSkeleton(skStore, worldRest);
    const uint32 rtId = skStore.CreateRuntime(skelId);

    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::NekoAnimator comp{};
    comp.PinLeftHand = true;
    comp.PinLockRotLeftHand = true;
    comp.PinEaseFramesLeftHand = 0u;
    comp.LeftHandOffset = Mathematics::Vector3(0.0f, 3.5f, 0.0f); // far beyond arm reach
    world.AddComponentImmediate(entity, comp);

    NekoAnimatorSystem system;
    system.Update(world, 0.016f);

    NekoEntityReadout readout;
    ASSERT_TRUE(NekoAnimatorSystem::GetEntityReadout(world.GetWorldId(), entity, readout));
    EXPECT_TRUE(readout.LimbPinned[0]);
    EXPECT_TRUE(readout.LimbPinLockRot[0]);
    EXPECT_TRUE(readout.LimbMissed[0]);
    EXPECT_GT(readout.LimbReachErrorMeters[0], 1.0f);

    // Runtime bridge component should be stamped with valid VTable and live gizmo snapshot.
    const auto* bridge = world.GetComponent<Components::NekoAnimatorRuntimeBridge>(entity);
    ASSERT_NE(bridge, nullptr);
    EXPECT_EQ(bridge->Magic, Components::NekoAnimatorRuntimeBridge::kMagic);
    EXPECT_NE(bridge->ApiVTable, nullptr);

    NekoGizmoSnapshot snap{};
    ASSERT_TRUE(NekoAnimatorSystem::GetEntityGizmoSnapshot(world.GetWorldId(), entity, snap));
    EXPECT_EQ(snap.BoneCount, 22u);
    EXPECT_TRUE(snap.LimbMissed[0]);

    // Toggle custom bone IK chain on Head (Neck -> UpperChest -> Head).
    EXPECT_TRUE(NekoAnimatorSystem::ToggleCustomIkChain(world.GetWorldId(), entity, Animation::HumanBone::Head));
    EXPECT_FALSE(NekoAnimatorSystem::ToggleCustomIkChain(world.GetWorldId(), entity, Animation::HumanBone::Head));

    // RemovePin clears anchor and missed state immediately.
    NekoAnimatorSystem::RemoveLimbPin(world.GetWorldId(), entity, NekoLimbId::LeftArm);
    ASSERT_TRUE(NekoAnimatorSystem::GetEntityReadout(world.GetWorldId(), entity, readout));
    EXPECT_FALSE(readout.LimbPinned[0]);
    EXPECT_FALSE(readout.LimbMissed[0]);

    NekoAnimatorSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}

TEST(NekoAnimatorTests, ExpandedSceneSchemaRoundTripsAllNewFields)
{
    RegisterNekoAnimatorSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("NekoAnimator");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle srcEntity = world.CreateEntity();
    Components::NekoAnimator src{};
    src.AutoKey = false;
    src.CharacterPreset = Components::NekoCharacterPreset::Ninja;
    src.PropPreset = Components::NekoPropPreset::Sword;
    src.EasingMode = Components::NekoEasingMode::EaseOut;
    src.LeftHandShape = Components::NekoHandShapePreset::Peace;
    src.RightHandShape = Components::NekoHandShapePreset::Grip;
    src.SelectedBoneIndex = 9u;
    src.JointLimitsEnabled = false;
    src.KeepAngleWhileDragging = false;
    src.IkLeftHand = false;
    src.PinLockRotLeftHand = true;
    src.PinEaseFramesLeftHand = 18u;
    src.ClipLengthFrames = 120;
    src.SkinWeightSmoothRadiusCm = 3.25f;
    src.KeepHardPartsRigid = false;
    src.ReferencePictureOpacity = 0.75f;
    src.RangeStartFrame = 12;
    src.RangeEndFrame = 48;
    src.ActionBodyPart = Components::NekoBodyPart::RightArm;
    src.ActiveActionTool = Components::NekoActionTool::HoldStill;
    src.ActionAmount = 2.5f;
    src.LeftHandOffset = Mathematics::Vector3(0.1f, 0.2f, -0.3f);
    world.AddComponentImmediate(srcEntity, src);

    std::vector<std::string> lines;
    schema->Serialize(world, srcEntity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle dstEntity = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find('=');
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string_view prop = TrimWhitespaceView(std::string_view(line).substr(dot + 1u, eq - dot - 1u));
        const std::string_view val = TrimWhitespaceView(std::string_view(line).substr(eq + 1u));
        std::string err;
        ASSERT_TRUE(schema->ApplyProperty(world, dstEntity, readCtx, prop, val, &err)) << prop << ": " << err;
    }

    const auto* dst = world.GetComponent<Components::NekoAnimator>(dstEntity);
    ASSERT_NE(dst, nullptr);
    EXPECT_EQ(dst->AutoKey, src.AutoKey);
    EXPECT_EQ(dst->CharacterPreset, src.CharacterPreset);
    EXPECT_EQ(dst->PropPreset, src.PropPreset);
    EXPECT_EQ(dst->EasingMode, src.EasingMode);
    EXPECT_EQ(dst->LeftHandShape, src.LeftHandShape);
    EXPECT_EQ(dst->RightHandShape, src.RightHandShape);
    EXPECT_EQ(dst->SelectedBoneIndex, src.SelectedBoneIndex);
    EXPECT_EQ(dst->JointLimitsEnabled, src.JointLimitsEnabled);
    EXPECT_EQ(dst->KeepAngleWhileDragging, src.KeepAngleWhileDragging);
    EXPECT_EQ(dst->IkLeftHand, src.IkLeftHand);
    EXPECT_EQ(dst->PinLockRotLeftHand, src.PinLockRotLeftHand);
    EXPECT_EQ(dst->PinEaseFramesLeftHand, src.PinEaseFramesLeftHand);
    EXPECT_EQ(dst->ClipLengthFrames, src.ClipLengthFrames);
    EXPECT_NEAR(dst->SkinWeightSmoothRadiusCm, src.SkinWeightSmoothRadiusCm, 1e-3f);
    EXPECT_EQ(dst->KeepHardPartsRigid, src.KeepHardPartsRigid);
    EXPECT_NEAR(dst->ReferencePictureOpacity, src.ReferencePictureOpacity, 1e-3f);
    EXPECT_EQ(dst->RangeStartFrame, src.RangeStartFrame);
    EXPECT_EQ(dst->RangeEndFrame, src.RangeEndFrame);
    EXPECT_EQ(dst->ActionBodyPart, src.ActionBodyPart);
    EXPECT_EQ(dst->ActiveActionTool, src.ActiveActionTool);
    EXPECT_NEAR(dst->ActionAmount, src.ActionAmount, 1e-3f);
    EXPECT_NEAR(dst->LeftHandOffset.z, -0.3f, 1e-3f);
}
