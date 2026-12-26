#include "AI/PerceptionSystem.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::AI
{
namespace
{

constexpr float32 kEpsilon = 1.0e-5f;
constexpr float32 kRadToDeg = 57.2957795131f;

} // namespace

void PerceptionSystem::SetLineOfSightCallback(LineOfSightCallback callback)
{
    m_LineOfSightCallback = std::move(callback);
}

void PerceptionSystem::SetSoundDampingCallback(SoundDampingCallback callback)
{
    m_SoundDampingCallback = std::move(callback);
}

void PerceptionSystem::EmitSound(const SoundStimulus& stimulus)
{
    m_PendingSounds.push_back(stimulus);
}

void PerceptionSystem::ClearPendingSounds()
{
    m_PendingSounds.clear();
}

void PerceptionSystem::ClearState(uint64 agentId)
{
    m_AgentStates.Erase(agentId);
}

void PerceptionSystem::ClearAll()
{
    m_PendingSounds.clear();
    m_AgentStates.Clear();
}

AwarenessLevel PerceptionSystem::ClassifyAwareness(float32 awareness, const PerceptionConfig& config)
{
    if (awareness >= config.AlertThreshold)
    {
        return AwarenessLevel::Alert;
    }
    if (awareness >= config.SuspiciousThreshold)
    {
        return AwarenessLevel::Suspicious;
    }
    return AwarenessLevel::Unaware;
}

float32 PerceptionSystem::EvaluateSight(const PerceptionAgent& agent,
                                        const PerceptionTarget& target,
                                        const LineOfSightCallback& losCallback)
{
    if (target.Id == agent.Id && agent.Id != 0)
    {
        return 0.0f;
    }
    if (agent.Config.IgnoreSameTeam && target.Team == agent.Team)
    {
        return 0.0f;
    }

    const float32 sightRange = agent.Config.SightRange;
    const float32 visibility = std::clamp(target.Visibility, 0.0f, 1.0f);
    if (sightRange <= kEpsilon || visibility <= 0.0f)
    {
        return 0.0f;
    }

    const Mathematics::Vector3 toTarget = target.Position - agent.Position;
    const float32 distSq = toTarget.LengthSquared();
    if (distSq > sightRange * sightRange)
    {
        return 0.0f;
    }

    const float32 dist = std::sqrt(distSq);
    float32 angleFactor = 1.0f;

    if (dist > kEpsilon)
    {
        const Mathematics::Vector3 forward = agent.Forward.NormalizeOr({0.0f, 0.0f, 1.0f});
        const Mathematics::Vector3 dir = toTarget / dist;
        const float32 cosAngle = std::clamp(Mathematics::Vector3::Dot(forward, dir), -1.0f, 1.0f);
        const float32 angleDeg = std::acos(cosAngle) * kRadToDeg;

        const float32 innerHalf = std::clamp(agent.Config.SightHalfAngleDegrees, 0.0f, 180.0f);
        const float32 outerHalf = std::clamp(std::max(agent.Config.PeripheralHalfAngleDegrees, innerHalf), 0.0f, 180.0f);

        if (angleDeg > outerHalf)
        {
            return 0.0f;
        }
        if (angleDeg > innerHalf)
        {
            const float32 span = outerHalf - innerHalf;
            angleFactor = (span > kEpsilon) ? (1.0f - (angleDeg - innerHalf) / span) : 0.0f;
        }
    }

    if (losCallback && !losCallback(agent.Position, target.Position))
    {
        return 0.0f;
    }

    const float32 distanceFactor = 1.0f - 0.5f * std::clamp(dist / sightRange, 0.0f, 1.0f);
    return std::clamp(angleFactor * distanceFactor * visibility, 0.0f, 1.0f);
}

float32 PerceptionSystem::EvaluateSound(const PerceptionAgent& agent,
                                        const SoundStimulus& stimulus,
                                        const SoundDampingCallback& dampingCallback)
{
    if (stimulus.SourceId == agent.Id && agent.Id != 0)
    {
        return 0.0f;
    }
    if (agent.Config.IgnoreSameTeam && stimulus.Team == agent.Team)
    {
        return 0.0f;
    }

    if (stimulus.Radius <= kEpsilon || stimulus.Loudness <= 0.0f ||
        agent.Config.HearingRange <= kEpsilon || agent.Config.HearingSensitivity <= 0.0f)
    {
        return 0.0f;
    }

    const float32 distSq = (stimulus.Position - agent.Position).LengthSquared();
    const float32 effectiveMaxRadius = std::min(stimulus.Radius, agent.Config.HearingRange);
    if (distSq > effectiveMaxRadius * effectiveMaxRadius)
    {
        return 0.0f;
    }

    const float32 dist = std::sqrt(distSq);
    const float32 normalizedDist = std::clamp(dist / stimulus.Radius, 0.0f, 1.0f);
    const float32 attenuation = (1.0f - normalizedDist) * (1.0f - normalizedDist);

    float32 transmission = 1.0f;
    if (dampingCallback)
    {
        transmission = std::clamp(dampingCallback(stimulus.Position, agent.Position), 0.0f, 1.0f);
    }

    return std::max(0.0f, stimulus.Loudness * attenuation * agent.Config.HearingSensitivity * transmission);
}

void PerceptionSystem::Update(std::span<const PerceptionAgent> agents,
                              std::span<const PerceptionTarget> targets,
                              float32 dt)
{
    const float32 safeDt = std::max(dt, 0.0f);

    for (const PerceptionAgent& agent : agents)
    {
        AgentAwarenessState& state = m_AgentStates.GetOrInsert(agent.Id);
        state.HasLineOfSight = false;
        state.HeardStimulusThisStep = false;
        state.LastSightStrength = 0.0f;
        state.LastHearingStrength = 0.0f;

        float32 bestSightStrength = 0.0f;
        uint64 bestSightTargetId = 0;
        Mathematics::Vector3 bestSightPos = state.LastKnownPosition;

        for (const PerceptionTarget& target : targets)
        {
            const float32 strength = EvaluateSight(agent, target, m_LineOfSightCallback);
            if (strength > bestSightStrength)
            {
                bestSightStrength = strength;
                bestSightTargetId = target.Id;
                bestSightPos = target.Position;
            }
        }

        float32 bestSoundStrength = 0.0f;
        uint64 bestSoundSourceId = 0;
        Mathematics::Vector3 bestSoundPos = state.LastKnownPosition;

        for (const SoundStimulus& sound : m_PendingSounds)
        {
            const float32 strength = EvaluateSound(agent, sound, m_SoundDampingCallback);
            if (strength > bestSoundStrength)
            {
                bestSoundStrength = strength;
                bestSoundSourceId = sound.SourceId;
                bestSoundPos = sound.Position;
            }
        }

        state.LastSightStrength = bestSightStrength;
        state.LastHearingStrength = bestSoundStrength;
        state.HasLineOfSight = bestSightStrength > 0.0f;
        state.HeardStimulusThisStep = bestSoundStrength > 0.0f;

        const bool receivedStimulus = state.HasLineOfSight || state.HeardStimulusThisStep;
        if (receivedStimulus)
        {
            state.TimeSinceLastStimulus = 0.0f;
            const float32 sightGain = bestSightStrength * std::max(agent.Config.SightGainRate, 0.0f) * safeDt;
            state.Awareness = std::clamp(state.Awareness + sightGain + bestSoundStrength, 0.0f, 1.0f);

            if (bestSightStrength >= bestSoundStrength)
            {
                state.LastStimulusSourceId = bestSightTargetId;
                state.LastKnownPosition = bestSightPos;
            }
            else
            {
                state.LastStimulusSourceId = bestSoundSourceId;
                state.LastKnownPosition = bestSoundPos;
            }
        }
        else
        {
            state.TimeSinceLastStimulus += safeDt;
            if (state.TimeSinceLastStimulus >= std::max(agent.Config.DecayDelaySeconds, 0.0f))
            {
                const float32 decay = std::max(agent.Config.AwarenessDecayRate, 0.0f) * safeDt;
                state.Awareness = std::max(0.0f, state.Awareness - decay);
            }
        }

        state.Level = ClassifyAwareness(state.Awareness, agent.Config);
    }

    m_PendingSounds.clear();
}

const AgentAwarenessState* PerceptionSystem::GetAgentState(uint64 agentId) const
{
    return m_AgentStates.Find(agentId);
}

AwarenessLevel PerceptionSystem::GetAwarenessLevel(uint64 agentId) const
{
    const AgentAwarenessState* state = m_AgentStates.Find(agentId);
    return (state != nullptr) ? state->Level : AwarenessLevel::Unaware;
}

float32 PerceptionSystem::GetAwarenessValue(uint64 agentId) const
{
    const AgentAwarenessState* state = m_AgentStates.Find(agentId);
    return (state != nullptr) ? state->Awareness : 0.0f;
}

} // namespace GameEngine::AI
