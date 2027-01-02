#pragma once

#include "Animation/HumanBone.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "NekoAnimatorComponent.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::NekoAnimator
{

inline constexpr std::size_t kNekoCanonicalBoneCount = 22u;

/// Metadata for one canonical body bone in the 22-bone Neko Animator rig.
struct NekoBoneMeta
{
    Animation::HumanBone Bone = Animation::HumanBone::None;
    int ParentIndex = -1;
    int MirrorIndex = 0;
    int Depth = 0;
    const char* Label = "";
    const char* Group = "";
    Mathematics::Vector3 RestOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 DefaultMinDeg{-180.0f, -180.0f, -180.0f};
    Mathematics::Vector3 DefaultMaxDeg{180.0f, 180.0f, 180.0f};
};

/// Returns the static table of 22 canonical body bones.
const std::array<NekoBoneMeta, kNekoCanonicalBoneCount>& GetNekoBoneTable();

/// Maps a canonical HumanBone to its 0..21 table index, or -1 if not a body bone.
int NekoBoneIndexFromHumanBone(Animation::HumanBone bone);

/// Maps a 0..21 table index to its canonical HumanBone, or HumanBone::None if out of range.
Animation::HumanBone NekoHumanBoneFromIndex(int index);

/// Returns all canonical bones belonging to `part` (body + fingers where applicable).
std::vector<Animation::HumanBone> GetBodyPartBones(Components::NekoBodyPart part);

/// Converts intrinsic XYZ Euler angles (degrees) into a unit quaternion.
Mathematics::Quaternion NekoEulerDegreesToQuat(const Mathematics::Vector3& degrees);

/// Extracts intrinsic XYZ Euler angles (degrees) from a quaternion.
Mathematics::Vector3 NekoQuatToEulerDegrees(const Mathematics::Quaternion& q);

/// Per-bone angular joint limit (local Euler XYZ clamp in degrees).
struct NekoJointLimit
{
    bool Enabled = true;
    Mathematics::Vector3 MinDeg{-180.0f, -180.0f, -180.0f};
    Mathematics::Vector3 MaxDeg{180.0f, 180.0f, 180.0f};
};

/// Returns anatomical default angular limits for `bone`.
NekoJointLimit GetDefaultJointLimit(Animation::HumanBone bone);

/// Clamps `rotation` to `limit` in Euler degrees when `limit.Enabled` is true.
Mathematics::Quaternion ClampRotationToJointLimit(const Mathematics::Quaternion& rotation,
                                                  const NekoJointLimit& limit,
                                                  bool* outClamped = nullptr);

/// Symmetry operation for pose mirroring.
enum class NekoMirrorMode : std::uint8_t
{
    LeftToRight = 0,
    RightToLeft = 1,
    FlipPose = 2,
};

/// Mirrors `pose` across the sagittal YZ plane (normal X).
void MirrorHumanoidPose(Animation::CanonicalHumanoidPose& pose, NekoMirrorMode mode);

/// Preset finger bend/spread parameters for hand shapes.
struct NekoHandPresetParams
{
    float Curl = 0.25f;
    float Spread = 0.0f;
    std::array<float, 5> FingerBends{0.15f, 0.20f, 0.27f, 0.33f, 0.38f};
    std::array<float, 5> FingerSpreads{0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
};

/// Returns default finger bend and spread parameters for `preset`.
NekoHandPresetParams GetHandShapeParams(Components::NekoHandShapePreset preset);

/// Writes canonical finger rotations (and subtle wrist posture) for `preset` + overrides.
void ApplyHandShapeToPose(Animation::CanonicalHumanoidPose& pose,
                          bool isLeft,
                          Components::NekoHandShapePreset preset,
                          float curlOverride,
                          float spreadOverride);

/// Secondary-motion damped angular spring parameters for one bone.
struct NekoSpringConfig
{
    bool Enabled = false;
    float Stiffness = 45.0f;
    float Damping = 6.0f;
    float Gravity = 0.0f;
    float Drag = 0.15f;
};

/// Deterministic runtime integration state for one spring-driven bone.
struct NekoSpringRuntime
{
    Mathematics::Vector3 AngleOffsetRad{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 AngularVelocityRad{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion PrevTargetRot{};
    bool HasPrev = false;

    void Reset()
    {
        AngleOffsetRad = {0.0f, 0.0f, 0.0f};
        AngularVelocityRad = {0.0f, 0.0f, 0.0f};
        PrevTargetRot = Mathematics::Quaternion::Identity();
        HasPrev = false;
    }
};

/// Advances a bone's angular spring deterministically and returns the spring-adjusted rotation.
Mathematics::Quaternion StepNekoSpring(const NekoSpringConfig& config,
                                       NekoSpringRuntime& runtime,
                                       const Mathematics::Quaternion& targetRot,
                                       float dtSeconds);

/// Helper / twist bone drive configuration for anatomical volume preservation.
struct NekoHelperBoneConfig
{
    bool Enabled = false;
    Animation::HumanBone DriverBone = Animation::HumanBone::None;
    float TwistRatio = 0.5f;
    float SwingRatio = 0.0f;
    Mathematics::Vector3 TwistAxis{0.0f, 1.0f, 0.0f};
};

/// Decomposes `rotation` into `outSwing * outTwist` around `unitAxis`.
void DecomposeSwingTwist(const Mathematics::Quaternion& rotation,
                         const Mathematics::Vector3& unitAxis,
                         Mathematics::Quaternion& outSwing,
                         Mathematics::Quaternion& outTwist);

/// Computes a helper bone rotation blending `SwingRatio` and `TwistRatio` of `driverRot`.
Mathematics::Quaternion ComputeHelperBoneDrive(const NekoHelperBoneConfig& config,
                                               const Mathematics::Quaternion& baseRot,
                                               const Mathematics::Quaternion& driverRot);

/// Populates default anatomical helper-bone twist drive rules across the 22-bone rig.
std::array<NekoHelperBoneConfig, kNekoCanonicalBoneCount> BuildDefaultHelperConfigs(bool enabled);

/// Display names for enum presets and tools.
const char* NekoStatePresetName(Components::NekoAnimatorStatePreset preset);
const char* NekoCharacterPresetName(Components::NekoCharacterPreset preset);
const char* NekoPropPresetName(Components::NekoPropPreset preset);
const char* NekoHandShapePresetName(Components::NekoHandShapePreset preset);
const char* NekoEasingModeName(Components::NekoEasingMode mode);
const char* NekoActionToolName(Components::NekoActionTool tool);
const char* NekoBodyPartName(Components::NekoBodyPart part);

/// Named pose state evaluated by NekoAnimatorEvaluator.
struct NekoAnimatorState
{
    std::string Name;
    Animation::CanonicalHumanoidPose BasePose;
    float BreathingAmplitudeRadians = 0.0f;
    float BreathingFrequencyHz = 0.25f;
};

/// Optional additive procedural overlay applied on top of the active state pose.
struct NekoProceduralParameters
{
    float HeadYawRadians = 0.0f;
    float HeadPitchRadians = 0.0f;
    float SpineLeanRadians = 0.0f;
};

/// Evaluates named canonical humanoid pose states with clamped cross-fade transitions.
class NekoAnimatorEvaluator
{
  public:
    void RegisterState(NekoAnimatorState state);
    bool HasState(std::string_view name) const;
    bool TransitionTo(std::string_view name, float blendDurationSeconds = 0.2f);
    void Advance(float deltaSeconds);
    void SetProceduralParameters(const NekoProceduralParameters& parameters);

    bool Evaluate(Animation::CanonicalHumanoidPose& outPose) const;
    std::string_view GetCurrentStateName() const { return m_CurrentState; }
    bool IsTransitioning() const { return m_IsTransitioning; }

  private:
    void ApplyProceduralLayer(Animation::CanonicalHumanoidPose& inOutPose) const;

    FlatMap<std::string, NekoAnimatorState> m_States;
    std::string m_CurrentState;
    std::string m_PreviousState;
    NekoProceduralParameters m_Procedural;
    float m_ElapsedSeconds = 0.0f;
    float m_TransitionElapsed = 0.0f;
    float m_TransitionDuration = 0.0f;
    bool m_IsTransitioning = false;
};

} // namespace GameEngine::NekoAnimator
