#include <gtest/gtest.h>

#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "NekoAnimator.h"
#include "NekoAnimatorComponent.h"
#include "NekoAnimatorSceneSchema.h"
#include "NekoAnimatorSystem.h"
#include "NekoLimbIK.h"
#include "NekoTimeline.h"
#include "Scene/SceneSchemaRegistry.h"

#include <array>
#include <cmath>
#include <type_traits>

using namespace GameEngine;
using namespace GameEngine::NekoAnimator;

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

    // Move animated foot horizontally as if root slid forward.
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
