#pragma once

#include "AjianMotionBridge.h"
#include "AjianMotionComponent.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace GameEngine::AjianMotion
{

/// Procedural locomotion and additive gesture modes.
enum class AjianGaitMode : std::uint8_t
{
    Idle = 0,
    Walk = 1,
    Run = 2,
    Sprint = 3,
    Wave = 4,
    Reach = 5,
    Turn = 6,
};

/// Travel steering direction matching upstream strideBar controls.
enum class AjianTravelDirection : std::uint8_t
{
    Straight = 0,
    TurnLeft = 1,
    TurnRight = 2,
};

/// Editable upper-body gesture overlay presets.
enum class AjianGestureKind : std::uint8_t
{
    None = 0,
    Wave = 1,
    Point = 2,
    Beckon = 3,
    Salute = 4,
    ChopCut = 5,
    Cheer = 6,
    Think = 7,
};

/// Motion and Skills65 preset library categories.
enum class AjianSkillCategory : std::uint8_t
{
    Locomotion = 0,
    TurnsAndPivots = 1,
    GesturesAndEmotes = 2,
    ReachingAndGrasping = 3,
    PropsAndCutting = 4,
    AthleticAndCombat = 5,
    SittingAndIdle = 6,
};

const char* AjianGaitModeToString(AjianGaitMode mode);
const char* AjianTravelDirectionToString(AjianTravelDirection direction);
const char* AjianGestureKindToString(AjianGestureKind gesture);
const char* AjianSkillCategoryToString(AjianSkillCategory category);
const char* AjianCameraPresetToString(Components::AjianCameraPreset preset);
float AjianCameraPresetDegrees(Components::AjianCameraPreset preset);

/// Tuning parameters driving procedural locomotion, steering, and gesture synthesis.
struct AjianGaitParams
{
    float StrideLength = 0.72f;
    float CadenceHz = 1.65f;
    float StepHeight = 0.14f;
    float ArmSwing = 0.65f;
    float HipBounce = 0.04f;
    float HipSway = 0.03f;
    float TorsoLeanDegrees = 6.0f;
    float GestureWeight = 0.0f;
    float GestureSpeed = 1.25f;
    float TurnRateDegreesPerSec = 45.0f;
    AjianTravelDirection TravelDirection = AjianTravelDirection::Straight;
    AjianGestureKind Gesture = AjianGestureKind::None;

    void Sanitize();
};

/// Single built-in procedural skill entry in the MIT Skills65 motion library.
struct AjianSkillPreset
{
    std::int32_t Index = 0;
    const char* Id = "";
    AjianSkillCategory Category = AjianSkillCategory::Locomotion;
    const char* SolverTag = "body12";
    const char* Title = "";
    const char* Caption = "";
    const char* Note = "";
    float DurationSeconds = 4.0f;
    Components::AjianCameraPreset RecommendedCamera = Components::AjianCameraPreset::Angle42;
    bool HasPropTrail = false;
    AjianGaitMode BaseMode = AjianGaitMode::Walk;
    AjianGaitParams DefaultParams{};
};

/// Stateful procedural humanoid locomotion and gesture synthesizer.
class AjianGaitController
{
  public:
    void Reset();
    void Advance(float deltaSeconds, AjianGaitMode mode, const AjianGaitParams& params);

    void Evaluate(AjianGaitMode mode,
                  const AjianGaitParams& params,
                  float phaseRadians,
                  float gestureTimeSeconds,
                  Animation::CanonicalHumanoidPose& outPose) const;

    void EvaluateCurrent(AjianGaitMode mode,
                         const AjianGaitParams& params,
                         Animation::CanonicalHumanoidPose& outPose) const;

    float GetPhaseRadians() const { return m_PhaseRadians; }
    float GetGestureTimeSeconds() const { return m_GestureTimeSeconds; }
    void SetPhaseRadians(float phaseRadians);
    void SetGestureTimeSeconds(float gestureTimeSeconds);

  private:
    float m_PhaseRadians = 0.0f;
    float m_GestureTimeSeconds = 0.0f;
};

/// Returns the built-in searchable MIT procedural motion and Skills65 library (35 skills across 7 categories).
std::span<const AjianSkillPreset> GetAjianSkillLibrary();

/// Lookup helpers for the built-in Skills65 preset library.
const AjianSkillPreset* FindAjianSkillByIndex(std::int32_t index);
const AjianSkillPreset* FindAjianSkillById(std::string_view id);

/// Evaluates a built-in Skills65 preset deterministically at `timeSeconds` with live parameter overrides.
void EvaluateSkillPreset(const AjianSkillPreset& preset,
                         const AjianGaitParams& params,
                         float timeSeconds,
                         Animation::CanonicalHumanoidPose& outPose);

/// Evaluates the additive editable gesture overlay directly onto a canonical pose.
void ApplyEditableGestureOverlay(Animation::CanonicalHumanoidPose& pose,
                                 AjianGestureKind gesture,
                                 float gestureTimeSeconds,
                                 float weight,
                                 float speed);

/// Computes a representative 3D prop/wrist trail point in character space for gizmo visualization.
Mathematics::Vector3 SamplePropTrailPoint(const AjianSkillPreset* preset,
                                          const AjianGaitParams& params,
                                          float timeSeconds);

/// Extracts sanitized AjianGaitParams from an ECS AjianMotion component.
AjianGaitParams ExtractGaitParamsFromComponent(const Components::AjianMotion& comp);

/// Applies a Skills65 preset's defaults onto an ECS AjianMotion component.
void ApplySkillPresetToComponent(const AjianSkillPreset& preset, Components::AjianMotion& comp);

/// Evaluates an ECS AjianMotion component at `timeSeconds` into a CanonicalHumanoidPose
/// (handles Sparse Pose Reconstruction, Skill Presets, and Procedural Gait modes).
void EvaluateComponentPose(const Components::AjianMotion& comp,
                           float timeSeconds,
                           Animation::CanonicalHumanoidPose& outPose);

/// Samples a procedural gait mode into a self-contained looping AjianMotionClip.
AjianMotionClip BuildClipFromGait(AjianGaitMode mode,
                                  const AjianGaitParams& params,
                                  float durationSeconds = 2.0f,
                                  float sampleRateHz = 30.0f,
                                  const std::string& clipName = "ProceduralGait");

/// Samples a built-in Skills65 preset into a self-contained AjianMotionClip.
AjianMotionClip BuildClipFromSkill(const AjianSkillPreset& preset,
                                   const AjianGaitParams& params,
                                   float sampleRateHz = 30.0f);

/// Formats a structured prompt summary mirroring upstream's Copy prompt workflow.
std::string BuildAjianPromptSummary(const Components::AjianMotion& comp);

} // namespace GameEngine::AjianMotion
