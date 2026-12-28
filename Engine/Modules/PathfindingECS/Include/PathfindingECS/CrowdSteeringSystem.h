#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Pathfinding/FlowField.h"
#include "Pathfinding/OrcaCrowdSolver.h"
#include "Types/Types.h"

#include <cstddef>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

namespace GameEngine::PathfindingECS
{

/// ECS system that gathers NavigationAgent + WorldTransform entities, samples an optional active
/// FlowField for preferred velocities, solves collision-free velocities via OrcaCrowdSolver, and
/// exposes the computed steering vectors for movement consumers.
class CrowdSteeringSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "CrowdSteeringSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    /// Sets the default active flow field used when no per-world override is set.
    void SetActiveFlowField(std::shared_ptr<const Pathfinding::FlowField> flowField);
    /// Sets the active flow field for a specific world.
    void SetActiveFlowField(ECS::World& world, std::shared_ptr<const Pathfinding::FlowField> flowField);

    void ClearActiveFlowField();
    void ClearActiveFlowField(ECS::World& world);

    const Pathfinding::FlowField* GetActiveFlowField() const { return m_DefaultFlowField.get(); }
    const Pathfinding::FlowField* GetActiveFlowField(const ECS::World& world) const;

    void SetStaticObstacles(std::span<const Pathfinding::OrcaObstacleSegment> obstacles);
    void ClearStaticObstacles();

    /// Returns the last computed steering velocity for `entity` in `world`, or zero if absent.
    Mathematics::Vector3 GetSteeringVelocity(const ECS::World& world, ECS::EntityHandle entity) const;
    /// Returns the last computed steering velocity for `entity` from the most recently updated world.
    Mathematics::Vector3 GetSteeringVelocity(ECS::EntityHandle entity) const;

    bool TryGetSteeringVelocity(const ECS::World& world,
                                ECS::EntityHandle entity,
                                Mathematics::Vector3& outVelocity) const;

    std::size_t GetActiveAgentCount(const ECS::World& world) const;
    std::size_t GetActiveAgentCount() const;

    void ClearWorld(uint64 worldId);

private:
    struct WorldCrowdState
    {
        std::shared_ptr<const Pathfinding::FlowField> FlowField;
        bool HasFlowFieldOverride = false;
        std::vector<Pathfinding::OrcaAgent> AgentsScratch;
        std::vector<Mathematics::Vector3> VelocitiesScratch;
        std::unordered_map<uint64, Mathematics::Vector3> SteeringVelocities;
    };

    WorldCrowdState& GetOrCreateWorldState(uint64 worldId);
    const WorldCrowdState* FindWorldState(uint64 worldId) const;

    std::shared_ptr<const Pathfinding::FlowField> m_DefaultFlowField;
    std::vector<Pathfinding::OrcaObstacleSegment> m_StaticObstacles;
    std::unordered_map<uint64, WorldCrowdState> m_WorldStates;
    uint64 m_LastWorldId = 0u;
};

} // namespace GameEngine::PathfindingECS
