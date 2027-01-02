#include "NekoAnimator.h"

#include "Animation/HumanBone.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::NekoAnimator
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMaxHeadYawRadians = 1.22173048f;   // 70 deg
constexpr float kMaxHeadPitchRadians = 0.78539816f; // 45 deg
constexpr float kMaxSpineLeanRadians = 0.52359878f; // 30 deg

float ClampFinite(float value, float minValue, float maxValue)
{
    if (!std::isfinite(value))
        return 0.0f;
    return std::clamp(value, minValue, maxValue);
}

void ComposeRotation(Animation::CanonicalHumanoidPose& pose,
                     Animation::HumanBone bone,
                     const Mathematics::Quaternion& delta)
{
    const Mathematics::Quaternion current = pose.GetRotation(bone);
    pose.SetRotation(bone, current * delta);
}

} // namespace

void NekoAnimatorEvaluator::RegisterState(NekoAnimatorState state)
{
    if (state.Name.empty())
        return;
    state.BasePose.Sanitize();
    if (!std::isfinite(state.BreathingAmplitudeRadians))
        state.BreathingAmplitudeRadians = 0.0f;
    if (!std::isfinite(state.BreathingFrequencyHz) || state.BreathingFrequencyHz < 0.0f)
        state.BreathingFrequencyHz = 0.0f;

    const std::string key = state.Name;
    if (m_CurrentState.empty())
        m_CurrentState = key;
    m_States.InsertOrAssign(key, std::move(state));
}

bool NekoAnimatorEvaluator::HasState(std::string_view name) const
{
    return m_States.Find(std::string(name)) != nullptr;
}

bool NekoAnimatorEvaluator::TransitionTo(std::string_view name, float blendDurationSeconds)
{
    const std::string target(name);
    if (m_States.Find(target) == nullptr)
        return false;
    if (target == m_CurrentState && !m_IsTransitioning)
        return true;

    const float duration = std::isfinite(blendDurationSeconds) ? std::max(0.0f, blendDurationSeconds) : 0.0f;
    m_PreviousState = m_CurrentState;
    m_CurrentState = target;
    m_TransitionElapsed = 0.0f;
    m_TransitionDuration = duration;
    m_IsTransitioning = duration > 1e-6f && !m_PreviousState.empty() && m_PreviousState != m_CurrentState;
    return true;
}

void NekoAnimatorEvaluator::Advance(float deltaSeconds)
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    m_ElapsedSeconds += deltaSeconds;
    if (m_IsTransitioning)
    {
        m_TransitionElapsed += deltaSeconds;
        if (m_TransitionElapsed >= m_TransitionDuration)
        {
            m_TransitionElapsed = m_TransitionDuration;
            m_IsTransitioning = false;
        }
    }
}

void NekoAnimatorEvaluator::SetProceduralParameters(const NekoProceduralParameters& parameters)
{
    m_Procedural.HeadYawRadians = ClampFinite(parameters.HeadYawRadians, -kMaxHeadYawRadians, kMaxHeadYawRadians);
    m_Procedural.HeadPitchRadians = ClampFinite(parameters.HeadPitchRadians, -kMaxHeadPitchRadians, kMaxHeadPitchRadians);
    m_Procedural.SpineLeanRadians = ClampFinite(parameters.SpineLeanRadians, -kMaxSpineLeanRadians, kMaxSpineLeanRadians);
}

void NekoAnimatorEvaluator::ApplyProceduralLayer(Animation::CanonicalHumanoidPose& inOutPose) const
{
    if (std::abs(m_Procedural.SpineLeanRadians) > 1e-6f)
    {
        const Mathematics::Quaternion spineDelta = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(1.0f, 0.0f, 0.0f), m_Procedural.SpineLeanRadians);
        ComposeRotation(inOutPose, Animation::HumanBone::Spine, spineDelta);
    }

    if (std::abs(m_Procedural.HeadYawRadians) > 1e-6f || std::abs(m_Procedural.HeadPitchRadians) > 1e-6f)
    {
        const Mathematics::Quaternion yaw = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(0.0f, 1.0f, 0.0f), m_Procedural.HeadYawRadians);
        const Mathematics::Quaternion pitch = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(1.0f, 0.0f, 0.0f), m_Procedural.HeadPitchRadians);
        ComposeRotation(inOutPose, Animation::HumanBone::Head, yaw * pitch);
    }
}

bool NekoAnimatorEvaluator::Evaluate(Animation::CanonicalHumanoidPose& outPose) const
{
    const NekoAnimatorState* current = m_States.Find(m_CurrentState);
    if (!current)
    {
        outPose.Reset();
        return false;
    }

    Animation::CanonicalHumanoidPose currentPose = current->BasePose;
    if (std::abs(current->BreathingAmplitudeRadians) > 1e-6f && current->BreathingFrequencyHz > 0.0f)
    {
        const float wave = std::sin(m_ElapsedSeconds * kTwoPi * current->BreathingFrequencyHz);
        const Mathematics::Quaternion chestDelta = Mathematics::Quaternion::FromAxisAngle(
            Mathematics::Vector3(1.0f, 0.0f, 0.0f), wave * current->BreathingAmplitudeRadians);
        ComposeRotation(currentPose, Animation::HumanBone::Chest, chestDelta);
    }

    if (m_IsTransitioning && m_TransitionDuration > 1e-6f)
    {
        if (const NekoAnimatorState* previous = m_States.Find(m_PreviousState))
        {
            const float alpha = std::clamp(m_TransitionElapsed / m_TransitionDuration, 0.0f, 1.0f);
            Animation::CanonicalHumanoidPose::Blend(previous->BasePose, currentPose, alpha, outPose);
        }
        else
        {
            outPose = currentPose;
        }
    }
    else
    {
        outPose = currentPose;
    }

    ApplyProceduralLayer(outPose);
    outPose.Sanitize();
    return true;
}

} // namespace GameEngine::NekoAnimator
