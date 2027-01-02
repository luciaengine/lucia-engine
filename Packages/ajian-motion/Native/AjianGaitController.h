#pragma once

#include "AjianMotionBridge.h"
#include "Animation/Humanoid/CanonicalHumanoidPose.h"

#include <cstdint>
#include <string>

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

const char* AjianGaitModeToString(AjianGaitMode mode);

/// Tuning parameters driving procedural locomotion and gesture synthesis.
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

    void Sanitize();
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

/// Samples a procedural gait mode into a self-contained looping AjianMotionClip.
AjianMotionClip BuildClipFromGait(AjianGaitMode mode,
                                  const AjianGaitParams& params,
                                  float durationSeconds = 2.0f,
                                  float sampleRateHz = 30.0f,
                                  const std::string& clipName = "ProceduralGait");

} // namespace GameEngine::AjianMotion
