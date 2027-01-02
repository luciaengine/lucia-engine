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

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <filesystem>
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

    std::vector<Mathematics::Vector3> positions;
    std::vector<int32> parents;
    ComputeCanonicalSkeletonJoints(pose, KimodoSkeletonKind::Soma, false, positions, parents);
    EXPECT_EQ(positions.size(), 77u);
    EXPECT_EQ(parents.size(), 77u);
    ComputeCanonicalSkeletonJoints(pose, KimodoSkeletonKind::Soma, true, positions, parents);
    EXPECT_EQ(positions.size(), 30u);
    ComputeCanonicalSkeletonJoints(pose, KimodoSkeletonKind::G1, true, positions, parents);
    EXPECT_EQ(positions.size(), 34u);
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

TEST(KimodoMotionTests, SeedAndMultiSampleBatchAreDeterministicAndDistinct)
{
    KimodoMotionRequest req;
    req.Prompt = "walk forward smoothly";
    req.DurationSeconds = 2.0f;
    req.Fps = 20.0f;
    req.Seed = 42u;
    req.NumSamples = 4u;
    req.DiffusionSteps = 60u;
    req.UseCfg = true;
    req.CfgTextWeight = 3.0f;
    req.CfgConstraintWeight = 1.5f;
    req.RootMargin = 0.10f;

    std::vector<KimodoMotionClip> batchA;
    std::vector<KimodoMotionClip> batchB;
    GenerateKimodoMotionBatch(req, batchA);
    GenerateKimodoMotionBatch(req, batchB);

    ASSERT_EQ(batchA.size(), 4u);
    ASSERT_EQ(batchB.size(), 4u);

    // Same seed + sample index must be bit-for-bit identical.
    for (size_t s = 0u; s < batchA.size(); ++s)
    {
        EXPECT_EQ(batchA[s].SampleIndex, s);
        EXPECT_EQ(batchA[s].NumSamples, 4u);
        ASSERT_EQ(batchA[s].Frames.size(), batchB[s].Frames.size());
        const size_t mid = batchA[s].Frames.size() / 2u;
        EXPECT_FLOAT_EQ(batchA[s].Trajectory[mid].RootX, batchB[s].Trajectory[mid].RootX);
        EXPECT_FLOAT_EQ(batchA[s].Trajectory[mid].RootZ, batchB[s].Trajectory[mid].RootZ);
        EXPECT_FLOAT_EQ(batchA[s].Trajectory[mid].StridePhase, batchB[s].Trajectory[mid].StridePhase);
    }

    // Different samples must produce distinct motion variations.
    const size_t mid = batchA[0].Frames.size() / 2u;
    const float sampleDelta =
        std::fabs(batchA[0].Trajectory[mid].StridePhase - batchA[1].Trajectory[mid].StridePhase) +
        std::fabs(batchA[0].Trajectory[mid].RootX - batchA[1].Trajectory[mid].RootX);
    EXPECT_GT(sampleDelta, 1e-3f);

    // Different seeds must also produce distinct variations.
    KimodoMotionRequest otherSeedReq = req;
    otherSeedReq.Seed = 1337u;
    otherSeedReq.SampleIndex = 0u;
    const KimodoMotionClip otherSeedClip = GenerateKimodoMotion(otherSeedReq);
    ASSERT_EQ(otherSeedClip.Frames.size(), batchA[0].Frames.size());
    const float seedDelta =
        std::fabs(batchA[0].Trajectory[mid].StridePhase - otherSeedClip.Trajectory[mid].StridePhase) +
        std::fabs(batchA[0].Trajectory[mid].RootX - otherSeedClip.Trajectory[mid].RootX);
    EXPECT_GT(seedDelta, 1e-3f);
}

TEST(KimodoMotionTests, CuratedExamplesPopulateValidConstraintsAndClips)
{
    const auto& examples = GetKimodoExamples();
    ASSERT_EQ(examples.size(), 7u);

    for (uint32 i = 0u; i < static_cast<uint32>(examples.size()); ++i)
    {
        Components::KimodoMotion comp{};
        ASSERT_TRUE(ApplyKimodoExampleToComponent(i, comp)) << "Failed example index " << i;
        EXPECT_EQ(comp.ActiveExampleIndex, i);
        EXPECT_FALSE(comp.GetPromptView().empty());
        EXPECT_GT(comp.DurationSeconds, 0.5f);
        EXPECT_GT(comp.ConstraintCount, 0u);

        const KimodoMotionRequest req = BuildKimodoRequestFromComponent(comp);
        const KimodoMotionClip clip = GenerateKimodoMotion(req);
        EXPECT_FALSE(clip.Frames.empty()) << "Empty clip for example " << examples[i].Name;
        EXPECT_EQ(clip.Frames.size(), clip.Trajectory.size());
    }
    Components::KimodoMotion outOfRange{};
    EXPECT_FALSE(ApplyKimodoExampleToComponent(99u, outOfRange));
}

TEST(KimodoMotionTests, MultiConstraintWorkflowAndJsonRoundTrip)
{
    Components::KimodoMotion comp{};
    comp.DurationSeconds = 5.0f;
    comp.GizmoSpace = KimodoGizmoSpace::World;
    comp.DensePath = true;
    comp.ShowOnlyCurrentConstraint = true;

    // 1. 2D Root Waypoint
    comp.DraftConstraint = {};
    comp.DraftConstraint.Kind = KimodoConstraintKind::RootWaypoint2D;
    comp.DraftConstraint.TimeSeconds = 1.0f;
    comp.DraftConstraint.PosX = 0.8f;
    comp.DraftConstraint.PosZ = 1.5f;
    comp.DraftConstraint.HeadingDeg = 25.0f;
    comp.DraftConstraint.HasHeading = 1u;
    CommitDraftConstraint(comp);

    // 2. End-Effector (LeftFoot)
    comp.DraftConstraint = {};
    comp.DraftConstraint.Kind = KimodoConstraintKind::EndEffector;
    comp.DraftConstraint.Effector = KimodoEffectorSlot::LeftFoot;
    comp.DraftConstraint.TimeSeconds = 2.5f;
    comp.DraftConstraint.PosX = -0.15f;
    comp.DraftConstraint.PosY = 0.08f;
    comp.DraftConstraint.PosZ = 2.0f;
    comp.DraftConstraint.Weight = 0.9f;
    CommitDraftConstraint(comp);

    // 3. Full-Body Keyframe
    comp.DraftConstraint = {};
    comp.DraftConstraint.Kind = KimodoConstraintKind::FullBodyKeyframe;
    comp.DraftConstraint.PosePreset = static_cast<uint8>(KimodoMotionIntent::Crouch);
    comp.DraftConstraint.TimeSeconds = 4.0f;
    comp.DraftConstraint.PosX = 1.2f;
    comp.DraftConstraint.PosZ = 3.2f;
    comp.DraftConstraint.HeadingDeg = -40.0f;
    comp.DraftConstraint.HasHeading = 1u;
    comp.DraftConstraint.Weight = 0.85f;
    CommitDraftConstraint(comp);

    ASSERT_EQ(comp.ConstraintCount, 3u);

    // Snap near 2.4s should jump to the 2.5s LeftFoot constraint.
    comp.PlaybackTime = 2.4f;
    ASSERT_TRUE(SnapComponentToNearestConstraint(comp));
    EXPECT_NEAR(comp.PlaybackTime, 2.5f, 1e-4f);
    EXPECT_EQ(comp.DraftConstraint.Kind, KimodoConstraintKind::EndEffector);
    EXPECT_EQ(comp.DraftConstraint.Effector, KimodoEffectorSlot::LeftFoot);

    // JSON round-trip of all constraints + constraint options.
    const std::string json = SerializeKimodoConstraintsJson(comp);
    Components::KimodoMotion restored{};
    std::string err;
    ASSERT_TRUE(ParseKimodoConstraintsJson(json, restored, &err)) << err;
    EXPECT_EQ(restored.GizmoSpace, KimodoGizmoSpace::World);
    EXPECT_TRUE(restored.DensePath);
    EXPECT_TRUE(restored.ShowOnlyCurrentConstraint);
    ASSERT_EQ(restored.ConstraintCount, 3u);
    EXPECT_EQ(restored.Constraints[0].Kind, KimodoConstraintKind::RootWaypoint2D);
    EXPECT_NEAR(restored.Constraints[0].HeadingDeg, 25.0f, 1e-3f);
    EXPECT_EQ(restored.Constraints[1].Kind, KimodoConstraintKind::EndEffector);
    EXPECT_EQ(restored.Constraints[1].Effector, KimodoEffectorSlot::LeftFoot);
    EXPECT_EQ(restored.Constraints[2].Kind, KimodoConstraintKind::FullBodyKeyframe);
    EXPECT_EQ(restored.Constraints[2].PosePreset, static_cast<uint8>(KimodoMotionIntent::Crouch));

    // Reset removes the constraint at the snapped time; Clear removes all remaining.
    restored.PlaybackTime = 2.5f;
    ASSERT_TRUE(ResetConstraintAtCurrentTime(restored));
    EXPECT_EQ(restored.ConstraintCount, 2u);

    // Verify file save/load round-trip for constraints JSON and BVH/JSON motion clips.
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "lucia_kimodo_motion_tests";
    const std::filesystem::path cPath = ResolveKimodoExportPath(tempDir, "test_constraints", "kimodo_constraints", ".json");
    ASSERT_TRUE(SaveKimodoConstraintsFile(restored, cPath, &err)) << err;
    Components::KimodoMotion fromDisk{};
    ASSERT_TRUE(LoadKimodoConstraintsFile(cPath, fromDisk, &err)) << err;
    EXPECT_EQ(fromDisk.ConstraintCount, 2u);

    const KimodoMotionClip clip = GenerateKimodoMotion(BuildKimodoRequestFromComponent(fromDisk));
    const std::filesystem::path mJsonPath = ResolveKimodoExportPath(tempDir, "test_motion", "kimodo_motion", ".json");
    const std::filesystem::path mBvhPath = ResolveKimodoExportPath(tempDir, "test_motion", "kimodo_motion", ".bvh");
    ASSERT_TRUE(SaveKimodoMotionFile(clip, mJsonPath, KimodoMotionExportFormat::Json, false, &err)) << err;
    ASSERT_TRUE(SaveKimodoMotionFile(clip, mBvhPath, KimodoMotionExportFormat::Bvh, true, &err)) << err;
    KimodoMotionClip loadedJson{};
    KimodoMotionClip loadedBvh{};
    ASSERT_TRUE(LoadKimodoMotionFile(mJsonPath, loadedJson, &err)) << err;
    ASSERT_TRUE(LoadKimodoMotionFile(mBvhPath, loadedBvh, &err)) << err;
    EXPECT_EQ(loadedJson.Frames.size(), clip.Frames.size());
    EXPECT_EQ(loadedBvh.Frames.size(), clip.Frames.size());
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);

    restored.ClearAllConstraints();
    EXPECT_EQ(restored.ConstraintCount, 0u);
    EXPECT_FALSE(restored.DensePath);
}

TEST(KimodoMotionTests, RealRobotRotationsClampsG1JointLimitsAndExportsStandardTPoseBvh)
{
    KimodoMotionRequest req;
    req.Dataset = KimodoDataset::UnitreeG1;
    req.SkeletonKind = KimodoSkeletonKind::G1;
    req.Prompt = "run forward";
    req.DurationSeconds = 1.0f;
    req.Fps = 15.0f;
    req.RealRobotRotations = true;

    const KimodoMotionClip clip = GenerateKimodoMotion(req);
    ASSERT_FALSE(clip.Frames.empty());
    EXPECT_TRUE(clip.RealRobotRotations);

    // Every G1 knee should have pitch >= 0 and near-zero yaw/roll after actuator clamping.
    for (const Animation::CanonicalHumanoidPose& pose : clip.Frames)
    {
        const glm::vec3 leftKneeEuler = glm::eulerAngles(pose.GetRotation(Animation::HumanBone::LeftLowerLeg).GetGLM());
        EXPECT_GE(leftKneeEuler.x, -0.02f);
        EXPECT_LE(leftKneeEuler.x, 2.30f);
    }

    std::string bvhTPose;
    ASSERT_TRUE(ExportKimodoMotionToBvh(clip, /*standardTPose=*/true, bvhTPose));
    EXPECT_NE(bvhTPose.find("ROOT pelvis"), std::string::npos);

    KimodoMotionClip parsedBvh;
    std::string err;
    ASSERT_TRUE(ParseKimodoMotionFromBvh(bvhTPose, parsedBvh, &err)) << err;
    EXPECT_EQ(parsedBvh.SkeletonKind, KimodoSkeletonKind::G1);
    EXPECT_EQ(parsedBvh.Frames.size(), clip.Frames.size());
}

TEST(KimodoMotionTests, WalkAndIdleKeepHandsBelowShouldersAndLegsSmooth)
{
    for (const char* prompt : {"walk forward", "idle breathing"})
    {
        KimodoMotionRequest req;
        req.Dataset = KimodoDataset::BonesSeed;
        req.SkeletonKind = KimodoSkeletonKind::Soma;
        req.Prompt = prompt;
        req.DurationSeconds = 2.0f;
        req.Fps = 30.0f;
        req.FootLockEnabled = true;

        const KimodoMotionClip clip = GenerateKimodoMotion(req);
        ASSERT_GE(clip.Frames.size(), 10u);

        for (size_t i = 0u; i < clip.Frames.size(); ++i)
        {
            const Animation::CanonicalHumanoidPose& pose = clip.Frames[i];
            const Mathematics::Vector3 lShoulder = ComputeCanonicalBoneWorldPosition(
                pose, KimodoSkeletonKind::Soma, Animation::HumanBone::LeftUpperArm);
            const Mathematics::Vector3 rShoulder = ComputeCanonicalBoneWorldPosition(
                pose, KimodoSkeletonKind::Soma, Animation::HumanBone::RightUpperArm);
            const Mathematics::Vector3 lHand = ComputeCanonicalBoneWorldPosition(
                pose, KimodoSkeletonKind::Soma, Animation::HumanBone::LeftHand);
            const Mathematics::Vector3 rHand = ComputeCanonicalBoneWorldPosition(
                pose, KimodoSkeletonKind::Soma, Animation::HumanBone::RightHand);
            EXPECT_LT(lHand.y, lShoulder.y) << prompt << " frame " << i;
            EXPECT_LT(rHand.y, rShoulder.y) << prompt << " frame " << i;

            if (i > 0u)
            {
                const Animation::CanonicalHumanoidPose& prev = clip.Frames[i - 1u];
                for (Animation::HumanBone legBone : {Animation::HumanBone::LeftUpperLeg,
                                                     Animation::HumanBone::RightUpperLeg,
                                                     Animation::HumanBone::LeftLowerLeg,
                                                     Animation::HumanBone::RightLowerLeg})
                {
                    const float dotVal = std::clamp(std::fabs(glm::dot(
                        prev.GetRotation(legBone).GetGLM(), pose.GetRotation(legBone).GetGLM())), 0.0f, 1.0f);
                    const float degStep = 2.0f * std::acos(dotVal) * (180.0f / 3.14159265f);
                    EXPECT_LE(degStep, 25.0f) << prompt << " frame " << i;
                }
            }
        }
    }
}

TEST(KimodoMotionTests, ExportsValidBvhAndRoundTripsJson)
{
    KimodoMotionRequest req;
    req.Dataset = KimodoDataset::UnitreeG1;
    req.SkeletonKind = KimodoSkeletonKind::G1;
    req.ModelVersion = KimodoModelVersion::RemotePyTorchServer;
    req.Prompt = "wave hello";
    req.DurationSeconds = 1.0f;
    req.Fps = 10.0f;
    req.Seed = 77u;
    req.NumSamples = 3u;
    req.SampleIndex = 2u;
    req.DiffusionSteps = 40u;
    req.UseCfg = true;
    req.CfgTextWeight = 3.5f;
    req.CfgConstraintWeight = 4.0f;
    req.NumTransitionFrames = 8u;
    req.RootMargin = 0.08f;
    req.RealRobotRotations = true;
    req.Waypoints = {{0.0f, 0.0f, 0.0f, 0.0f, true}, {1.0f, 0.25f, 0.5f, 0.4f, true}};
    req.EndEffectorConstraints.push_back({0.5f, Animation::HumanBone::RightHand, {0.3f, 1.3f, 0.2f}, 0.9f});

    const std::string reqJson = SerializeKimodoRequestJson(req);
    KimodoMotionRequest parsedReq;
    std::string err;
    ASSERT_TRUE(ParseKimodoRequestJson(reqJson, parsedReq, &err)) << err;
    EXPECT_EQ(parsedReq.Dataset, KimodoDataset::UnitreeG1);
    EXPECT_EQ(parsedReq.SkeletonKind, KimodoSkeletonKind::G1);
    EXPECT_EQ(parsedReq.ModelVersion, KimodoModelVersion::RemotePyTorchServer);
    EXPECT_EQ(parsedReq.Prompt, "wave hello");
    EXPECT_EQ(parsedReq.Seed, 77u);
    EXPECT_EQ(parsedReq.NumSamples, 3u);
    EXPECT_EQ(parsedReq.SampleIndex, 2u);
    EXPECT_EQ(parsedReq.DiffusionSteps, 40u);
    EXPECT_NEAR(parsedReq.CfgTextWeight, 3.5f, 1e-3f);
    EXPECT_NEAR(parsedReq.CfgConstraintWeight, 4.0f, 1e-3f);
    EXPECT_EQ(parsedReq.NumTransitionFrames, 8u);
    EXPECT_NEAR(parsedReq.RootMargin, 0.08f, 1e-3f);
    EXPECT_TRUE(parsedReq.RealRobotRotations);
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
    EXPECT_EQ(parsedClip.Seed, 77u);
    EXPECT_EQ(parsedClip.SampleIndex, 2u);
    EXPECT_EQ(parsedClip.NumSamples, 3u);
    EXPECT_TRUE(parsedClip.RealRobotRotations);
    EXPECT_EQ(parsedClip.Frames.size(), clip.Frames.size());
    EXPECT_EQ(parsedClip.Trajectory.size(), clip.Trajectory.size());
}

TEST(KimodoMotionTests, SystemDrivesSkeletonStoreAndSceneSchemaRoundTripsAllProperties)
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
    comp.Dataset = KimodoDataset::BonesSeed;
    comp.ModelVersion = KimodoModelVersion::RemotePyTorchServer;
    comp.ActiveExampleIndex = 3u;
    comp.SetPrompt("run forward");
    comp.SetEndpoint("http://127.0.0.1:7860/generate");
    comp.SetMotionIoName("patrol_clip");
    comp.SetConstraintsIoName("patrol_constraints");
    comp.DurationSeconds = 2.0f;
    comp.ModelFps = 24.0f;
    comp.Seed = 123u;
    comp.NumSamples = 5u;
    comp.ActiveSampleIndex = 3u;
    comp.DiffusionSteps = 75u;
    comp.UseCfg = true;
    comp.CfgTextWeight = 4.5f;
    comp.CfgConstraintWeight = 3.25f;
    comp.NumTransitionFrames = 12u;
    comp.UseSomaLayerSkin = true;
    comp.RootMargin = 0.12f;
    comp.RealRobotRotations = true;
    comp.GizmoSpace = KimodoGizmoSpace::World;
    comp.DensePath = true;
    comp.ShowOnlyCurrentConstraint = true;
    comp.ShowSkeleton = false;
    comp.ShowFootContacts = false;
    comp.ShowSkinnedMesh = true;
    comp.SkinnedMeshOpacity = 0.65f;
    comp.StandardTPoseBvh = true;
    comp.ExportFormat = KimodoMotionExportFormat::Json;
    comp.Playing = true;
    comp.UpsertConstraint({KimodoConstraintKind::RootWaypoint2D, KimodoEffectorSlot::RightHand, 1u, 0u, 1.0f, 1.5f, 0.0f, 2.5f, 30.0f, 1.0f});
    comp.UpsertConstraint({KimodoConstraintKind::EndEffector, KimodoEffectorSlot::LeftHand, 0u, 0u, 1.5f, -0.3f, 1.4f, 0.5f, 0.0f, 0.8f});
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
    EXPECT_GT(updated->TotalFrameCount, 0u);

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
    EXPECT_EQ(copiedComp->GetEndpointView(), "http://127.0.0.1:7860/generate");
    EXPECT_EQ(copiedComp->GetMotionIoNameView(), "patrol_clip");
    EXPECT_EQ(copiedComp->GetConstraintsIoNameView(), "patrol_constraints");
    EXPECT_EQ(copiedComp->ModelVersion, KimodoModelVersion::RemotePyTorchServer);
    EXPECT_EQ(copiedComp->ActiveExampleIndex, 3u);
    EXPECT_NEAR(copiedComp->DurationSeconds, 2.0f, 1e-3f);
    EXPECT_NEAR(copiedComp->ModelFps, 24.0f, 1e-3f);
    EXPECT_EQ(copiedComp->Seed, 123u);
    EXPECT_EQ(copiedComp->NumSamples, 5u);
    EXPECT_EQ(copiedComp->ActiveSampleIndex, 3u);
    EXPECT_EQ(copiedComp->DiffusionSteps, 75u);
    EXPECT_TRUE(copiedComp->UseCfg);
    EXPECT_NEAR(copiedComp->CfgTextWeight, 4.5f, 1e-3f);
    EXPECT_NEAR(copiedComp->CfgConstraintWeight, 3.25f, 1e-3f);
    EXPECT_EQ(copiedComp->NumTransitionFrames, 12u);
    EXPECT_TRUE(copiedComp->UseSomaLayerSkin);
    EXPECT_NEAR(copiedComp->RootMargin, 0.12f, 1e-3f);
    EXPECT_TRUE(copiedComp->RealRobotRotations);
    EXPECT_EQ(copiedComp->GizmoSpace, KimodoGizmoSpace::World);
    EXPECT_TRUE(copiedComp->DensePath);
    EXPECT_TRUE(copiedComp->ShowOnlyCurrentConstraint);
    EXPECT_FALSE(copiedComp->ShowSkeleton);
    EXPECT_FALSE(copiedComp->ShowFootContacts);
    EXPECT_TRUE(copiedComp->ShowSkinnedMesh);
    EXPECT_NEAR(copiedComp->SkinnedMeshOpacity, 0.65f, 1e-3f);
    EXPECT_TRUE(copiedComp->StandardTPoseBvh);
    EXPECT_EQ(copiedComp->ExportFormat, KimodoMotionExportFormat::Json);
    ASSERT_EQ(copiedComp->ConstraintCount, 2u);
    EXPECT_EQ(copiedComp->Constraints[0].Kind, KimodoConstraintKind::RootWaypoint2D);
    EXPECT_NEAR(copiedComp->Constraints[0].PosZ, 2.5f, 1e-3f);
    EXPECT_EQ(copiedComp->Constraints[1].Kind, KimodoConstraintKind::EndEffector);
    EXPECT_EQ(copiedComp->Constraints[1].Effector, KimodoEffectorSlot::LeftHand);

    KimodoMotionSystem::ReleaseEntity(world.GetWorldId(), entity);
    store.ReleaseRuntime(runtimeId);
}
