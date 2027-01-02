#pragma once

#include "KimodoMotionComponent.h"
#include "KimodoSkeletonMap.h"

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::KimodoMotion
{

/// Motion intents parsed from a natural-language prompt without any bundled language model.
enum class KimodoMotionIntent : uint8
{
    Idle = 0,
    Walk,
    Run,
    Turn,
    Reach,
    Wave,
    Crouch,
    PickUp,
    Balance
};

const char* KimodoMotionIntentToString(KimodoMotionIntent intent);
const char* KimodoDatasetToString(KimodoDataset dataset);
const char* KimodoSkeletonProfileToString(KimodoSkeletonProfile profile);
const char* KimodoModelVersionToString(KimodoModelVersion version);
const char* KimodoConstraintKindToString(KimodoConstraintKind kind);
const char* KimodoEffectorSlotToString(KimodoEffectorSlot slot);
const char* KimodoGizmoSpaceToString(KimodoGizmoSpace space);

Animation::HumanBone EffectorSlotToHumanBone(KimodoEffectorSlot slot);
KimodoEffectorSlot HumanBoneToEffectorSlot(Animation::HumanBone bone);

/// Sparse 2D ground-plane root waypoint (meters, Y-up, +Z forward).
struct KimodoWaypoint2D
{
    float TimeSeconds = 0.0f;
    float X = 0.0f;
    float Z = 0.0f;
    float HeadingRadians = 0.0f;
    bool HasHeading = false;
};

/// Dense 2D root path sample along the ground plane.
struct KimodoPathPoint2D
{
    float X = 0.0f;
    float Z = 0.0f;
};

/// Full-body pose keyframe constraint blended into Stage 2 synthesis.
struct KimodoPoseKeyframe
{
    float TimeSeconds = 0.0f;
    Animation::CanonicalHumanoidPose Pose;
    float Weight = 1.0f;
};

/// Sparse joint position/orientation constraint honored in Stage 2 synthesis.
struct KimodoJointConstraint
{
    float TimeSeconds = 0.0f;
    Animation::HumanBone Bone = Animation::HumanBone::None;
    Mathematics::Vector3 WorldPosition{};
    bool HasPosition = false;
    Mathematics::Quaternion WorldRotation{};
    bool HasRotation = false;
    float Weight = 1.0f;
};

/// Hand or foot end-effector reach constraint solved with analytical two-bone IK.
struct KimodoEndEffectorConstraint
{
    float TimeSeconds = 0.0f;
    Animation::HumanBone EffectorBone = Animation::HumanBone::RightHand;
    Mathematics::Vector3 WorldTarget{};
    float Weight = 1.0f;
};

/// Curated motion example preset bundling prompt, timing, and multi-constraint targets.
struct KimodoExamplePreset
{
    const char* Name = "";
    const char* Description = "";
    const char* Prompt = "";
    float DurationSeconds = 4.0f;
    float TargetSpeedMps = 1.35f;
    bool DensePath = false;
    std::vector<KimodoStoredConstraint> Constraints;
};

/// Input specification for the clean-room two-stage kinematic motion synthesizer.
struct KimodoMotionRequest
{
    KimodoDataset Dataset = KimodoDataset::BonesSeed;
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    KimodoModelVersion ModelVersion = KimodoModelVersion::LocalKinematicV1;
    std::string Prompt = "walk forward";
    float DurationSeconds = 4.0f;
    float Fps = 30.0f;
    float TargetSpeedMps = 1.35f;
    bool Looping = true;
    bool FootLockEnabled = true;
    uint32 Seed = 42u;

    // Upstream generation & post-processing parameters
    uint32 NumSamples = 1u;
    uint32 SampleIndex = 0u;
    uint32 DiffusionSteps = 50u;
    bool UseCfg = true;
    float CfgTextWeight = 2.0f;
    float CfgConstraintWeight = 2.0f;
    uint32 NumTransitionFrames = 5u;
    bool UseSomaLayerSkin = false;
    float RootMargin = 0.04f;
    bool RealRobotRotations = false;
    bool DensePathMode = false;

    std::vector<KimodoWaypoint2D> Waypoints;
    std::vector<KimodoPathPoint2D> DensePath2D;
    std::vector<KimodoPoseKeyframe> PoseKeyframes;
    std::vector<KimodoJointConstraint> JointConstraints;
    std::vector<KimodoEndEffectorConstraint> EndEffectorConstraints;
};

/// Stage-1 root trajectory sample with foot-contact phase timing.
struct KimodoTrajectorySample
{
    float TimeSeconds = 0.0f;
    float RootX = 0.0f;
    float RootY = 0.0f;
    float RootZ = 0.0f;
    float HeadingRadians = 0.0f;
    float SpeedMps = 0.0f;
    float StridePhase = 0.0f;
    bool LeftFootContact = true;
    bool RightFootContact = true;
};

/// Synthesized two-stage motion clip holding root trajectory and canonical full-body frames.
struct KimodoMotionClip
{
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    float Fps = 30.0f;
    float DurationSeconds = 4.0f;
    KimodoMotionIntent Intent = KimodoMotionIntent::Walk;
    uint32 Seed = 42u;
    uint32 SampleIndex = 0u;
    uint32 NumSamples = 1u;
    bool RealRobotRotations = false;
    std::vector<KimodoTrajectorySample> Trajectory;
    std::vector<Animation::CanonicalHumanoidPose> Frames;
};

/// Returns the built-in curated example library (7 examples).
const std::vector<KimodoExamplePreset>& GetKimodoExamples();

/// Loads a curated example preset onto `comp` (prompt, duration, speed, waypoints, constraints).
bool ApplyKimodoExampleToComponent(uint32 exampleIndex, Components::KimodoMotion& comp);

/// Builds a full KimodoMotionRequest from an entity's Components::KimodoMotion state.
KimodoMotionRequest BuildKimodoRequestFromComponent(const Components::KimodoMotion& comp);

/// Moves `comp.PlaybackTime` to the nearest constraint and loads its values into `comp.DraftConstraint`.
bool SnapComponentToNearestConstraint(Components::KimodoMotion& comp);

/// Removes the constraint closest to `comp.PlaybackTime` (or the active constraint when none matches).
bool ResetConstraintAtCurrentTime(Components::KimodoMotion& comp);

/// Copies constraint `index` into `comp.DraftConstraint` and selects it as active.
bool PopulateDraftFromConstraint(Components::KimodoMotion& comp, uint32 index);

/// Commits `comp.DraftConstraint` into `comp.Constraints` (updating existing or inserting new).
uint32 CommitDraftConstraint(Components::KimodoMotion& comp);

/// Keyword-based intent parser mapping prompts onto structured motion intents and parameters.
KimodoMotionIntent ParseKimodoPromptIntent(std::string_view prompt,
                                           float* outSuggestedSpeed = nullptr,
                                           float* outSuggestedTurnSign = nullptr);

/// Stage 1: synthesizes a smooth Catmull-Rom / Hermite root trajectory with heading and foot contact timing.
void SolveRootTrajectory(const KimodoMotionRequest& request,
                         KimodoMotionIntent intent,
                         float turnSign,
                         std::vector<KimodoTrajectorySample>& outTrajectory);

/// Analytical two-bone IK solver positioning `endPos` toward `target` using `poleDir` for bend plane.
/// Computes local delta rotations for upper and lower limb segments in character space.
bool SolveTwoBoneIK(const Mathematics::Vector3& rootPos,
                    const Mathematics::Vector3& midRestOffset,
                    const Mathematics::Vector3& endRestOffset,
                    const Mathematics::Vector3& targetWorldPos,
                    const Mathematics::Vector3& poleDirWorld,
                    Mathematics::Quaternion& outUpperRot,
                    Mathematics::Quaternion& outLowerRot);

/// Computes forward-kinematic world position of a canonical bone given rest offsets for `kind`.
Mathematics::Vector3 ComputeCanonicalBoneWorldPosition(const Animation::CanonicalHumanoidPose& pose,
                                                       KimodoSkeletonKind kind,
                                                       Animation::HumanBone bone);

/// Computes forward-kinematic world positions and parent indices for all active joints of `kind`.
void ComputeCanonicalSkeletonJoints(const Animation::CanonicalHumanoidPose& pose,
                                    KimodoSkeletonKind kind,
                                    bool core30Only,
                                    std::vector<Mathematics::Vector3>& outPositions,
                                    std::vector<int32>& outParents);

/// Clamps canonical joint rotations to physically valid G1 real-robot actuator limits.
void ApplyRealRobotJointLimits(Animation::CanonicalHumanoidPose& pose);

/// Full two-stage clean-room kinematic motion generator (Stage 1 trajectory + Stage 2 body articulation).
KimodoMotionClip GenerateKimodoMotion(const KimodoMotionRequest& request);

/// Generates `clamp(request.NumSamples, 1, 8)` deterministic motion samples indexed 0..N-1.
void GenerateKimodoMotionBatch(const KimodoMotionRequest& request,
                               std::vector<KimodoMotionClip>& outSamples);

/// Samples a synthesized clip smoothly at `timeSeconds` using linear/SLERP interpolation.
bool SampleKimodoClip(const KimodoMotionClip& clip,
                      float timeSeconds,
                      bool looping,
                      Animation::CanonicalHumanoidPose& outPose,
                      KimodoTrajectorySample& outRoot);

} // namespace GameEngine::KimodoMotion
