#include "AIECS/Systems/AiPerceptionSystem.h"

#include "AIECS/Components/AiClock.h"
#include "AIECS/Components/AiGroup.h"
#include "AIECS/Components/AiPerceptionComponent.h"
#include "AiGroup/AiGroupStore.h"
#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/WorldPosition.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <mutex>

namespace GameEngine::AIECS
{
namespace
{

constexpr float32 kEpsilonSq = 1.0e-6f;

struct WorldSoundQueues
{
    std::mutex Mutex;
    FlatMap<uint64, std::vector<AI::SoundStimulus>> Queues;
};

WorldSoundQueues& GetWorldSoundQueues()
{
    static WorldSoundQueues queues;
    return queues;
}

void DrainWorldSounds(uint64 worldId, std::vector<AI::SoundStimulus>& out)
{
    out.clear();
    WorldSoundQueues& worldQueues = GetWorldSoundQueues();
    std::lock_guard<std::mutex> lock(worldQueues.Mutex);
    std::vector<AI::SoundStimulus>* found = worldQueues.Queues.Find(worldId);
    if (found == nullptr || found->empty())
        return;
    out.swap(*found);
}

Mathematics::Vector3 ResolveForward(const Components::AiPerceptionComponent& perception,
                                    const Components::WorldTransform& transform)
{
    if (perception.ForwardOverride.LengthSquared() > kEpsilonSq)
        return perception.ForwardOverride.Normalize();
    const Mathematics::Vector3 basisForward(transform.Basis[2]);
    return basisForward.NormalizeOr({0.0f, 0.0f, 1.0f});
}

void RecordGroupMemory(ECS::World& world,
                       ECS::EntityHandle observer,
                       const Components::AiPerceptionComponent& perception,
                       const AI::AgentAwarenessState& state,
                       uint32 tick)
{
    if (!perception.MemoryGroup.IsValid())
        return;
    if (!state.HasLineOfSight && !state.HeardStimulusThisStep)
        return;
    auto* aiGroup = world.GetComponentForWrite<Components::AiGroup>(perception.MemoryGroup);
    if (aiGroup == nullptr)
        return;

    const AiGroupStore::WorldHold hold(world.GetWorldId());
    AiGroupStore& store = hold.GetStore();
    AiGroupStore::Group* group = store.Find(perception.MemoryGroup, aiGroup->Knowledge);
    if (group == nullptr)
    {
        aiGroup->Knowledge = store.Create(perception.MemoryGroup);
        group = store.Find(perception.MemoryGroup, aiGroup->Knowledge);
        if (group == nullptr)
            return;
        group->Records.Capacity = aiGroup->RecordCapacity;
        group->Records.ForgetTicks = aiGroup->ForgetTicks;
        group->Records.ClearOnSight = aiGroup->ClearOnSight;
    }

    const bool sightDominant = state.LastSightStrength >= state.LastHearingStrength && state.HasLineOfSight;
    AI::RecordStore::Sighting sighting;
    sighting.Subject = state.LastStimulusSourceId;
    sighting.Owner = observer.Bits();
    sighting.Kind = sightDominant ? perception.SightRecordKind : perception.HearingRecordKind;
    sighting.Position = Mathematics::WorldPosition::FromVector3(state.LastKnownPosition);
    sighting.Strength = std::max(state.LastSightStrength, state.LastHearingStrength);
    group->Records.Observe(sighting, tick);
}

} // namespace

void AiPerceptionSystem::SetLineOfSightCallback(AI::PerceptionSystem::LineOfSightCallback callback)
{
    m_Perception.SetLineOfSightCallback(std::move(callback));
}

void AiPerceptionSystem::SetSoundDampingCallback(AI::PerceptionSystem::SoundDampingCallback callback)
{
    m_Perception.SetSoundDampingCallback(std::move(callback));
}

void AiPerceptionSystem::EmitSound(const AI::SoundStimulus& stimulus)
{
    m_Perception.EmitSound(stimulus);
}

void AiPerceptionSystem::EmitSound(ECS::EntityHandle source,
                                   uint32 team,
                                   const Mathematics::Vector3& position,
                                   float32 radius,
                                   float32 loudness)
{
    AI::SoundStimulus stimulus;
    stimulus.SourceId = source.Bits();
    stimulus.Team = team;
    stimulus.Position = position;
    stimulus.Radius = radius;
    stimulus.Loudness = loudness;
    m_Perception.EmitSound(stimulus);
}

void AiPerceptionSystem::ClearPendingSounds()
{
    m_Perception.ClearPendingSounds();
}

void AiPerceptionSystem::EmitWorldSound(const ECS::World& world, const AI::SoundStimulus& stimulus)
{
    WorldSoundQueues& worldQueues = GetWorldSoundQueues();
    std::lock_guard<std::mutex> lock(worldQueues.Mutex);
    worldQueues.Queues.GetOrInsert(world.GetWorldId()).push_back(stimulus);
}

void AiPerceptionSystem::ClearWorldSounds(uint64 worldId)
{
    WorldSoundQueues& worldQueues = GetWorldSoundQueues();
    std::lock_guard<std::mutex> lock(worldQueues.Mutex);
    worldQueues.Queues.Erase(worldId);
}

void AiPerceptionSystem::ClearState(ECS::EntityHandle entity)
{
    m_Perception.ClearState(entity.Bits());
}

void AiPerceptionSystem::ClearAll()
{
    m_Perception.ClearAll();
    m_KnownObserverIds.clear();
}

const AI::AgentAwarenessState* AiPerceptionSystem::GetAgentState(ECS::EntityHandle entity) const
{
    return m_Perception.GetAgentState(entity.Bits());
}

void AiPerceptionSystem::Update(ECS::World& world, float32 deltaTime)
{
    m_Agents.clear();
    m_Targets.clear();
    m_ObserverEntities.clear();
    m_ActiveObserverIds.clear();

    std::vector<ECS::EntityHandle> entities;
    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::AiPerceptionComponent>>().Each(
        [&entities](ECS::EntityHandle entity,
                    const Components::WorldTransform&,
                    const Components::AiPerceptionComponent&) { entities.push_back(entity); });

    // Forward any world-queued sounds into the perception system before returning if no observers exist.
    std::vector<AI::SoundStimulus> worldSounds;
    DrainWorldSounds(world.GetWorldId(), worldSounds);
    for (const AI::SoundStimulus& sound : worldSounds)
        m_Perception.EmitSound(sound);

    if (entities.empty())
    {
        for (uint64 id : m_KnownObserverIds)
            m_Perception.ClearState(id);
        m_KnownObserverIds.clear();
        m_Perception.ClearPendingSounds();
        return;
    }

    std::sort(entities.begin(), entities.end());

    const Mathematics::WorldPosition worldOrigin;
    for (ECS::EntityHandle entity : entities)
    {
        const auto* transform = world.GetComponent<Components::WorldTransform>(entity);
        const auto* perception = world.GetComponent<Components::AiPerceptionComponent>(entity);
        if (transform == nullptr || perception == nullptr)
            continue;

        const Mathematics::Vector3 position = (transform->Position - worldOrigin) +
                                              Mathematics::Vector3(0.0f, perception->EyeHeightOffset, 0.0f);
        const uint64 entityId = entity.Bits();

        if (perception->IsObserver)
        {
            AI::PerceptionAgent agent;
            agent.Id = entityId;
            agent.Position = position;
            agent.Forward = ResolveForward(*perception, *transform);
            agent.Team = perception->Team;
            agent.Config = perception->Config;
            m_Agents.push_back(agent);
            m_ObserverEntities.push_back(entity);
            m_ActiveObserverIds.push_back(entityId);
        }

        if (perception->IsDetectable)
        {
            AI::PerceptionTarget target;
            target.Id = entityId;
            target.Position = position;
            target.Team = perception->Team;
            target.Visibility = perception->Visibility;
            m_Targets.push_back(target);
        }
    }

    // Prune awareness state for observers destroyed or turned off since the previous update.
    for (uint64 previousId : m_KnownObserverIds)
    {
        if (!std::binary_search(m_ActiveObserverIds.begin(), m_ActiveObserverIds.end(), previousId))
            m_Perception.ClearState(previousId);
    }
    m_KnownObserverIds = m_ActiveObserverIds;

    m_Perception.Update(m_Agents, m_Targets, deltaTime);

    const Components::AiClock* clock = world.GetSingleton<Components::AiClock>();
    const uint32 tick = (clock != nullptr) ? clock->Tick : 0u;

    for (ECS::EntityHandle observer : m_ObserverEntities)
    {
        const AI::AgentAwarenessState* state = m_Perception.GetAgentState(observer.Bits());
        auto* perception = world.GetComponentForWrite<Components::AiPerceptionComponent>(observer);
        if (state == nullptr || perception == nullptr)
            continue;

        perception->Level = state->Level;
        perception->Awareness = state->Awareness;
        perception->TimeSinceLastStimulus = state->TimeSinceLastStimulus;
        perception->LastSightStrength = state->LastSightStrength;
        perception->LastHearingStrength = state->LastHearingStrength;
        perception->LastStimulusSource = ECS::EntityHandle::FromBits(state->LastStimulusSourceId);
        perception->LastKnownPosition = state->LastKnownPosition;
        perception->HasLineOfSight = state->HasLineOfSight;
        perception->HeardStimulusThisStep = state->HeardStimulusThisStep;

        if (perception->MemoryGroup.IsValid())
        {
            const Components::AiPerceptionComponent snapshot = *perception;
            RecordGroupMemory(world, observer, snapshot, *state, tick);
        }
    }
}

} // namespace GameEngine::AIECS
