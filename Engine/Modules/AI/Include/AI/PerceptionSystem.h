#pragma once

#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <functional>
#include <span>
#include <vector>

namespace GameEngine::AI
{

enum class AwarenessLevel : uint8
{
    Unaware = 0,
    Suspicious = 1,
    Alert = 2,
};

struct PerceptionConfig
{
    float32 SightRange = 20.0f;
    /// Half-angle of the primary sight cone in degrees (full awareness gain inside).
    float32 SightHalfAngleDegrees = 45.0f;
    /// Half-angle of the outer peripheral cone in degrees (smooth falloff from primary edge to zero).
    float32 PeripheralHalfAngleDegrees = 75.0f;
    float32 HearingRange = 16.0f;
    float32 HearingSensitivity = 1.0f;
    /// Awareness gained per second when a target is clearly visible at close range in the primary cone.
    float32 SightGainRate = 2.0f;
    float32 SuspiciousThreshold = 0.25f;
    float32 AlertThreshold = 0.85f;
    /// Seconds without any stimulus before awareness starts decaying.
    float32 DecayDelaySeconds = 1.0f;
    /// Awareness lost per second while decaying.
    float32 AwarenessDecayRate = 0.35f;
    bool IgnoreSameTeam = true;
};

struct PerceptionAgent
{
    uint64 Id = 0;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f};
    uint32 Team = 0;
    PerceptionConfig Config;
};

struct PerceptionTarget
{
    uint64 Id = 0;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    uint32 Team = 1;
    /// Stealth / exposure multiplier in [0, 1].
    float32 Visibility = 1.0f;
};

struct SoundStimulus
{
    uint64 SourceId = 0;
    uint32 Team = 1;
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    float32 Radius = 12.0f;
    float32 Loudness = 1.0f;
};

struct AgentAwarenessState
{
    AwarenessLevel Level = AwarenessLevel::Unaware;
    float32 Awareness = 0.0f;
    float32 TimeSinceLastStimulus = 0.0f;
    uint64 LastStimulusSourceId = 0;
    Mathematics::Vector3 LastKnownPosition{0.0f, 0.0f, 0.0f};
    bool HasLineOfSight = false;
    bool HeardStimulusThisStep = false;
    float32 LastSightStrength = 0.0f;
    float32 LastHearingStrength = 0.0f;
};

/// Clean-room sight-cone and sound-propagation perception system with per-agent awareness decay.
class PerceptionSystem
{
public:
    /// Returns true if line of sight from `from` to `to` is unobstructed.
    using LineOfSightCallback = std::function<bool(const Mathematics::Vector3& from, const Mathematics::Vector3& to)>;
    /// Returns acoustic transmission multiplier in [0, 1] between `from` and `to` (1 = open air, 0 = blocked).
    using SoundDampingCallback = std::function<float32(const Mathematics::Vector3& from, const Mathematics::Vector3& to)>;

    void SetLineOfSightCallback(LineOfSightCallback callback);
    void SetSoundDampingCallback(SoundDampingCallback callback);

    /// Queues a sound event to be evaluated during the next Update call.
    void EmitSound(const SoundStimulus& stimulus);
    void ClearPendingSounds();

    void ClearState(uint64 agentId);
    void ClearAll();

    /// Advances sight and hearing perception for all agents and clears queued sound stimuli.
    void Update(std::span<const PerceptionAgent> agents,
                std::span<const PerceptionTarget> targets,
                float32 dt);

    const AgentAwarenessState* GetAgentState(uint64 agentId) const;
    AwarenessLevel GetAwarenessLevel(uint64 agentId) const;
    float32 GetAwarenessValue(uint64 agentId) const;

    /// Evaluates sight strength in [0, 1] accounting for range, primary/peripheral cone falloff, visibility, and LOS.
    static float32 EvaluateSight(const PerceptionAgent& agent,
                                 const PerceptionTarget& target,
                                 const LineOfSightCallback& losCallback = {});

    /// Evaluates attenuated hearing strength accounting for radius, hearing range, loudness, and wall damping.
    static float32 EvaluateSound(const PerceptionAgent& agent,
                                 const SoundStimulus& stimulus,
                                 const SoundDampingCallback& dampingCallback = {});

    static AwarenessLevel ClassifyAwareness(float32 awareness, const PerceptionConfig& config);

private:
    LineOfSightCallback m_LineOfSightCallback;
    SoundDampingCallback m_SoundDampingCallback;
    std::vector<SoundStimulus> m_PendingSounds;
    FlatMap<uint64, AgentAwarenessState> m_AgentStates;
};

} // namespace GameEngine::AI
