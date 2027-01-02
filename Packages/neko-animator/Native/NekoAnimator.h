#pragma once

#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <string>
#include <string_view>

namespace GameEngine::NekoAnimator
{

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
