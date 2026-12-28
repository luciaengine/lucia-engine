#pragma once

#include "AI/PerceptionSystem.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::AIECS
{

/// Drives sight, hearing, awareness decay, and optional AiGroup RecordStore memory updates
/// for every entity holding Components::AiPerceptionComponent and Components::WorldTransform.
class AiPerceptionSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "AiPerceptionSystem"; }
    // Invokes user LOS/sound-damping callbacks and updates AiGroupStore records.
    bool RequiresExclusiveUpdate() const override { return true; }

    void SetLineOfSightCallback(AI::PerceptionSystem::LineOfSightCallback callback);
    void SetSoundDampingCallback(AI::PerceptionSystem::SoundDampingCallback callback);

    /// Queues a sound stimulus on this system instance for the next Update call.
    void EmitSound(const AI::SoundStimulus& stimulus);
    void EmitSound(ECS::EntityHandle source,
                   uint32 team,
                   const Mathematics::Vector3& position,
                   float32 radius,
                   float32 loudness = 1.0f);
    void ClearPendingSounds();

    /// Queues a sound stimulus in a world-keyed buffer drained by the next AiPerceptionSystem::Update for that world.
    static void EmitWorldSound(const ECS::World& world, const AI::SoundStimulus& stimulus);
    static void ClearWorldSounds(uint64 worldId);

    void ClearState(ECS::EntityHandle entity);
    void ClearAll();

    const AI::AgentAwarenessState* GetAgentState(ECS::EntityHandle entity) const;

private:
    AI::PerceptionSystem m_Perception;
    std::vector<AI::PerceptionAgent> m_Agents;
    std::vector<AI::PerceptionTarget> m_Targets;
    std::vector<ECS::EntityHandle> m_ObserverEntities;
    std::vector<uint64> m_ActiveObserverIds;
    std::vector<uint64> m_KnownObserverIds;
};

} // namespace GameEngine::AIECS
