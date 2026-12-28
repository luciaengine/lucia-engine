#pragma once

#include "AI/ActionPlanners.h"
#include "AIECS/Components/AiPlannerComponent.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <functional>
#include <span>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::AIECS
{

enum class AiPlannerActionStatus : uint8
{
    Running = 0,
    Succeeded = 1,
    Failed = 2,
};

using GoapActionExecutor = std::function<AiPlannerActionStatus(ECS::World& world,
                                                               ECS::EntityHandle entity,
                                                               AI::GoapWorldState& currentFlags,
                                                               float32 deltaTime)>;

using HtnPrimitiveExecutor = std::function<AiPlannerActionStatus(ECS::World& world,
                                                                 ECS::EntityHandle entity,
                                                                 AI::HtnWorldState& currentState,
                                                                 float32 deltaTime)>;

/// Executes GOAP and HTN planning, step execution, precondition checks, and replanning
/// for every entity holding Components::AiPlannerComponent.
class AiPlannerSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Simulation;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "AiPlannerSystem"; }
    // Action executors receive mutable World&, so no other system runs beside this one.
    bool RequiresExclusiveUpdate() const override { return true; }

    /// Registers a GOAP domain with optional per-action executors (aligned by action index).
    uint32 RegisterGoapDomain(std::vector<AI::GoapAction> actions,
                              std::vector<GoapActionExecutor> executors = {});
    bool UnregisterGoapDomain(uint32 domainId);

    /// Registers an HTN domain with optional per-primitive executors (aligned by primitive task index).
    uint32 RegisterHtnDomain(AI::HtnDomain domain,
                             std::vector<HtnPrimitiveExecutor> executors = {});
    bool UnregisterHtnDomain(uint32 domainId);

    void SetEntityCounter(ECS::EntityHandle entity, uint32 key, int32 value);
    int32 GetEntityCounter(ECS::EntityHandle entity, uint32 key, int32 defaultValue = 0) const;

    /// Explicitly completes the active plan step (useful when no executor callback is registered for it).
    bool AdvanceActiveStep(ECS::World& world, ECS::EntityHandle entity);
    /// Explicitly fails the active plan step, triggering replanning when AutoReplanOnFailure is enabled.
    bool FailActiveStep(ECS::World& world, ECS::EntityHandle entity);

    /// Returns the currently buffered action/primitive indices for `entity` (empty if none).
    std::span<const uint32> GetActivePlan(ECS::EntityHandle entity) const;
    void ClearEntityState(ECS::EntityHandle entity);
    void ClearAll();

private:
    struct GoapDomainEntry
    {
        std::vector<AI::GoapAction> Actions;
        std::vector<GoapActionExecutor> Executors;
    };

    struct HtnDomainEntry
    {
        AI::HtnDomain Domain;
        std::vector<HtnPrimitiveExecutor> Executors;
    };

    struct EntityPlanState
    {
        uint32 DomainId = Components::AiPlannerComponent::kNoDomain;
        Components::AiPlannerMode Mode = Components::AiPlannerMode::None;
        AI::GoapWorldState LastGoalFlags;
        std::vector<uint32> PlanSteps;
        FlatMap<uint32, int32> Counters;
    };

    bool ReplanEntity(Components::AiPlannerComponent& comp, EntityPlanState& state);
    void TickActiveStep(ECS::World& world,
                        ECS::EntityHandle entity,
                        Components::AiPlannerComponent& comp,
                        EntityPlanState& state,
                        float32 deltaTime);
    void ApplyCompletedStep(Components::AiPlannerComponent& comp, EntityPlanState& state, uint32 taskIndex);
    void HandleStepFailure(Components::AiPlannerComponent& comp, EntityPlanState& state);

    uint32 m_NextGoapDomainId = 1u;
    uint32 m_NextHtnDomainId = 1u;
    FlatMap<uint32, GoapDomainEntry> m_GoapDomains;
    FlatMap<uint32, HtnDomainEntry> m_HtnDomains;
    FlatMap<uint64, EntityPlanState> m_EntityStates;
    std::vector<ECS::EntityHandle> m_Entities;
};

} // namespace GameEngine::AIECS
