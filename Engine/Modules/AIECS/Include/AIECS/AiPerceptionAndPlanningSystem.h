#pragma once

#include "AI/ActionPlanners.h"
#include "AI/PerceptionSystem.h"
#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace GameEngine::AIECS
{

/// Per-entity perception role and tuning stored by AiPerceptionAndPlanningSystem.
struct PerceptionEntityProfile
{
    uint32 Team = 0u;
    float32 Visibility = 1.0f;
    bool IsSensor = false;
    bool IsTarget = true;
    AI::PerceptionConfig Config{};
};

/// ECS system wrapping AI::PerceptionSystem over WorldTransform entities and exposing
/// sight/hearing stimulus reporting, visibility queries, and GOAP/HTN planning helpers.
class AiPerceptionAndPlanningSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "AiPerceptionAndPlanningSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    /// Configures an entity as an active perception sensor (and optionally a target).
    void SetSensorConfig(ECS::World& world,
                         ECS::EntityHandle entity,
                         const AI::PerceptionConfig& config,
                         uint32 team = 0u,
                         bool alsoTarget = true,
                         float32 visibility = 1.0f);

    /// Configures team and stealth/exposure visibility for a perceivable target entity.
    void SetTargetProfile(ECS::World& world,
                          ECS::EntityHandle entity,
                          uint32 team = 1u,
                          float32 visibility = 1.0f);

    /// Removes stored profile, awareness state, and visibility records for an entity in `world`.
    void ClearEntity(ECS::World& world, ECS::EntityHandle entity);

    /// Drops all cached perception state for the specified world ID.
    void ClearWorld(uint64 worldId);

    void SetLineOfSightCallback(ECS::World& world, AI::PerceptionSystem::LineOfSightCallback callback);
    void SetSoundDampingCallback(ECS::World& world, AI::PerceptionSystem::SoundDampingCallback callback);

    /// Queues a sound stimulus to be evaluated on the next Update() of `world`.
    void ReportNoiseEvent(ECS::World& world, const AI::SoundStimulus& stimulus);

    /// Convenience overload constructing a SoundStimulus from an ECS entity and position.
    void ReportNoiseEvent(ECS::World& world,
                          ECS::EntityHandle source,
                          const Mathematics::Vector3& position,
                          float32 radius = 12.0f,
                          float32 loudness = 1.0f,
                          uint32 team = 1u);

    /// Returns the latest awareness state recorded for `entity`, or nullptr if unknown.
    const AI::AgentAwarenessState* GetAgentAwareness(const ECS::World& world, ECS::EntityHandle entity) const;

    /// Appends every target entity currently visible to `observer` into `outVisible`.
    std::size_t QueryVisibleEntities(const ECS::World& world,
                                     ECS::EntityHandle observer,
                                     std::vector<ECS::EntityHandle>& outVisible) const;

    /// Returns every target entity currently visible to `observer`.
    std::vector<ECS::EntityHandle> QueryVisibleEntities(const ECS::World& world, ECS::EntityHandle observer) const;

    /// Evaluates a GOAP plan using AI::GoapPlanner.
    static AI::GoapPlanResult EvaluateGoapPlan(const AI::GoapWorldState& startState,
                                               const AI::GoapWorldState& goalState,
                                               std::span<const AI::GoapAction> actions,
                                               uint32 maxExpansions = 1024u,
                                               AI::GoapSearchMode mode = AI::GoapSearchMode::Forward);

    /// Evaluates an HTN plan using AI::HtnPlanner.
    static AI::HtnPlanResult EvaluateHtnPlan(const AI::HtnDomain& domain,
                                             const AI::HtnWorldState& initialState,
                                             uint32 rootCompoundIndex,
                                             uint32 maxDepth = 32u,
                                             uint32 maxSteps = 4096u);

private:
    struct WorldSensorState
    {
        AI::PerceptionSystem Perception;
        AI::PerceptionSystem::LineOfSightCallback LineOfSightCallback;
        std::unordered_map<uint64, PerceptionEntityProfile> Profiles;
        FlatMap<uint64, std::vector<ECS::EntityHandle>> VisibleByObserver;
        std::vector<AI::PerceptionAgent> AgentsScratch;
        std::vector<AI::PerceptionTarget> TargetsScratch;
    };

    WorldSensorState& GetOrCreateWorldState(uint64 worldId);
    const WorldSensorState* FindWorldState(uint64 worldId) const;

    std::unordered_map<uint64, WorldSensorState> m_WorldStates;
};

} // namespace GameEngine::AIECS
