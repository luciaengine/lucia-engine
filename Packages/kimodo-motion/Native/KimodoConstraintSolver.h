#pragma once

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

/// Input specification for the clean-room two-stage kinematic motion synthesizer.
struct KimodoMotionRequest
{
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    std::string Prompt = "walk forward";
    float DurationSeconds = 4.0f;
    float Fps = 30.0f;
    float TargetSpeedMps = 1.35f;
    bool Looping = true;
    bool FootLockEnabled = true;
    uint32 Seed = 1u;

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
    std::vector<KimodoTrajectorySample> Trajectory;
    std::vector<Animation::CanonicalHumanoidPose> Frames;
};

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

/// Full two-stage clean-room kinematic motion generator (Stage 1 trajectory + Stage 2 body articulation).
KimodoMotionClip GenerateKimodoMotion(const KimodoMotionRequest& request);

/// Samples a synthesized clip smoothly at `timeSeconds` using linear/SLERP interpolation.
bool SampleKimodoClip(const KimodoMotionClip& clip,
                      float timeSeconds,
                      bool looping,
                      Animation::CanonicalHumanoidPose& outPose,
                      KimodoTrajectorySample& outRoot);

} // namespace GameEngine::KimodoMotion
