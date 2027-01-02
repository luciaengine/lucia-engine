#include <gtest/gtest.h>

#include "KimodoBridge.h"
#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"
#include "KimodoMotionSceneSchema.h"
#include "KimodoMotionSystem.h"
#include "KimodoSkeletonMap.h"

#include "Components/Animation/SkeletonRef.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Scene/SceneSchemaRegistry.h"

#include <cmath>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::KimodoMotion;

TEST(KimodoMotionTests, MapsSoma77Core30AndG134JointsBidirectionally)
{
    const auto somaTable = GetSomaJointTable();
    ASSERT_EQ(somaTable.size(), 77u);
    size_t coreCount = 0u;
    for (const auto& j : somaTable)
    {
        if (j.IsCore30) ++coreCount;
        EXPECT_LT(j.ParentIndex, j.Index);
    }
    EXPECT_EQ(coreCount, 30u);

    const auto g1Table = GetG1JointTable();
    ASSERT_EQ(g1Table.size(), 34u);
    for (const auto& j : g1Table)
        EXPECT_LT(j.ParentIndex, j.Index);

    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::Soma, "Hips"), Animation::HumanBone::Hips);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::Soma, "LeftToeBase"), Animation::HumanBone::LeftToes);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::Soma, "LeftHandIndex2"), Animation::HumanBone::LeftIndexIntermediate);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::Soma, "RightHandPinky3"), Animation::HumanBone::RightLittleDistal);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::Soma, "UnknownJoint"), Animation::HumanBone::None);

    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::G1, "pelvis"), Animation::HumanBone::Hips);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::G1, "left_knee_link"), Animation::HumanBone::LeftLowerLeg);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::G1, "right_wrist_yaw_link"), Animation::HumanBone::RightHand);
    EXPECT_EQ(MapKimodoJointToHumanBone(KimodoSkeletonKind::G1, "smplx_pelvis"), Animation::HumanBone::None);

    KimodoJointFrame frame;
    frame.Kind = KimodoSkeletonKind::Soma;
    frame.HasRootTranslation = true;
    frame.RootTranslation = Mathematics::Vector3(1.0f, 0.95f, 2.0f);
    frame.Joints = {
        {"Hips", Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0.0f, 1.0f, 0.0f), 0.5f), {}, false},
        {"LeftForeArm", Mathematics::Quaternion::Identity(), Mathematics::Vector3(0.2f, 0.0f, 0.1f), true},
        {"IgnoredAccessory", Mathematics::Quaternion::Identity(), {}, false},
    };

    KimodoBasisOptions flip;
    flip.FlipZAxis = true;

    Animation::CanonicalHumanoidPose pose;
    EXPECT_EQ(MapKimodoFrameToCanonicalPose(frame, flip, pose), 2u);
    EXPECT_NEAR(pose.RootTranslation.z, -2.0f, 1e-5f);
    EXPECT_NEAR(pose.GetPosition(Animation::HumanBone::LeftLowerArm).z, -0.1f, 1e-5f);
    EXPECT_NEAR(pose.GetRotation(Animation::HumanBone::Hips).GetGLM().y, -std::sin(0.25f), 1e-4f);

    KimodoJointFrame roundTripped;
    EXPECT_EQ(MapCanonicalPoseToKimodoFrame(pose, KimodoSkeletonKind::Soma, KimodoBasisOptions{}, true, roundTripped), 30u);
    EXPECT_EQ(roundTripped.Joints.size(), 30u);
    EXPECT_EQ(MapCanonicalPoseToKimodoFrame(pose, KimodoSkeletonKind::Soma, KimodoBasisOptions{}, false, roundTripped), 77u);
    EXPECT_EQ(roundTripped.Joints.size(), 77u);
    EXPECT_EQ(MapCanonicalPoseToKimodoFrame(pose, KimodoSkeletonKind::G1, KimodoBasisOptions{}, true, roundTripped), 34u);
    EXPECT_EQ(roundTripped.Joints.size(), 34u);
}

TEST(KimodoMotionTests, Stage1TrajectoryHitsWaypointsAndParsesIntents)
{
    EXPECT_EQ(ParseKimodoPromptIntent("walk briskly forward"), KimodoMotionIntent::Walk);
    EXPECT_EQ(ParseKimodoPromptIntent("sprint down the hall"), KimodoMotionIntent::Run);
    EXPECT_EQ(ParseKimodoPromptIntent("turn left quickly"), KimodoMotionIntent::Turn);
    EXPECT_EQ(ParseKimodoPromptIntent("reach for the handle"), KimodoMotionIntent::Reach);
    EXPECT_EQ(ParseKimodoPromptIntent("wave hello"), KimodoMotionIntent::Wave);
    EXPECT_EQ(ParseKimodoPromptIntent("crouch low"), KimodoMotionIntent::Crouch);
    EXPECT_EQ(ParseKimodoPromptIntent("pick up the box"), KimodoMotionIntent::PickUp);
    EXPECT_EQ(ParseKimodoPromptIntent("balance steady"), KimodoMotionIntent::Balance);

    KimodoMotionRequest req;
    req.Prompt = "walk forward";
    req.DurationSeconds = 4.0f;
    req.Fps = 20.0f;
    req.Waypoints = {
        {0.0f, 0.0f, 0.0f, 0.0f, false},
        {2.0f, 1.5f, 2.0f, 0.0f, false},
        {4.0f, -0.5f, 4.5f, 0.0f, false},
    };

    std::vector<KimodoTrajectorySample> traj;
    SolveRootTrajectory(req, KimodoMotionIntent::Walk, 1.0f, traj);
    ASSERT_GE(traj.size(), 80u);
    EXPECT_NEAR(traj.front().RootX, 0.0f, 1e-3f);
    EXPECT_NEAR(traj.front().RootZ, 0.0f, 1e-3f);
    EXPECT_NEAR(traj.back().RootX, -0.5f, 1e-3f);
    EXPECT_NEAR(traj.back().RootZ, 4.5f, 1e-3f);

    const size_t midIdx = traj.size() / 2u;
    EXPECT_NEAR(traj[midIdx].RootX, 1.5f, 0.05f);
    EXPECT_NEAR(traj[midIdx].RootZ, 2.0f, 0.05f);
}

TEST(KimodoMotionTests, Stage2EndEffectorConstraintMovesHandTowardTarget)
{
    KimodoMotionRequest req;
    req.SkeletonKind = KimodoSkeletonKind::Soma;
    req.Prompt = "balance steady";
    req.DurationSeconds = 1.0f;
    req.Fps = 20.0f;
    req.FootLockEnabled = false;

    const Mathematics::Vector3 target(0.45f, 1.48f, 0.36f);
    req.EndEffectorConstraints.push_back({0.5f, Animation::HumanBone::RightHand, target, 1.0f});

    const KimodoMotionClip clip = GenerateKimodoMotion(req);
    ASSERT_FALSE(clip.Frames.empty());

    const size_t mid = clip.Frames.size() / 2u;
    const Mathematics::Vector3 handWorld =
        ComputeCanonicalBoneWorldPosition(clip.Frames[mid], KimodoSkeletonKind::Soma, Animation::HumanBone::RightHand);
    const float err = (handWorld - target).Length();
    EXPECT_LT(err, 0.08f);
}

TEST(KimodoMotionTests, ExportsValidBvhAndRoundTripsJson)
{
    KimodoMotionRequest req;
    req.SkeletonKind = KimodoSkeletonKind::G1;
    req.Prompt = "wave hello";
    req.DurationSeconds = 1.0f;
    req.Fps = 10.0f;
    req.Waypoints = {{0.0f, 0.0f, 0.0f, 0.0f, true}, {1.0f, 0.25f, 0.5f, 0.4f, true}};
    req.EndEffectorConstraints.push_back({0.5f, Animation::HumanBone::RightHand, {0.3f, 1.3f, 0.2f}, 0.9f});

    const std::string reqJson = SerializeKimodoRequestJson(req);
    KimodoMotionRequest parsedReq;
    std::string err;
    ASSERT_TRUE(ParseKimodoRequestJson(reqJson, parsedReq, &err)) << err;
    EXPECT_EQ(parsedReq.SkeletonKind, KimodoSkeletonKind::G1);
    EXPECT_EQ(parsedReq.Prompt, "wave hello");
    ASSERT_EQ(parsedReq.Waypoints.size(), 2u);
    EXPECT_NEAR(parsedReq.Waypoints[1].Z, 0.5f, 1e-3f);
    ASSERT_EQ(parsedReq.EndEffectorConstraints.size(), 1u);

    const KimodoMotionClip clip = GenerateKimodoMotion(req);
    std::string bvh;
    ASSERT_TRUE(ExportKimodoMotionToBvh(clip, bvh));
    EXPECT_NE(bvh.find("HIERARCHY"), std::string::npos);
    EXPECT_NE(bvh.find("ROOT pelvis"), std::string::npos);
    EXPECT_NE(bvh.find("MOTION"), std::string::npos);
    EXPECT_NE(bvh.find("Frames: " + std::to_string(clip.Frames.size())), std::string::npos);

    const std::string respJson = SerializeKimodoResponseJson(clip);
    KimodoMotionClip parsedClip;
    ASSERT_TRUE(ParseKimodoResponseJson(respJson, parsedClip, &err)) << err;
    EXPECT_EQ(parsedClip.SkeletonKind, KimodoSkeletonKind::G1);
    EXPECT_EQ(parsedClip.Frames.size(), clip.Frames.size());
    EXPECT_EQ(parsedClip.Trajectory.size(), clip.Trajectory.size());
}

TEST(KimodoMotionTests, SystemDrivesSkeletonStoreAndSceneSchemaRoundTrips)
{
    RegisterKimodoMotionSceneSchemas();
    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("KimodoMotion"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    auto& store = Engine::Renderer::SkeletonStore::Instance();
    Animation::SkeletonData skelData;
    BuildKimodoSkeletonData(KimodoSkeletonKind::Soma, true, skelData);
    const uint32 skelId = store.CreateSkeleton(skelData.BoneCount);
    *store.Get(skelId) = std::move(skelData);
    store.SkeletonWritten(skelId);
    const uint32 runtimeId = store.CreateRuntime(skelId);

    Components::SkeletonRef skelRef{};
    skelRef.skeletonId = skelId;
    skelRef.runtimeId = runtimeId;
    skelRef.runtimeGeneration = store.GetRuntimeGeneration(runtimeId);
    world.AddComponentImmediate(entity, skelRef);

    Components::KimodoMotion comp{};
    comp.SetPrompt("run forward");
    comp.DurationSeconds = 2.0f;
    comp.Playing = true;
    world.AddComponentImmediate(entity, comp);

    KimodoMotionSystem system;
    ASSERT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.016f);

    auto* runtime = store.GetRuntime(runtimeId);
    ASSERT_NE(runtime, nullptr);
    EXPECT_TRUE(runtime->ExternalPoseActive);
    EXPECT_EQ(runtime->CompactSkinMatrices.size(), 30u * 16u);

    const auto* updated = world.GetComponent<Components::KimodoMotion>(entity);
    ASSERT_NE(updated, nullptr);
    EXPECT_EQ(static_cast<KimodoMotionIntent>(updated->ActiveIntent), KimodoMotionIntent::Run);

    const auto* schema = Scene::SceneSchemaRegistry::Find("KimodoMotion");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    const Scene::SceneWriteContext wCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, wCtx, lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle copy = world.CreateEntity();
    Scene::SceneReadContext rCtx{};
    for (const std::string& line : lines)
    {
        const size_t eq = line.find('=');
        ASSERT_NE(eq, std::string::npos);
        const std::string key = line.substr(std::string("KimodoMotion.").size(), eq - std::string("KimodoMotion.").size() - 1u);
        const std::string val = line.substr(eq + 2u);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, copy, rCtx, key, val, &err)) << key << "=" << val << " err=" << err;
    }
    const auto* copiedComp = world.GetComponent<Components::KimodoMotion>(copy);
    ASSERT_NE(copiedComp, nullptr);
    EXPECT_EQ(copiedComp->GetPromptView(), "run forward");
    EXPECT_NEAR(copiedComp->DurationSeconds, 2.0f, 1e-3f);

    KimodoMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
    store.ReleaseRuntime(runtimeId);
}
