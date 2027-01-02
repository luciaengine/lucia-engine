#include <gtest/gtest.h>

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionBridge.h"
#include "AjianMotionComponent.h"
#include "AjianMotionPreview.h"
#include "AjianMotionSceneSchema.h"
#include "AjianMotionSystem.h"
#include "AjianPoseReconstructor.h"
#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/StringUtils.h"

#include <cmath>
#include <filesystem>
#include <limits>
#include <set>
#include <string>
#include <type_traits>
#include <vector>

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
        {"LeftShoulder",   3,  0.05f,  0.10f, 0.00f},
        {"LeftUpperArm",   6,  0.13f,  0.00f, 0.00f},
        {"LeftLowerArm",   7,  0.28f,  0.00f, 0.00f},
        {"LeftHand",       8,  0.27f,  0.00f, 0.00f},
        {"RightShoulder",  3, -0.05f,  0.10f, 0.00f},
        {"RightUpperArm", 10, -0.13f,  0.00f, 0.00f},
        {"RightLowerArm", 11, -0.28f,  0.00f, 0.00f},
        {"RightHand",     12, -0.27f,  0.00f, 0.00f},
        {"LeftUpperLeg",   0,  0.10f,  0.00f, 0.00f},
        {"LeftLowerLeg",  14,  0.00f, -0.45f, 0.00f},
        {"LeftFoot",      15,  0.00f, -0.45f, 0.00f},
        {"LeftToes",      16,  0.00f, -0.04f, 0.11f},
        {"RightUpperLeg",  0, -0.10f,  0.00f, 0.00f},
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
    EXPECT_GT(elbowFromUpperArm.x, 0.15f);
    EXPECT_LT(elbowFromUpperArm.y, worldRest[7][1] - 0.15f);
    EXPECT_LT(std::abs(elbowFromUpperArm.z), 0.12f);

    AjianMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}

TEST(AjianMotionTests, SkillLibraryCoversAllCategoriesAndEvaluatesDeterministically)
{
    const auto lib = GetAjianSkillLibrary();
    ASSERT_GE(lib.size(), 30u);

    std::set<std::string> ids;
    std::set<int> categories;
    for (std::size_t i = 0; i < lib.size(); ++i)
    {
        const AjianSkillPreset& p = lib[i];
        EXPECT_EQ(p.Index, static_cast<std::int32_t>(i));
        EXPECT_TRUE(ids.insert(p.Id).second) << "Duplicate skill ID: " << p.Id;
        EXPECT_GT(std::string_view(p.Title).size(), 0u);
        EXPECT_GT(std::string_view(p.Caption).size(), 0u);
        EXPECT_GT(std::string_view(p.Note).size(), 0u);
        EXPECT_GT(p.DurationSeconds, 0.5f);
        categories.insert(static_cast<int>(p.Category));

        Animation::CanonicalHumanoidPose poseA;
        Animation::CanonicalHumanoidPose poseB;
        EvaluateSkillPreset(p, p.DefaultParams, p.DurationSeconds * 0.4f, poseA);
        EvaluateSkillPreset(p, p.DefaultParams, p.DurationSeconds * 0.4f, poseB);
        EXPECT_TRUE(poseA.HasRootTranslation);
        EXPECT_TRUE(std::isfinite(poseA.RootTranslation.y));
        EXPECT_NEAR(poseA.RootTranslation.y, poseB.RootTranslation.y, 1e-6f);
    }

    EXPECT_EQ(categories.size(), 7u);
    ASSERT_NE(FindAjianSkillById("kitchen/WristLedChop"), nullptr);
    ASSERT_NE(FindAjianSkillById("flight/RailDash"), nullptr);

    const AjianSkillPreset* chop = FindAjianSkillById("kitchen/WristLedChop");
    const AjianMotionClip chopClip = BuildClipFromSkill(*chop, chop->DefaultParams, 15.0f);
    EXPECT_GE(chopClip.Frames.size(), 30u);
    EXPECT_NEAR(chopClip.GetDurationSeconds(), chop->DurationSeconds, 1e-3f);
}

TEST(AjianMotionTests, TravelSteeringAndEditableGesturesProduceDistinctPoses)
{
    AjianGaitController ctrl;
    AjianGaitParams straight;
    straight.TravelDirection = AjianTravelDirection::Straight;
    AjianGaitParams left = straight;
    left.TravelDirection = AjianTravelDirection::TurnLeft;
    AjianGaitParams right = straight;
    right.TravelDirection = AjianTravelDirection::TurnRight;

    Animation::CanonicalHumanoidPose pStraight, pLeft, pRight;
    ctrl.Evaluate(AjianGaitMode::Walk, straight, 0.8f, 0.5f, pStraight);
    ctrl.Evaluate(AjianGaitMode::Walk, left, 0.8f, 0.5f, pLeft);
    ctrl.Evaluate(AjianGaitMode::Walk, right, 0.8f, 0.5f, pRight);

    EXPECT_GT(pLeft.RootTranslation.x, pStraight.RootTranslation.x);
    EXPECT_LT(pRight.RootTranslation.x, pStraight.RootTranslation.x);

    const AjianGestureKind gestures[] = {
        AjianGestureKind::Wave, AjianGestureKind::Point, AjianGestureKind::Beckon,
        AjianGestureKind::Salute, AjianGestureKind::ChopCut, AjianGestureKind::Cheer,
        AjianGestureKind::Think,
    };
    Animation::CanonicalHumanoidPose basePose;
    ctrl.Evaluate(AjianGaitMode::Idle, straight, 0.0f, 0.0f, basePose);
    const glm::quat baseRightArm = basePose.GetRotation(Animation::HumanBone::RightUpperArm).GetGLM();

    for (AjianGestureKind g : gestures)
    {
        AjianGaitParams gp = straight;
        gp.Gesture = g;
        gp.GestureWeight = 1.0f;
        gp.GestureSpeed = 1.4f;
        Animation::CanonicalHumanoidPose posed;
        ctrl.Evaluate(AjianGaitMode::Idle, gp, 0.0f, 0.35f, posed);
        const glm::quat armQ = posed.GetRotation(Animation::HumanBone::RightUpperArm).GetGLM();
        EXPECT_LT(std::abs(glm::dot(baseRightArm, armQ)), 0.995f)
            << "Gesture did not articulate RightUpperArm: " << AjianGestureKindToString(g);
    }
}

TEST(AjianMotionTests, SparsePoseDensities7_13_21AndSystemSparseModeWork)
{
    AjianSparseTargets targets;
    targets.HasHeadTarget = true;
    targets.HeadTarget = Mathematics::Vector3(0.06f, 1.58f, 0.14f);
    targets.HasLeftHandTarget = true;
    targets.LeftHandTarget = Mathematics::Vector3(-0.32f, 1.32f, 0.38f);
    targets.HasRightHandTarget = true;
    targets.RightHandTarget = Mathematics::Vector3(0.36f, 1.44f, 0.32f);
    targets.HasLeftFootTarget = true;
    targets.LeftFootTarget = Mathematics::Vector3(-0.10f, 0.16f, 0.14f);
    targets.HasRightFootTarget = true;
    targets.RightFootTarget = Mathematics::Vector3(0.10f, 0.06f, -0.08f);

    Animation::CanonicalHumanoidPose pose7, pose13, pose21;
    targets.InputPoseCount = 7u;
    ReconstructPoseFromSparseTargets(targets, pose7);
    targets.InputPoseCount = 13u;
    ReconstructPoseFromSparseTargets(targets, pose13);
    targets.InputPoseCount = 21u;
    ReconstructPoseFromSparseTargets(targets, pose21);

    // 13-pose and 21-pose add clavicle/ankle/wrist conditioning beyond 7-pose core IK.
    EXPECT_EQ(pose7.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightHand)], 0u);
    EXPECT_EQ(pose21.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightHand)], 1u);
    EXPECT_EQ(pose13.HasRotation[static_cast<std::size_t>(Animation::HumanBone::LeftFoot)], 1u);

    // Wire SparseReconstructionMode directly through AjianMotionSystem.
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::AjianMotion comp{};
    comp.SparseReconstructionMode = true;
    comp.SparsePoseCount = Components::AjianSparseInputDensity::Poses13;
    comp.SparseRightHandTarget = Mathematics::Vector3(0.42f, 1.50f, 0.35f);
    comp.RequestSeek(1.25f);
    world.AddComponentImmediate(entity, comp);

    AjianMotionSystem system;
    system.Update(world, 0.016f);

    const auto* updated = world.GetComponent<Components::AjianMotion>(entity);
    ASSERT_NE(updated, nullptr);
    EXPECT_NEAR(updated->ElapsedSeconds, 1.266f, 0.02f);

    AjianMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
}

TEST(AjianMotionTests, SceneSchemaRoundTripsFullUpstreamFeatureSetAndPromptSummary)
{
    RegisterAjianMotionSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("AjianMotion");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle src = world.CreateEntity();
    Components::AjianMotion orig{};
    orig.Looping = false;
    orig.UseSkillPreset = true;
    orig.SkillPresetIndex = 21;
    orig.TravelDirection = Components::AjianTravelDirection::TurnLeft;
    orig.GesturePreset = Components::AjianGesturePreset::ChopCut;
    orig.GestureWeight = 0.75f;
    orig.SparseReconstructionMode = true;
    orig.SparsePoseCount = Components::AjianSparseInputDensity::Poses13;
    orig.SparseRightHandTarget = Mathematics::Vector3(0.41f, 1.33f, 0.29f);
    orig.ShowSkeleton = true;
    orig.ShowActor = false;
    orig.ShowSceneryPath = true;
    orig.ShowPropTrail = true;
    orig.FocusMode = true;
    orig.CameraPreset = Components::AjianCameraPreset::Side90;
    orig.SetClipPath("Exports/AjianMotion/test_clip.json");
    world.AddComponentImmediate(src, orig);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, src, writeCtx, lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle dst = world.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find('=');
        const std::size_t dot = line.find('.');
        ASSERT_NE(eq, std::string::npos);
        ASSERT_NE(dot, std::string::npos);
        const std::string prop = TrimWhitespace(line.substr(dot + 1u, eq - dot - 1u));
        const std::string val = TrimWhitespace(line.substr(eq + 1u));
        std::string err;
        ASSERT_TRUE(schema->ApplyProperty(world, dst, readCtx, prop, val, &err)) << prop << ": " << err;
    }

    const auto* loaded = world.GetComponent<Components::AjianMotion>(dst);
    ASSERT_NE(loaded, nullptr);
    EXPECT_FALSE(loaded->Looping);
    EXPECT_TRUE(loaded->UseSkillPreset);
    EXPECT_EQ(loaded->SkillPresetIndex, 21);
    EXPECT_EQ(loaded->TravelDirection, Components::AjianTravelDirection::TurnLeft);
    EXPECT_EQ(loaded->GesturePreset, Components::AjianGesturePreset::ChopCut);
    EXPECT_TRUE(loaded->SparseReconstructionMode);
    EXPECT_EQ(loaded->SparsePoseCount, Components::AjianSparseInputDensity::Poses13);
    EXPECT_NEAR(loaded->SparseRightHandTarget.x, 0.41f, 1e-4f);
    EXPECT_FALSE(loaded->ShowActor);
    EXPECT_TRUE(loaded->ShowPropTrail);
    EXPECT_EQ(loaded->CameraPreset, Components::AjianCameraPreset::Side90);
    EXPECT_EQ(loaded->GetClipPathView(), "Exports/AjianMotion/test_clip.json");

    const std::string prompt = BuildAjianPromptSummary(*loaded);
    EXPECT_NE(prompt.find("Ajian Motion"), std::string::npos);
    EXPECT_NE(prompt.find("13 input poses"), std::string::npos);
    EXPECT_NE(prompt.find("Turn Left"), std::string::npos);
}

TEST(AjianMotionTests, FileImportExportAndUpstreamFlatPosesJsonWork)
{
    AjianGaitParams params;
    const AjianMotionClip clip = BuildClipFromGait(AjianGaitMode::Walk, params, 0.4f, 10.0f, "FileRoundTrip");
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "lucia_ajian_motion_test";
    const std::filesystem::path jsonPath = tmpDir / "roundtrip.json";
    const std::filesystem::path bvhPath = tmpDir / "roundtrip.bvh";

    std::string err;
    ASSERT_TRUE(SaveAjianClipToFile(clip, jsonPath, true, 10.0f, &err)) << err;
    ASSERT_TRUE(SaveAjianClipToFile(clip, bvhPath, false, 10.0f, &err)) << err;

    AjianMotionClip loadedJson;
    ASSERT_TRUE(LoadAjianClipFromFile(jsonPath, loadedJson, &err)) << err;
    EXPECT_EQ(loadedJson.Frames.size(), clip.Frames.size());

    AjianMotionClip loadedBvh;
    ASSERT_TRUE(LoadAjianClipFromFile(bvhPath, loadedBvh, &err)) << err;
    EXPECT_EQ(loadedBvh.Frames.size(), clip.Frames.size());

    // Upstream MIT 207-float flat pose track format compatibility.
    std::string upstreamRow = "[0.0, 0.96, 0.0";
    for (int j = 0; j < 51; ++j)
        upstreamRow += ", 0.0, 0.0, 0.0, 1.0";
    upstreamRow += "]";
    const std::string upstreamJson =
        "{\"preset\":\"move/firstwalk\",\"duration\":1.0,\"poses\":[" + upstreamRow + "," + upstreamRow + "]}";
    AjianMotionClip upstreamClip;
    ASSERT_TRUE(ImportClipFromJson51(upstreamJson, upstreamClip, &err)) << err;
    EXPECT_EQ(upstreamClip.Name, "move/firstwalk");
    EXPECT_EQ(upstreamClip.Frames.size(), 2u);
    EXPECT_NEAR(upstreamClip.GetDurationSeconds(), 1.0f, 1e-4f);

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

TEST(AjianMotionTests, CatalogCsvParserAndCamelCaseCentimeterBvhImport)
{
    const std::string sampleCsv =
        "\xEF\xBB\xBFID,EN,\xE7\xAE\x80,\xE6\x97\xA5,featured,frames,seconds,sameBodyAs,json,bvh,shaJ,shaB\r\n"
        "shop/WrapGift,\"Fold tissue, close box and tie ribbon\",,,38,532,8.85,,JSON/shop/WrapGift.json,BVH/shop/WrapGift.bvh,a,b\r\n";
    const auto parsed = ParseAjianCatalogCsv(sampleCsv);
    ASSERT_EQ(parsed.size(), 1u);
    EXPECT_EQ(parsed[0].Id, "shop/WrapGift");
    EXPECT_EQ(parsed[0].Category, "shop");
    EXPECT_EQ(parsed[0].Title, "Wrap Gift");
    EXPECT_EQ(parsed[0].Description, "Fold tissue, close box and tie ribbon");
    EXPECT_EQ(parsed[0].FeaturedRank, 38);
    EXPECT_EQ(parsed[0].Frames, 532);
    EXPECT_NEAR(parsed[0].DurationSeconds, 8.85f, 1e-3f);
    EXPECT_EQ(BuildAjianUpstreamRawUrl("../evil"), "");
    EXPECT_EQ(BuildAjianUpstreamRawUrl(parsed[0].BvhRelPath),
              "https://raw.githubusercontent.com/lucia-engine/ajian-motion/main/Motions/BVH/shop/WrapGift.bvh");

    const std::filesystem::path indexPath =
        std::filesystem::path(__FILE__).parent_path().parent_path() / "Assets" / "Motions" / "index.csv";
    const auto fullCatalog = LoadAjianCatalogFromFile(indexPath);
    EXPECT_EQ(fullCatalog.size(), 500u);

    // Upstream camelCase centimeter left-handed BVH snippet.
    const std::string upstreamBvh =
        "HIERARCHY\n"
        "ROOT hips\n{\n"
        "  OFFSET 0.0 96.0 0.0\n"
        "  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n"
        "  JOINT leftUpperArm\n  {\n"
        "    OFFSET -13.0 0.0 0.0\n"
        "    CHANNELS 3 Zrotation Xrotation Yrotation\n"
        "    JOINT leftLowerArm\n    {\n"
        "      OFFSET -10.8 -20.7 0.0\n"
        "      CHANNELS 3 Zrotation Xrotation Yrotation\n"
        "      End Site\n      {\n        OFFSET -10.0 -15.0 0.0\n      }\n"
        "    }\n"
        "  }\n"
        "}\n"
        "MOTION\nFrames: 1\nFrame Time: 0.033333\n"
        "10.0 96.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0\n";
    AjianMotionClip clip;
    std::string err;
    ASSERT_TRUE(ImportClipFromBvh(upstreamBvh, clip, &err)) << err;
    ASSERT_EQ(clip.Frames.size(), 1u);
    EXPECT_NEAR(clip.Frames[0].Pose.RootTranslation.x, -0.10f, 1e-3f);
    EXPECT_NEAR(clip.Frames[0].Pose.RootTranslation.y, 0.96f, 1e-3f);
    const Mathematics::Vector3 dropped =
        clip.Frames[0].Pose.GetRotation(Animation::HumanBone::LeftUpperArm).Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    EXPECT_LT(dropped.y, -0.5f);
}

TEST(AjianMotionTests, PreviewBuilderProducesAnimatedGlbAndSkeletonThumbnail)
{
    AjianGaitParams params;
    params.StrideLength = 0.78f;
    params.CadenceHz = 1.6f;
    const AjianMotionClip clip = BuildClipFromGait(AjianGaitMode::Walk, params, 1.0f, 24.0f, "WalkPreview");
    ASSERT_GE(clip.Frames.size(), 20u);

    const std::vector<std::uint8_t> glb = Preview::BuildAjianAnimatedHumanoidGlb(clip, "WalkPreview");
    ASSERT_GT(glb.size(), 28u);
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    std::uint32_t totalLen = 0;
    std::uint32_t jsonLen = 0;
    std::uint32_t jsonType = 0;
    std::memcpy(&magic, glb.data() + 0, 4);
    std::memcpy(&version, glb.data() + 4, 4);
    std::memcpy(&totalLen, glb.data() + 8, 4);
    std::memcpy(&jsonLen, glb.data() + 12, 4);
    std::memcpy(&jsonType, glb.data() + 16, 4);
    EXPECT_EQ(magic, 0x46546C67u);
    EXPECT_EQ(version, 2u);
    EXPECT_EQ(totalLen, glb.size());
    EXPECT_EQ(jsonType, 0x4E4F534Au);

    const std::string jsonText(reinterpret_cast<const char*>(glb.data() + 20), jsonLen);
    const nlohmann::json doc = nlohmann::json::parse(jsonText);
    ASSERT_TRUE(doc.contains("animations"));
    ASSERT_EQ(doc["animations"].size(), 1u);
    EXPECT_EQ(doc["animations"][0]["name"], "WalkPreview");
    EXPECT_GE(doc["animations"][0]["channels"].size(), 22u);
    EXPECT_EQ(doc["skins"][0]["joints"].size(), 22u);

    std::vector<std::uint8_t> rgba;
    ASSERT_TRUE(Preview::RenderAjianMotionThumbnail(clip, 128u, rgba));
    ASSERT_EQ(rgba.size(), 128u * 128u * 4u);
    std::size_t brightSkeletonPixels = 0u;
    for (std::size_t i = 0; i < rgba.size(); i += 4u)
    {
        if (rgba[i + 0] > 70u && rgba[i + 1] > 170u && rgba[i + 2] > 180u)
            ++brightSkeletonPixels;
    }
    EXPECT_GT(brightSkeletonPixels, 80u);
}
