#pragma once

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationPose.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Animation
{

class StateMachineNode;

/// Quintic polynomial inertialization curve for a single scalar offset with
/// C2-continuous boundary conditions at both transition start and completion.
struct QuinticInertializer
{
    float X0 = 0.0f;
    float V0 = 0.0f;
    float A0 = 0.0f;
    float CoeffA = 0.0f;
    float CoeffB = 0.0f;
    float CoeffC = 0.0f;
    float Duration = 0.0f;

    void Configure(float offset,
                   float velocity,
                   float desiredDuration,
                   float minDuration = 0.02f,
                   float maxDuration = 1.0f);
    void Reset();

    float Evaluate(float elapsed) const;
    float EvaluateVelocity(float elapsed) const;
    float EvaluateAcceleration(float elapsed) const;
};

/// C2-continuous quintic inertialization node for seamless pose transitions.
/// Supports both single-source transition triggering (optionally watching a
/// StateMachineNode for active-state changes) and multi-input switching.
class InertializationNode : public AnimGraphNode
{
public:
    void SetSource(std::unique_ptr<AnimGraphNode> node);
    const AnimGraphNode* GetSource() const { return m_Source.get(); }

    /// Multi-input switching mode: register candidate poses and call
    /// SetActiveInput() to inertialize between them.
    uint32_t AddInput(std::unique_ptr<AnimGraphNode> node);
    void SetActiveInput(uint32_t index, float durationSeconds = -1.0f);
    uint32_t GetActiveInputIndex() const { return m_ActiveInput; }
    uint32_t GetInputCount() const { return static_cast<uint32_t>(m_Inputs.size()); }

    /// Optionally watch a non-owning StateMachineNode and automatically capture
    /// an inertialization transition whenever its active state index changes.
    void WatchStateMachine(const StateMachineNode* stateMachine, float durationSeconds = -1.0f);

    /// Trigger an inertialization transition on the next Evaluate call.
    void RequestTransition(float durationSeconds = -1.0f);

    /// Default duration used when callers omit durationSeconds.
    void SetDefaultDuration(float durationSeconds);
    float GetDefaultDuration() const { return m_DefaultDuration; }

    /// Half-life parameterization: maps to blend duration = 2 * halfLife
    /// (at t = halfLife, a zero-velocity quintic step reaches exactly 50% decay).
    void SetHalfLife(float halfLifeSeconds);
    float GetHalfLife() const { return m_DefaultDuration * 0.5f; }

    void SetMinDuration(float minDurationSeconds);
    void SetMaxDuration(float maxDurationSeconds);
    float GetMinDuration() const { return m_MinDuration; }
    float GetMaxDuration() const { return m_MaxDuration; }

    bool IsTransitioning() const { return m_Active && m_Elapsed < m_ActiveDuration; }
    float GetActiveDuration() const { return m_ActiveDuration; }
    float GetElapsedTime() const { return m_Elapsed; }
    float GetTimeRemaining() const;

    void Reset();
    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    struct BoneState
    {
        QuinticInertializer Pos[3]{};
        QuinticInertializer Rot[3]{}; // SO(3) log-map rotation vector components
        QuinticInertializer Scale[3]{};
    };

    void CaptureTransition(const AnimationPose& targetPose, float durationSeconds);
    void UpdateVelocityEstimate(const AnimationPose& currentOutput, float deltaTime);
    void ResizeBuffers(uint32_t boneCount);

    std::unique_ptr<AnimGraphNode> m_Source;
    std::vector<std::unique_ptr<AnimGraphNode>> m_Inputs;
    uint32_t m_ActiveInput = 0u;

    const StateMachineNode* m_WatchedStateMachine = nullptr;
    uint32_t m_LastObservedState = 0u;
    bool m_HasObservedState = false;
    float m_WatchedTransitionDuration = -1.0f;

    float m_DefaultDuration = 0.25f;
    float m_MinDuration = 0.02f;
    float m_MaxDuration = 1.0f;

    bool m_TransitionPending = false;
    float m_PendingDuration = -1.0f;
    bool m_Active = false;
    float m_Elapsed = 0.0f;
    float m_ActiveDuration = 0.0f;
    bool m_HasHistory = false;

    AnimationPose m_PreviousOutput;
    std::vector<Mathematics::Vector3> m_PreviousPosVelocity;
    std::vector<Mathematics::Vector3> m_PreviousAngVelocity;
    std::vector<Mathematics::Vector3> m_PreviousScaleVelocity;
    std::vector<BoneState> m_BoneStates;
};

} // namespace GameEngine::Animation
