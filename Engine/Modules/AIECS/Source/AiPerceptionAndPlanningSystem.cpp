#include "AIECS/AiPerceptionAndPlanningSystem.h"

#include "AIECS/Components/AiAgent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"

#include <utility>

namespace GameEngine::AIECS
{

namespace
{

constexpr Mathematics::Vector3 kDefaultForward{0.0f, 0.0f, 1.0f};

void ResolveEntityPose(const ECS::World& world,
                       ECS::EntityHandle entity,
                       const Components::WorldTransform& worldTransform,
                       Mathematics::Vector3& outPosition,
                       Mathematics::Vector3& outForward)
{
    const Components::Transform* localTransform = world.GetComponent<Components::Transform>(entity);
    if (worldTransform.HoldsPose(localTransform != nullptr))
    {
        outPosition = worldTransform.Position - Mathematics::WorldPosition{};
        outForward = Mathematics::Vector3(worldTransform.Basis[2]).NormalizeOr(kDefaultForward);
        return;
    }

    outPosition = localTransform->Position - Mathematics::WorldPosition{};
    outForward = Mathematics::Vector3(localTransform->Basis[2]).NormalizeOr(kDefaultForward);
}

} // namespace

AiPerceptionAndPlanningSystem::WorldSensorState& AiPerceptionAndPlanningSystem::GetOrCreateWorldState(uint64 worldId)
{
    return m_WorldStates[worldId];
}

const AiPerceptionAndPlanningSystem::WorldSensorState* AiPerceptionAndPlanningSystem::FindWorldState(uint64 worldId) const
{
    const auto it = m_WorldStates.find(worldId);
    return it != m_WorldStates.end() ? &it->second : nullptr;
}

bool AiPerceptionAndPlanningSystem::HasScheduledWork(ECS::World& world)
{
    if (const WorldSensorState* state = FindWorldState(world.GetWorldId());
        state != nullptr && !state->Profiles.empty())
    {
        return true;
    }
    return world.Query<ECS::Read<Components::AiAgent>>().Count() != 0u;
}

void AiPerceptionAndPlanningSystem::Update(ECS::World& world, float32 deltaTime)
{
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    state.AgentsScratch.clear();
    state.TargetsScratch.clear();
    state.VisibleByObserver.Clear();

    world.Query<ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::WorldTransform& worldTransform)
        {
            const uint64 entityBits = entity.Bits();

            Mathematics::Vector3 position{};
            Mathematics::Vector3 forward = kDefaultForward;
            ResolveEntityPose(world, entity, worldTransform, position, forward);

            const auto profileIt = state.Profiles.find(entityBits);
            const bool hasAiAgent = world.HasComponent<Components::AiAgent>(entity);

            if (profileIt != state.Profiles.end())
            {
                const PerceptionEntityProfile& profile = profileIt->second;
                if (profile.IsSensor || hasAiAgent)
                {
                    AI::PerceptionAgent sensor;
                    sensor.Id = entityBits;
                    sensor.Position = position;
                    sensor.Forward = forward;
                    sensor.Team = profile.Team;
                    sensor.Config = profile.Config;
                    state.AgentsScratch.push_back(sensor);
                }
                if (profile.IsTarget)
                {
                    AI::PerceptionTarget target;
                    target.Id = entityBits;
                    target.Position = position;
                    target.Team = profile.Team;
                    target.Visibility = profile.Visibility;
                    state.TargetsScratch.push_back(target);
                }
                return;
            }

            if (hasAiAgent)
            {
                AI::PerceptionAgent sensor;
                sensor.Id = entityBits;
                sensor.Position = position;
                sensor.Forward = forward;
                sensor.Team = 0u;
                state.AgentsScratch.push_back(sensor);
            }

            AI::PerceptionTarget target;
            target.Id = entityBits;
            target.Position = position;
            target.Team = hasAiAgent ? 0u : 1u;
            target.Visibility = 1.0f;
            state.TargetsScratch.push_back(target);
        });

    for (auto it = state.Profiles.begin(); it != state.Profiles.end();)
    {
        const uint64 entityBits = it->first;
        const ECS::EntityHandle handle = ECS::EntityHandle::FromBits(entityBits);
        if (!world.IsValid(handle))
        {
            state.Perception.ClearState(entityBits);
            it = state.Profiles.erase(it);
        }
        else
        {
            ++it;
        }
    }

    state.Perception.Update(state.AgentsScratch, state.TargetsScratch, deltaTime);

    for (const AI::PerceptionAgent& agent : state.AgentsScratch)
    {
        std::vector<ECS::EntityHandle>& visible = state.VisibleByObserver.GetOrInsert(agent.Id);
        visible.clear();
        for (const AI::PerceptionTarget& target : state.TargetsScratch)
        {
            if (target.Id == agent.Id)
            {
                continue;
            }
            if (agent.Config.IgnoreSameTeam && agent.Team == target.Team)
            {
                continue;
            }
            const float32 strength = AI::PerceptionSystem::EvaluateSight(agent, target, state.LineOfSightCallback);
            if (strength > 0.0f)
            {
                visible.push_back(ECS::EntityHandle::FromBits(target.Id));
            }
        }
    }
}

void AiPerceptionAndPlanningSystem::SetSensorConfig(ECS::World& world,
                                                    ECS::EntityHandle entity,
                                                    const AI::PerceptionConfig& config,
                                                    uint32 team,
                                                    bool alsoTarget,
                                                    float32 visibility)
{
    if (!entity.IsValid())
    {
        return;
    }
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    PerceptionEntityProfile profile;
    profile.Team = team;
    profile.Visibility = visibility;
    profile.IsSensor = true;
    profile.IsTarget = alsoTarget;
    profile.Config = config;
    state.Profiles[entity.Bits()] = profile;
}

void AiPerceptionAndPlanningSystem::SetTargetProfile(ECS::World& world,
                                                     ECS::EntityHandle entity,
                                                     uint32 team,
                                                     float32 visibility)
{
    if (!entity.IsValid())
    {
        return;
    }
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    PerceptionEntityProfile& profile = state.Profiles[entity.Bits()];
    profile.Team = team;
    profile.Visibility = visibility;
    profile.IsTarget = true;
}

void AiPerceptionAndPlanningSystem::ClearEntity(ECS::World& world, ECS::EntityHandle entity)
{
    WorldSensorState* state = nullptr;
    const auto it = m_WorldStates.find(world.GetWorldId());
    if (it == m_WorldStates.end())
    {
        return;
    }
    state = &it->second;
    const uint64 bits = entity.Bits();
    state->Profiles.erase(bits);
    state->VisibleByObserver.Erase(bits);
    state->Perception.ClearState(bits);
}

void AiPerceptionAndPlanningSystem::ClearWorld(uint64 worldId)
{
    m_WorldStates.erase(worldId);
}

void AiPerceptionAndPlanningSystem::SetLineOfSightCallback(ECS::World& world,
                                                           AI::PerceptionSystem::LineOfSightCallback callback)
{
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    state.LineOfSightCallback = callback;
    state.Perception.SetLineOfSightCallback(std::move(callback));
}

void AiPerceptionAndPlanningSystem::SetSoundDampingCallback(ECS::World& world,
                                                            AI::PerceptionSystem::SoundDampingCallback callback)
{
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    state.Perception.SetSoundDampingCallback(std::move(callback));
}

void AiPerceptionAndPlanningSystem::ReportNoiseEvent(ECS::World& world, const AI::SoundStimulus& stimulus)
{
    WorldSensorState& state = GetOrCreateWorldState(world.GetWorldId());
    state.Perception.EmitSound(stimulus);
}

void AiPerceptionAndPlanningSystem::ReportNoiseEvent(ECS::World& world,
                                                     ECS::EntityHandle source,
                                                     const Mathematics::Vector3& position,
                                                     float32 radius,
                                                     float32 loudness,
                                                     uint32 team)
{
    AI::SoundStimulus stimulus;
    stimulus.SourceId = source.Bits();
    stimulus.Team = team;
    stimulus.Position = position;
    stimulus.Radius = radius;
    stimulus.Loudness = loudness;
    ReportNoiseEvent(world, stimulus);
}

const AI::AgentAwarenessState* AiPerceptionAndPlanningSystem::GetAgentAwareness(const ECS::World& world,
                                                                                ECS::EntityHandle entity) const
{
    const WorldSensorState* state = FindWorldState(world.GetWorldId());
    if (state == nullptr)
    {
        return nullptr;
    }
    return state->Perception.GetAgentState(entity.Bits());
}

std::size_t AiPerceptionAndPlanningSystem::QueryVisibleEntities(const ECS::World& world,
                                                                ECS::EntityHandle observer,
                                                                std::vector<ECS::EntityHandle>& outVisible) const
{
    outVisible.clear();
    const WorldSensorState* state = FindWorldState(world.GetWorldId());
    if (state == nullptr)
    {
        return 0u;
    }
    const std::vector<ECS::EntityHandle>* found = state->VisibleByObserver.Find(observer.Bits());
    if (found == nullptr)
    {
        return 0u;
    }
    outVisible.assign(found->begin(), found->end());
    return outVisible.size();
}

std::vector<ECS::EntityHandle> AiPerceptionAndPlanningSystem::QueryVisibleEntities(const ECS::World& world,
                                                                                   ECS::EntityHandle observer) const
{
    std::vector<ECS::EntityHandle> visible;
    QueryVisibleEntities(world, observer, visible);
    return visible;
}

AI::GoapPlanResult AiPerceptionAndPlanningSystem::EvaluateGoapPlan(const AI::GoapWorldState& startState,
                                                                   const AI::GoapWorldState& goalState,
                                                                   std::span<const AI::GoapAction> actions,
                                                                   uint32 maxExpansions,
                                                                   AI::GoapSearchMode mode)
{
    return AI::GoapPlanner::Plan(startState, goalState, actions, maxExpansions, mode);
}

AI::HtnPlanResult AiPerceptionAndPlanningSystem::EvaluateHtnPlan(const AI::HtnDomain& domain,
                                                                 const AI::HtnWorldState& initialState,
                                                                 uint32 rootCompoundIndex,
                                                                 uint32 maxDepth,
                                                                 uint32 maxSteps)
{
    return AI::HtnPlanner::Plan(domain, initialState, rootCompoundIndex, maxDepth, maxSteps);
}

} // namespace GameEngine::AIECS
