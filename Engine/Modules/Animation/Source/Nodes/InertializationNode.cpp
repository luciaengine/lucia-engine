#include "Animation/Nodes/InertializationNode.h"

#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/StateMachineNode.h"
#include "Animation/QuaternionMath.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Animation
{
namespace
{
constexpr float kMinSafeDuration = 1e-4f;
constexpr float kEpsilon = 1e-6f;
constexpr float kHalfLifeToDuration = 2.0f;

// Logarithm map of unit quaternion onto so(3) rotation vector (axis * angle).
Mathematics::Vector3 QuatToRotVec(const Mathematics::Quaternion& q)
{
    glm::quat g = q.Normalized().GetGLM();
    if (g.w < 0.0f)
        g = glm::quat(-g.w, -g.x, -g.y, -g.z);
    const Mathematics::Vector3 v(g.x, g.y, g.z);
    const float vLen = v.Length();
    if (vLen < kEpsilon)
        return v * 2.0f;
    const float angle = 2.0f * std::atan2(vLen, g.w);
    return v * (angle / vLen);
}

// Exponential map from so(3) rotation vector (axis * angle) to unit quaternion.
Mathematics::Quaternion RotVecToQuat(const Mathematics::Vector3& rotVec)
{
    const float angle = rotVec.Length();
    if (angle < kEpsilon)
        return Mathematics::Quaternion(1.0f, 0.5f * rotVec.x, 0.5f * rotVec.y, 0.5f * rotVec.z).Normalized();
    const float halfAngle = 0.5f * angle;
    const float s = std::sin(halfAngle) / angle;
    return Mathematics::Quaternion(std::cos(halfAngle), rotVec.x * s, rotVec.y * s, rotVec.z * s).Normalized();
}

Mathematics::Vector3 SanitizeVec3(const Mathematics::Vector3& v)
{
    return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z))
        ? v
        : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
}
} // namespace

void QuinticInertializer::Configure(float offset,
                                    float velocity,
                                    float desiredDuration,
                                    float minDuration,
                                    float maxDuration)
{
    if (!std::isfinite(offset) || !std::isfinite(velocity) ||
        (std::abs(offset) < kEpsilon && std::abs(velocity) < kEpsilon))
    {
        Reset();
        return;
    }

    const float lo = std::max(kMinSafeDuration, minDuration);
    const float hi = std::max(lo, maxDuration);
    float t1 = std::clamp(std::isfinite(desiredDuration) ? desiredDuration : lo, lo, hi);

    // Orient coordinates so offset is non-negative when clamping overshoot.
    const float dir = offset >= 0.0f ? 1.0f : -1.0f;
    const float sx0 = dir * offset;
    const float sv0 = dir * velocity;

    if (sv0 < -kEpsilon && sx0 > kEpsilon)
    {
        const float noOvershootDuration = -5.0f * sx0 / sv0;
        if (std::isfinite(noOvershootDuration))
            t1 = std::max(kMinSafeDuration, std::min(t1, noOvershootDuration));
    }

    const float t1Sq = t1 * t1;
    const float t1Cu = t1Sq * t1;
    const float t1Qu = t1Cu * t1;
    const float t1Qi = t1Qu * t1;

    float sa0 = 0.0f;
    if (sx0 > kEpsilon)
        sa0 = std::max(0.0f, (-8.0f * sv0 * t1 - 20.0f * sx0) / t1Sq);

    X0 = offset;
    V0 = velocity;
    A0 = dir * sa0;
    Duration = t1;

    const float a0t2 = A0 * t1Sq;
    const float v0t1 = V0 * t1;
    CoeffA = -(a0t2 + 6.0f * v0t1 + 12.0f * X0) / (2.0f * t1Qi);
    CoeffB = (3.0f * a0t2 + 16.0f * v0t1 + 30.0f * X0) / (2.0f * t1Qu);
    CoeffC = -(3.0f * a0t2 + 12.0f * v0t1 + 20.0f * X0) / (2.0f * t1Cu);
}

void QuinticInertializer::Reset()
{
    X0 = 0.0f;
    V0 = 0.0f;
    A0 = 0.0f;
    CoeffA = 0.0f;
    CoeffB = 0.0f;
    CoeffC = 0.0f;
    Duration = 0.0f;
}

float QuinticInertializer::Evaluate(float elapsed) const
{
    if (Duration <= 0.0f || elapsed >= Duration)
        return 0.0f;
    const float t = std::max(0.0f, elapsed);
    return ((((CoeffA * t + CoeffB) * t + CoeffC) * t + 0.5f * A0) * t + V0) * t + X0;
}

float QuinticInertializer::EvaluateVelocity(float elapsed) const
{
    if (Duration <= 0.0f || elapsed >= Duration)
        return 0.0f;
    const float t = std::max(0.0f, elapsed);
    return (((5.0f * CoeffA * t + 4.0f * CoeffB) * t + 3.0f * CoeffC) * t + A0) * t + V0;
}

float QuinticInertializer::EvaluateAcceleration(float elapsed) const
{
    if (Duration <= 0.0f || elapsed >= Duration)
        return 0.0f;
    const float t = std::max(0.0f, elapsed);
    return ((20.0f * CoeffA * t + 12.0f * CoeffB) * t + 6.0f * CoeffC) * t + A0;
}

void InertializationNode::SetSource(std::unique_ptr<AnimGraphNode> node)
{
    m_Source = std::move(node);
}

uint32_t InertializationNode::AddInput(std::unique_ptr<AnimGraphNode> node)
{
    const uint32_t index = static_cast<uint32_t>(m_Inputs.size());
    m_Inputs.push_back(std::move(node));
    return index;
}

void InertializationNode::SetActiveInput(uint32_t index, float durationSeconds)
{
    if (index >= m_Inputs.size())
        return;
    if (index != m_ActiveInput)
    {
        m_ActiveInput = index;
        RequestTransition(durationSeconds);
    }
}

void InertializationNode::WatchStateMachine(const StateMachineNode* stateMachine, float durationSeconds)
{
    m_WatchedStateMachine = stateMachine;
    m_WatchedTransitionDuration = durationSeconds;
    m_HasObservedState = (stateMachine != nullptr);
    m_LastObservedState = stateMachine ? stateMachine->GetActiveStateIndex() : 0u;
}

void InertializationNode::RequestTransition(float durationSeconds)
{
    m_TransitionPending = true;
    m_PendingDuration = durationSeconds;
}

void InertializationNode::SetDefaultDuration(float durationSeconds)
{
    if (std::isfinite(durationSeconds))
        m_DefaultDuration = std::clamp(durationSeconds, m_MinDuration, m_MaxDuration);
}

void InertializationNode::SetHalfLife(float halfLifeSeconds)
{
    if (std::isfinite(halfLifeSeconds))
        SetDefaultDuration(halfLifeSeconds * kHalfLifeToDuration);
}

void InertializationNode::SetMinDuration(float minDurationSeconds)
{
    if (!std::isfinite(minDurationSeconds))
        return;
    m_MinDuration = std::max(kMinSafeDuration, minDurationSeconds);
    if (m_MaxDuration < m_MinDuration)
        m_MaxDuration = m_MinDuration;
    m_DefaultDuration = std::clamp(m_DefaultDuration, m_MinDuration, m_MaxDuration);
}

void InertializationNode::SetMaxDuration(float maxDurationSeconds)
{
    if (!std::isfinite(maxDurationSeconds))
        return;
    m_MaxDuration = std::max(m_MinDuration, maxDurationSeconds);
    m_DefaultDuration = std::clamp(m_DefaultDuration, m_MinDuration, m_MaxDuration);
}

float InertializationNode::GetTimeRemaining() const
{
    return IsTransitioning() ? (m_ActiveDuration - m_Elapsed) : 0.0f;
}

void InertializationNode::Reset()
{
    m_TransitionPending = false;
    m_PendingDuration = -1.0f;
    m_Active = false;
    m_Elapsed = 0.0f;
    m_ActiveDuration = 0.0f;
    m_HasHistory = false;
    m_HasObservedState = (m_WatchedStateMachine != nullptr);
    m_LastObservedState = m_WatchedStateMachine ? m_WatchedStateMachine->GetActiveStateIndex() : 0u;
    for (BoneState& bone : m_BoneStates)
    {
        for (uint32_t c = 0u; c < 3u; ++c)
        {
            bone.Pos[c].Reset();
            bone.Rot[c].Reset();
            bone.Scale[c].Reset();
        }
    }
    std::fill(m_PreviousPosVelocity.begin(), m_PreviousPosVelocity.end(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    std::fill(m_PreviousAngVelocity.begin(), m_PreviousAngVelocity.end(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    std::fill(m_PreviousScaleVelocity.begin(), m_PreviousScaleVelocity.end(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
}

void InertializationNode::ResizeBuffers(uint32_t boneCount)
{
    if (m_BoneStates.size() < boneCount)
        m_BoneStates.resize(boneCount);
    if (m_PreviousPosVelocity.size() < boneCount)
        m_PreviousPosVelocity.resize(boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    if (m_PreviousAngVelocity.size() < boneCount)
        m_PreviousAngVelocity.resize(boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    if (m_PreviousScaleVelocity.size() < boneCount)
        m_PreviousScaleVelocity.resize(boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
}

void InertializationNode::CaptureTransition(const AnimationPose& targetPose, float durationSeconds)
{
    const uint32_t boneCount = std::min(m_PreviousOutput.BoneCount, targetPose.BoneCount);
    ResizeBuffers(boneCount);

    const float desired = durationSeconds > 0.0f ? durationSeconds : m_DefaultDuration;
    const float clampedDuration = std::clamp(desired, m_MinDuration, m_MaxDuration);

    float maxBoneDuration = 0.0f;
    for (uint32_t i = 0u; i < boneCount; ++i)
    {
        BoneState& state = m_BoneStates[i];
        const Mathematics::Vector3 posOffset = m_PreviousOutput.Positions[i] - targetPose.Positions[i];
        const Mathematics::Vector3 scaleOffset = m_PreviousOutput.Scales[i] - targetPose.Scales[i];
        const Mathematics::Quaternion rotDiff =
            (m_PreviousOutput.Rotations[i] * Inverse(targetPose.Rotations[i])).Normalized();
        const Mathematics::Vector3 rotOffset = QuatToRotVec(rotDiff);

        for (uint32_t c = 0u; c < 3u; ++c)
        {
            state.Pos[c].Configure(posOffset[c], m_PreviousPosVelocity[i][c], clampedDuration,
                                   m_MinDuration, m_MaxDuration);
            state.Rot[c].Configure(rotOffset[c], m_PreviousAngVelocity[i][c], clampedDuration,
                                   m_MinDuration, m_MaxDuration);
            state.Scale[c].Configure(scaleOffset[c], m_PreviousScaleVelocity[i][c], clampedDuration,
                                     m_MinDuration, m_MaxDuration);

            maxBoneDuration = std::max({maxBoneDuration, state.Pos[c].Duration,
                                        state.Rot[c].Duration, state.Scale[c].Duration});
        }
    }

    m_ActiveDuration = maxBoneDuration;
    m_Elapsed = 0.0f;
    m_Active = maxBoneDuration > 0.0f;
}

void InertializationNode::UpdateVelocityEstimate(const AnimationPose& currentOutput, float deltaTime)
{
    const uint32_t boneCount = currentOutput.BoneCount;
    ResizeBuffers(boneCount);

    if (!m_HasHistory || m_PreviousOutput.BoneCount != boneCount ||
        !std::isfinite(deltaTime) || deltaTime <= kMinSafeDuration)
    {
        std::fill_n(m_PreviousPosVelocity.begin(), boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        std::fill_n(m_PreviousAngVelocity.begin(), boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        std::fill_n(m_PreviousScaleVelocity.begin(), boneCount, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        return;
    }

    const float invDt = 1.0f / deltaTime;
    for (uint32_t i = 0u; i < boneCount; ++i)
    {
        m_PreviousPosVelocity[i] = SanitizeVec3((currentOutput.Positions[i] - m_PreviousOutput.Positions[i]) * invDt);
        m_PreviousScaleVelocity[i] = SanitizeVec3((currentOutput.Scales[i] - m_PreviousOutput.Scales[i]) * invDt);
        const Mathematics::Quaternion dq =
            (currentOutput.Rotations[i] * Inverse(m_PreviousOutput.Rotations[i])).Normalized();
        m_PreviousAngVelocity[i] = SanitizeVec3(QuatToRotVec(dq) * invDt);
    }
}

void InertializationNode::Evaluate(EvaluationContext& ctx, AnimationPose& outPose)
{
    if (!m_Inputs.empty())
    {
        const uint32_t idx = std::min(m_ActiveInput, static_cast<uint32_t>(m_Inputs.size() - 1u));
        if (m_Inputs[idx])
            m_Inputs[idx]->Evaluate(ctx, outPose);
    }
    else if (m_Source)
    {
        m_Source->Evaluate(ctx, outPose);
    }

    if (m_WatchedStateMachine)
    {
        const uint32_t observedState = m_WatchedStateMachine->GetActiveStateIndex();
        if (m_HasObservedState && observedState != m_LastObservedState)
            RequestTransition(m_WatchedTransitionDuration);
        m_LastObservedState = observedState;
        m_HasObservedState = true;
    }

    const float dt = (std::isfinite(ctx.DeltaTime) && ctx.DeltaTime > 0.0f) ? ctx.DeltaTime : 0.0f;

    if (m_TransitionPending)
    {
        if (m_HasHistory && m_PreviousOutput.BoneCount == outPose.BoneCount)
            CaptureTransition(outPose, m_PendingDuration);
        m_TransitionPending = false;
        m_PendingDuration = -1.0f;
    }

    if (m_Active)
    {
        m_Elapsed += dt;
        if (m_Elapsed >= m_ActiveDuration)
        {
            m_Active = false;
        }
        else
        {
            const uint32_t boneCount = std::min(outPose.BoneCount, static_cast<uint32_t>(m_BoneStates.size()));
            for (uint32_t i = 0u; i < boneCount; ++i)
            {
                const BoneState& state = m_BoneStates[i];
                const Mathematics::Vector3 posOffset(
                    state.Pos[0].Evaluate(m_Elapsed),
                    state.Pos[1].Evaluate(m_Elapsed),
                    state.Pos[2].Evaluate(m_Elapsed));
                const Mathematics::Vector3 rotOffset(
                    state.Rot[0].Evaluate(m_Elapsed),
                    state.Rot[1].Evaluate(m_Elapsed),
                    state.Rot[2].Evaluate(m_Elapsed));
                const Mathematics::Vector3 scaleOffset(
                    state.Scale[0].Evaluate(m_Elapsed),
                    state.Scale[1].Evaluate(m_Elapsed),
                    state.Scale[2].Evaluate(m_Elapsed));

                outPose.Positions[i] = outPose.Positions[i] + posOffset;
                outPose.Rotations[i] = (RotVecToQuat(rotOffset) * outPose.Rotations[i]).Normalized();
                outPose.Scales[i] = outPose.Scales[i] + scaleOffset;
            }
        }
    }

    UpdateVelocityEstimate(outPose, dt);
    m_PreviousOutput.CopyFrom(outPose);
    m_HasHistory = true;
}

} // namespace GameEngine::Animation
