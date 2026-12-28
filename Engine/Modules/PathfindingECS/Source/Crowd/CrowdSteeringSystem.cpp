#include "PathfindingECS/Crowd/CrowdSteeringSystem.h"

#include "Components/Navigation/NavigationAgent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "PathfindingECS/Components/NavigationAgentState.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::PathfindingECS
{

namespace
{

Mathematics::Vector3 ResolveAgentPosition(const ECS::World& world,
                                          ECS::EntityHandle entity,
                                          const Components::WorldTransform& worldTransform)
{
    const Components::Transform* localTransform = world.GetComponent<Components::Transform>(entity);
    if (worldTransform.HoldsPose(localTransform != nullptr))
    {
        return worldTransform.Position - Mathematics::WorldPosition{};
    }
    return localTransform->Position - Mathematics::WorldPosition{};
}

Mathematics::Vector3 ComputePreferredVelocity(const Components::NavigationAgent& agent,
                                              const Components::NavigationAgentState& state,
                                              const Mathematics::Vector3& position,
                                              const Pathfinding::FlowField* flowField)
{
    const float32 maxSpeed = std::max(agent.Speed, 0.0f);
    if (maxSpeed <= 0.0f)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    if (flowField != nullptr)
    {
        const Mathematics::Vector3 dir = flowField->SampleDirection3D(position);
        if (dir.LengthSquared() > 1e-6f)
        {
            return dir.Normalize() * maxSpeed;
        }
    }

    if (state.HasDestination)
    {
        const Mathematics::Vector3 toDest{
            static_cast<float>(state.Destination.X - static_cast<double>(position.x)),
            static_cast<float>(state.Destination.Y - static_cast<double>(position.y)),
            static_cast<float>(state.Destination.Z - static_cast<double>(position.z))};
        const Mathematics::Vector3 toDestXZ{toDest.x, 0.0f, toDest.z};
        const float32 distSq = toDestXZ.LengthSquared();
        const float32 stopDist = std::max(agent.StoppingDistance, 0.0f);
        if (distSq > stopDist * stopDist && distSq > 1e-6f)
        {
            return toDestXZ * (maxSpeed / std::sqrt(distSq));
        }
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const Mathematics::Vector3 velXZ{state.Velocity.x, 0.0f, state.Velocity.z};
    const float32 velLenSq = velXZ.LengthSquared();
    if (velLenSq > maxSpeed * maxSpeed && velLenSq > 1e-6f)
    {
        return velXZ * (maxSpeed / std::sqrt(velLenSq));
    }
    return velXZ;
}

} // namespace

CrowdSteeringSystem::WorldCrowdState& CrowdSteeringSystem::GetOrCreateWorldState(uint64 worldId)
{
    return m_WorldStates.GetOrInsert(worldId);
}

const CrowdSteeringSystem::WorldCrowdState* CrowdSteeringSystem::FindWorldState(uint64 worldId) const
{
    return m_WorldStates.Find(worldId);
}

void CrowdSteeringSystem::Update(ECS::World& world, float32 deltaTime)
{
    const uint64 worldId = world.GetWorldId();
    m_LastWorldId = worldId;
    WorldCrowdState& crowd = GetOrCreateWorldState(worldId);
    crowd.AgentsScratch.clear();
    crowd.VelocitiesScratch.clear();
    crowd.SteeringVelocities.Clear();

    const Pathfinding::FlowField* activeFlowField =
        crowd.HasFlowFieldOverride ? crowd.FlowField.get() : m_DefaultFlowField.get();

    world.Query<ECS::Read<Components::NavigationAgent>,
                ECS::Read<Components::NavigationAgentState>,
                ECS::Read<Components::WorldTransform>>()
        .Each(
            [&](ECS::EntityHandle entity,
                const Components::NavigationAgent& agent,
                const Components::NavigationAgentState& agentState,
                const Components::WorldTransform& worldTransform)
            {
                const Mathematics::Vector3 position = ResolveAgentPosition(world, entity, worldTransform);

                Pathfinding::OrcaAgent orcaAgent;
                orcaAgent.Id = entity.Bits();
                orcaAgent.Position = position;
                orcaAgent.Velocity = agentState.Velocity;
                orcaAgent.PreferredVelocity =
                    ComputePreferredVelocity(agent, agentState, position, activeFlowField);
                orcaAgent.Radius = std::max(agent.Radius, 0.05f);
                orcaAgent.MaxSpeed = std::max(agent.Speed, 0.0f);
                orcaAgent.MaxAcceleration = agent.Acceleration;
                crowd.AgentsScratch.push_back(orcaAgent);
            });

    if (crowd.AgentsScratch.empty())
    {
        return;
    }

    Pathfinding::OrcaCrowdSolver::ComputeVelocities(
        crowd.AgentsScratch,
        m_StaticObstacles,
        deltaTime,
        crowd.VelocitiesScratch);

    const std::size_t count = std::min(crowd.AgentsScratch.size(), crowd.VelocitiesScratch.size());
    for (std::size_t i = 0u; i < count; ++i)
    {
        crowd.SteeringVelocities.InsertOrAssign(crowd.AgentsScratch[i].Id, crowd.VelocitiesScratch[i]);
    }
}

void CrowdSteeringSystem::SetActiveFlowField(std::shared_ptr<const Pathfinding::FlowField> flowField)
{
    m_DefaultFlowField = std::move(flowField);
}

void CrowdSteeringSystem::SetActiveFlowField(ECS::World& world,
                                             std::shared_ptr<const Pathfinding::FlowField> flowField)
{
    WorldCrowdState& crowd = GetOrCreateWorldState(world.GetWorldId());
    crowd.FlowField = std::move(flowField);
    crowd.HasFlowFieldOverride = true;
}

void CrowdSteeringSystem::ClearActiveFlowField()
{
    m_DefaultFlowField.reset();
}

void CrowdSteeringSystem::ClearActiveFlowField(ECS::World& world)
{
    WorldCrowdState* crowd = m_WorldStates.Find(world.GetWorldId());
    if (crowd == nullptr)
    {
        return;
    }
    crowd->FlowField.reset();
    crowd->HasFlowFieldOverride = false;
}

const Pathfinding::FlowField* CrowdSteeringSystem::GetActiveFlowField(const ECS::World& world) const
{
    const WorldCrowdState* crowd = FindWorldState(world.GetWorldId());
    if (crowd != nullptr && crowd->HasFlowFieldOverride)
    {
        return crowd->FlowField.get();
    }
    return m_DefaultFlowField.get();
}

void CrowdSteeringSystem::SetStaticObstacles(std::span<const Pathfinding::OrcaObstacleSegment> obstacles)
{
    m_StaticObstacles.assign(obstacles.begin(), obstacles.end());
}

void CrowdSteeringSystem::ClearStaticObstacles()
{
    m_StaticObstacles.clear();
}

Mathematics::Vector3 CrowdSteeringSystem::GetSteeringVelocity(const ECS::World& world,
                                                              ECS::EntityHandle entity) const
{
    Mathematics::Vector3 velocity{};
    TryGetSteeringVelocity(world, entity, velocity);
    return velocity;
}

Mathematics::Vector3 CrowdSteeringSystem::GetSteeringVelocity(ECS::EntityHandle entity) const
{
    const WorldCrowdState* crowd = FindWorldState(m_LastWorldId);
    if (crowd == nullptr)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }
    const Mathematics::Vector3* found = crowd->SteeringVelocities.Find(entity.Bits());
    return found != nullptr ? *found : Mathematics::Vector3{0.0f, 0.0f, 0.0f};
}

bool CrowdSteeringSystem::TryGetSteeringVelocity(const ECS::World& world,
                                                 ECS::EntityHandle entity,
                                                 Mathematics::Vector3& outVelocity) const
{
    const WorldCrowdState* crowd = FindWorldState(world.GetWorldId());
    if (crowd == nullptr)
    {
        outVelocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
        return false;
    }
    const Mathematics::Vector3* found = crowd->SteeringVelocities.Find(entity.Bits());
    if (found == nullptr)
    {
        outVelocity = Mathematics::Vector3{0.0f, 0.0f, 0.0f};
        return false;
    }
    outVelocity = *found;
    return true;
}

std::size_t CrowdSteeringSystem::GetActiveAgentCount(const ECS::World& world) const
{
    const WorldCrowdState* crowd = FindWorldState(world.GetWorldId());
    return crowd != nullptr ? crowd->SteeringVelocities.Size() : 0u;
}

std::size_t CrowdSteeringSystem::GetActiveAgentCount() const
{
    const WorldCrowdState* crowd = FindWorldState(m_LastWorldId);
    return crowd != nullptr ? crowd->SteeringVelocities.Size() : 0u;
}

void CrowdSteeringSystem::ClearWorld(uint64 worldId)
{
    m_WorldStates.Erase(worldId);
    if (m_LastWorldId == worldId)
    {
        m_LastWorldId = 0u;
    }
}

} // namespace GameEngine::PathfindingECS
