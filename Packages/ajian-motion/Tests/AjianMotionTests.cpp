#include <gtest/gtest.h>

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionBridge.h"
#include "AjianMotionComponent.h"
#include "AjianMotionSceneSchema.h"
#include "AjianMotionSystem.h"
#include "AjianPoseReconstructor.h"
#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Scene/SceneSchemaRegistry.h"

#include <cmath>
#include <limits>
#include <type_traits>

using namespace GameEngine;
using namespace GameEngine::AjianMotion;

TEST(AjianMotionTests, SamplesInterpolatesAndLoopsCanonicalFrames)
{
    AjianMotionClip clip;
    clip.Name = "Stride";
    clip.Looping = true;

    AjianMotionFrame endFrame;
    endFrame.TimeSeconds = 1.0f;
    endFrame.Pose.Reset();
    endFrame.Pose.SetRootTranslation(Mathematics::Vector3(2.0f, 1.0f, 0.0f));
    endFrame.Pose.SetRotation(
        Animation::HumanBone::Hips,
        Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 1.5707963f));
    clip.Frames.push_back(endFrame);

    AjianMotionFrame startFrame;
    startFrame.TimeSeconds = 0.0f;
    startFrame.Pose.Reset();
    startFrame.Pose.SetRootTranslation(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    startFrame.Pose.SetRotation(Animation::HumanBone::Hips, Mathematics::Quaternion::Identity());
    clip.Frames.push_back(startFrame);

    AjianClipMotionSource source(std::move(clip));
    EXPECT_NEAR(source.GetDurationSeconds(), 1.0f, 1e-5f);

    Animation::CanonicalHumanoidPose mid;
    ASSERT_TRUE(source.Sample(0.5f, mid));
    EXPECT_NEAR(mid.RootTranslation.x, 1.0f, 1e-4f);

    Animation::CanonicalHumanoidPose wrapped;
    ASSERT_TRUE(source.Sample(1.25f, wrapped));
    EXPECT_NEAR(wrapped.RootTranslation.x, 0.5f, 1e-4f);

    Animation::CanonicalHumanoidPose safe;
    ASSERT_TRUE(source.Sample(std::numeric_limits<float>::quiet_NaN(), safe));
    EXPECT_NEAR(safe.RootTranslation.x, 0.0f, 1e-4f);
}

TEST(AjianMotionTests, GaitControllerEvaluatesAllModesAndBuildsClips)
{
    AjianGaitController ctrl;
    AjianGaitParams params;
    params.StrideLength = 0.85f;
    params.CadenceHz = 1.8f;
    params.GestureWeight = 0.4f;

    const AjianGaitMode modes[] = {
        AjianGaitMode::Idle, AjianGaitMode::Walk, AjianGaitMode::Run,
        AjianGaitMode::Sprint, AjianGaitMode::Wave, AjianGaitMode::Reach, AjianGaitMode::Turn,
    };

    for (AjianGaitMode mode : modes)
    {
        ctrl.Reset();
        ctrl.Advance(0.25f, mode, params);
        Animation::CanonicalHumanoidPose pose;
        ctrl.EvaluateCurrent(mode, params, pose);
        EXPECT_TRUE(pose.HasRootTranslation);
        EXPECT_TRUE(std::isfinite(pose.RootTranslation.y));
        EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::LeftUpperLeg)], 1u);
        EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightUpperArm)], 1u);
    }

    const AjianMotionClip walkClip = BuildClipFromGait(AjianGaitMode::Walk, params, 1.0f, 20.0f, "WalkTest");
    ASSERT_GE(walkClip.Frames.size(), 20u);
    EXPECT_NEAR(walkClip.GetDurationSeconds(), 1.0f, 1e-4f);
}

TEST(AjianMotionTests, SparsePoseReconstructorSolvesLimbRotations)
{
    AjianSparseTargets targets;
    targets.RootPosition = Mathematics::Vector3(0.0f, 0.96f, 0.0f);
    targets.HasHeadTarget = true;
    targets.HeadTarget = Mathematics::Vector3(0.08f, 1.60f, 0.12f);
    targets.HasLeftHandTarget = true;
    targets.LeftHandTarget = Mathematics::Vector3(-0.36f, 1.25f, 0.30f);
    targets.HasRightHandTarget = true;
    targets.RightHandTarget = Mathematics::Vector3(0.32f, 1.38f, 0.28f);
    targets.HasLeftFootTarget = true;
    targets.LeftFootTarget = Mathematics::Vector3(-0.10f, 0.12f, 0.18f);
    targets.HasRightFootTarget = true;
    targets.RightFootTarget = Mathematics::Vector3(0.10f, 0.06f, -0.14f);

    Animation::CanonicalHumanoidPose pose;
    ReconstructPoseFromSparseTargets(targets, pose);
    EXPECT_TRUE(pose.HasRootTranslation);
    EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::LeftUpperArm)], 1u);
    EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::LeftLowerArm)], 1u);
    EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightUpperLeg)], 1u);
    EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightLowerLeg)], 1u);
}

TEST(AjianMotionTests, BvhAndJson51RoundTripPreservesMotion)
{
    EXPECT_EQ(GetAjianJointTable51().size(), 51u);

    AjianGaitParams params;
    const AjianMotionClip clip = BuildClipFromGait(AjianGaitMode::Run, params, 0.5f, 10.0f, "RunRoundTrip");
    ASSERT_GE(clip.Frames.size(), 5u);

    const std::string bvh = ExportClipToBvh(clip, 10.0f);
    EXPECT_NE(bvh.find("HIERARCHY"), std::string::npos);
    EXPECT_NE(bvh.find("MOTION"), std::string::npos);

    AjianMotionClip bvhImported;
    std::string err;
    ASSERT_TRUE(ImportClipFromBvh(bvh, bvhImported, &err)) << err;
    ASSERT_EQ(bvhImported.Frames.size(), clip.Frames.size());
    EXPECT_NEAR(bvhImported.Frames[2].Pose.RootTranslation.y, clip.Frames[2].Pose.RootTranslation.y, 1e-3f);

    const std::string json51 = ExportClipToJson51(clip, 10.0f);
    AjianMotionClip jsonImported;
    ASSERT_TRUE(ImportClipFromJson51(json51, jsonImported, &err)) << err;
    ASSERT_EQ(jsonImported.Frames.size(), clip.Frames.size());
    const glm::quat expectedQ = clip.Frames[2].Pose.GetRotation(Animation::HumanBone::RightUpperLeg).GetGLM();
    const glm::quat gotQ = jsonImported.Frames[2].Pose.GetRotation(Animation::HumanBone::RightUpperLeg).GetGLM();
    const float dot = std::abs(glm::dot(expectedQ, gotQ));
    EXPECT_GT(dot, 0.9999f);
}

TEST(AjianMotionTests, ComponentSchemaAndSystemDriveSkeletonStore)
{
    static_assert(std::is_trivially_copyable_v<Components::AjianMotion>);
    RegisterAjianMotionSceneSchemas();
    EXPECT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("AjianMotion"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    const uint32 skelId = skStore.CreateSkeleton(2u);
    auto* skel = skStore.Get(skelId);
    ASSERT_NE(skel, nullptr);
    skel->BoneNames = {"Hips", "RightUpperLeg"};
    skel->Parent = {-1, 0};
    skel->RestTranslation = {0.0f, 0.96f, 0.0f, 0.10f, 0.0f, 0.0f};
    skel->RestRotation = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    skel->RestScale = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    skel->InverseBind.assign(2u * 16u, 0.0f);
    skel->InverseBind[0] = skel->InverseBind[5] = skel->InverseBind[10] = skel->InverseBind[15] = 1.0f;
    skel->InverseBind[16] = skel->InverseBind[21] = skel->InverseBind[26] = skel->InverseBind[31] = 1.0f;
    skel->BuildBoneNameLookup();
    skel->ComputeTopologicalSort();
    skStore.SkeletonWritten(skelId);

    const uint32 rtId = skStore.CreateRuntime(skelId);
    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::AjianMotion comp{};
    comp.Mode = Components::AjianGaitModeId::Run;
    world.AddComponentImmediate(entity, comp);

    AjianMotionSystem system;
    EXPECT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    EXPECT_TRUE(rt->ExternalPoseActive);
    EXPECT_EQ(rt->CompactSkinMatrices.size(), 2u * 16u);

    AjianMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}

TEST(AjianMotionTests, AutoImportedHumanoidStaysUprightWithLegsDown)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    constexpr uint32 kBoneCount = 22u;
    const uint32 skelId = skStore.CreateSkeleton(kBoneCount);
    auto* skel = skStore.Get(skelId);
    ASSERT_NE(skel, nullptr);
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
    float worldRest[kBoneCount][3]{};
    for (uint32 i = 0; i < kBoneCount; ++i)
    {
        skel->BoneNames.emplace_back(defs[i].Name);
        skel->Parent.push_back(defs[i].Parent);
        skel->RestTranslation.push_back(defs[i].Tx);
        skel->RestTranslation.push_back(defs[i].Ty);
        skel->RestTranslation.push_back(defs[i].Tz);
        skel->RestRotation[i * 4u + 3u] = 1.0f;
        const float px = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][0] : 0.0f;
        const float py = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][1] : 0.0f;
        const float pz = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][2] : 0.0f;
        worldRest[i][0] = px + defs[i].Tx;
        worldRest[i][1] = py + defs[i].Ty;
        worldRest[i][2] = pz + defs[i].Tz;
        skel->InverseBind[i * 16u + 0u] = skel->InverseBind[i * 16u + 5u] =
            skel->InverseBind[i * 16u + 10u] = skel->InverseBind[i * 16u + 15u] = 1.0f;
        skel->InverseBind[i * 16u + 12u] = -worldRest[i][0];
        skel->InverseBind[i * 16u + 13u] = -worldRest[i][1];
        skel->InverseBind[i * 16u + 14u] = -worldRest[i][2];
    }
    skel->BuildBoneNameLookup();
    skel->ComputeTopologicalSort();
    skStore.SkeletonWritten(skelId);

    const uint32 rtId = skStore.CreateRuntime(skelId);
    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::AjianMotion comp{};
    comp.Mode = Components::AjianGaitModeId::Idle;
    world.AddComponentImmediate(entity, comp);

    AjianMotionSystem system;
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    ASSERT_EQ(rt->CompactSkinMatrices.size(), kBoneCount * 16u);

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

    AjianMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}
