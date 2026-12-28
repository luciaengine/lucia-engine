#include "AIECS/Systems/AiPlannerSystem.h"

#include "ECS/Query.h"
#include "ECS/World.h"

#include <algorithm>
#include <utility>

namespace GameEngine::AIECS
{

uint32 AiPlannerSystem::RegisterGoapDomain(std::vector<AI::GoapAction> actions,
                                           std::vector<GoapActionExecutor> executors)
{
    const uint32 id = m_NextGoapDomainId++;
    GoapDomainEntry entry;
    entry.Actions = std::move(actions);
    entry.Executors = std::move(executors);
    m_GoapDomains.InsertOrAssign(id, std::move(entry));
    return id;
}

bool AiPlannerSystem::UnregisterGoapDomain(uint32 domainId)
{
    return m_GoapDomains.Erase(domainId);
}

uint32 AiPlannerSystem::RegisterHtnDomain(AI::HtnDomain domain, std::vector<HtnPrimitiveExecutor> executors)
{
    const uint32 id = m_NextHtnDomainId++;
    HtnDomainEntry entry;
    entry.Domain = std::move(domain);
    entry.Executors = std::move(executors);
    m_HtnDomains.InsertOrAssign(id, std::move(entry));
    return id;
}

bool AiPlannerSystem::UnregisterHtnDomain(uint32 domainId)
{
    return m_HtnDomains.Erase(domainId);
}

void AiPlannerSystem::SetEntityCounter(ECS::EntityHandle entity, uint32 key, int32 value)
{
    EntityPlanState& state = m_EntityStates.GetOrInsert(entity.Bits());
    state.Counters.InsertOrAssign(key, value);
}

int32 AiPlannerSystem::GetEntityCounter(ECS::EntityHandle entity, uint32 key, int32 defaultValue) const
{
    const EntityPlanState* state = m_EntityStates.Find(entity.Bits());
    if (state == nullptr)
        return defaultValue;
    const int32* found = state->Counters.Find(key);
    return (found != nullptr) ? *found : defaultValue;
}

std::span<const uint32> AiPlannerSystem::GetActivePlan(ECS::EntityHandle entity) const
{
    const EntityPlanState* state = m_EntityStates.Find(entity.Bits());
    if (state == nullptr)
        return {};
    return state->PlanSteps;
}

void AiPlannerSystem::ClearEntityState(ECS::EntityHandle entity)
{
    m_EntityStates.Erase(entity.Bits());
}

void AiPlannerSystem::ClearAll()
{
    m_GoapDomains.Clear();
    m_HtnDomains.Clear();
    m_EntityStates.Clear();
}

bool AiPlannerSystem::ReplanEntity(Components::AiPlannerComponent& comp, EntityPlanState& state)
{
    comp.ReplanRequested = false;
    comp.TimeSincePlanSeconds = 0.0f;
    comp.ActiveStepIndex = 0u;
    comp.ActiveTaskIndex = Components::AiPlannerComponent::kNoTask;
    comp.PlanLength = 0u;
    comp.TotalPlanCost = 0.0f;
    state.PlanSteps.clear();
    state.DomainId = comp.DomainId;
    state.Mode = comp.Mode;
    state.LastGoalFlags = comp.GoalFlags;

    if (comp.Mode == Components::AiPlannerMode::Goap)
    {
        const GoapDomainEntry* domain = m_GoapDomains.Find(comp.DomainId);
        if (domain == nullptr)
        {
            comp.Status = Components::AiPlanStatus::Failed;
            return false;
        }
        const AI::GoapPlanResult result = AI::GoapPlanner::Plan(
            comp.CurrentFlags, comp.GoalFlags, domain->Actions, comp.MaxExpansions, comp.GoapSearch);
        ++comp.ReplanCount;
        if (!result.Found)
        {
            comp.Status = Components::AiPlanStatus::Failed;
            return false;
        }
        comp.TotalPlanCost = result.TotalCost;
        state.PlanSteps = result.ActionIndices;
        comp.PlanLength = static_cast<uint32>(state.PlanSteps.size());
        ++comp.PlanVersion;
        if (state.PlanSteps.empty())
        {
            comp.Status = Components::AiPlanStatus::Succeeded;
            return true;
        }
        comp.ActiveTaskIndex = state.PlanSteps[0];
        comp.Status = Components::AiPlanStatus::Running;
        return true;
    }

    if (comp.Mode == Components::AiPlannerMode::Htn)
    {
        const HtnDomainEntry* domain = m_HtnDomains.Find(comp.DomainId);
        if (domain == nullptr)
        {
            comp.Status = Components::AiPlanStatus::Failed;
            return false;
        }
        AI::HtnWorldState htnState;
        htnState.Flags = comp.CurrentFlags;
        htnState.Counters = state.Counters;
        const AI::HtnPlanResult result = AI::HtnPlanner::Plan(
            domain->Domain, htnState, comp.RootCompoundIndex, comp.MaxDepth, comp.MaxSteps);
        ++comp.ReplanCount;
        if (!result.Found)
        {
            comp.Status = Components::AiPlanStatus::Failed;
            return false;
        }
        state.PlanSteps = result.PrimitiveTaskIndices;
        comp.PlanLength = static_cast<uint32>(state.PlanSteps.size());
        ++comp.PlanVersion;
        if (state.PlanSteps.empty())
        {
            comp.Status = Components::AiPlanStatus::Succeeded;
            return true;
        }
        comp.ActiveTaskIndex = state.PlanSteps[0];
        comp.Status = Components::AiPlanStatus::Running;
        return true;
    }

    comp.Status = Components::AiPlanStatus::Idle;
    return false;
}

void AiPlannerSystem::ApplyCompletedStep(Components::AiPlannerComponent& comp,
                                         EntityPlanState& state,
                                         uint32 taskIndex)
{
    if (comp.Mode == Components::AiPlannerMode::Goap)
    {
        if (const GoapDomainEntry* domain = m_GoapDomains.Find(comp.DomainId);
            domain != nullptr && taskIndex < domain->Actions.size())
        {
            comp.CurrentFlags.Apply(domain->Actions[taskIndex].Effects);
        }
    }
    else if (comp.Mode == Components::AiPlannerMode::Htn)
    {
        if (const HtnDomainEntry* domain = m_HtnDomains.Find(comp.DomainId))
        {
            if (const AI::HtnPrimitiveTask* prim = domain->Domain.GetPrimitive(taskIndex))
            {
                AI::HtnWorldState htnState;
                htnState.Flags = comp.CurrentFlags;
                htnState.Counters = state.Counters;
                htnState.Flags.Apply(prim->Effects);
                if (prim->CustomEffect)
                    prim->CustomEffect(htnState);
                comp.CurrentFlags = htnState.Flags;
                state.Counters = std::move(htnState.Counters);
            }
        }
    }

    ++comp.ActiveStepIndex;
    if (comp.ActiveStepIndex >= state.PlanSteps.size())
    {
        comp.ActiveTaskIndex = Components::AiPlannerComponent::kNoTask;
        comp.Status = Components::AiPlanStatus::Succeeded;
    }
    else
    {
        comp.ActiveTaskIndex = state.PlanSteps[comp.ActiveStepIndex];
        comp.Status = Components::AiPlanStatus::Running;
    }
}

void AiPlannerSystem::HandleStepFailure(Components::AiPlannerComponent& comp, EntityPlanState& state)
{
    state.PlanSteps.clear();
    comp.PlanLength = 0u;
    comp.ActiveStepIndex = 0u;
    comp.ActiveTaskIndex = Components::AiPlannerComponent::kNoTask;
    comp.Status = Components::AiPlanStatus::Failed;
    if (comp.AutoReplanOnFailure)
        comp.ReplanRequested = true;
}

bool AiPlannerSystem::AdvanceActiveStep(ECS::World& world, ECS::EntityHandle entity)
{
    auto* comp = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
    EntityPlanState* state = m_EntityStates.Find(entity.Bits());
    if (comp == nullptr || state == nullptr || comp->Status != Components::AiPlanStatus::Running)
        return false;
    if (comp->ActiveStepIndex >= state->PlanSteps.size())
        return false;

    ApplyCompletedStep(*comp, *state, state->PlanSteps[comp->ActiveStepIndex]);
    return true;
}

bool AiPlannerSystem::FailActiveStep(ECS::World& world, ECS::EntityHandle entity)
{
    auto* comp = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
    EntityPlanState* state = m_EntityStates.Find(entity.Bits());
    if (comp == nullptr || state == nullptr || comp->Status != Components::AiPlanStatus::Running)
        return false;

    HandleStepFailure(*comp, *state);
    return true;
}

void AiPlannerSystem::TickActiveStep(ECS::World& world,
                                     ECS::EntityHandle entity,
                                     Components::AiPlannerComponent& comp,
                                     EntityPlanState& state,
                                     float32 deltaTime)
{
    if (comp.Status != Components::AiPlanStatus::Running || comp.ActiveStepIndex >= state.PlanSteps.size())
        return;

    const uint32 taskIndex = state.PlanSteps[comp.ActiveStepIndex];
    comp.ActiveTaskIndex = taskIndex;

    if (comp.Mode == Components::AiPlannerMode::Goap)
    {
        const GoapDomainEntry* domain = m_GoapDomains.Find(comp.DomainId);
        if (domain == nullptr || taskIndex >= domain->Actions.size())
        {
            HandleStepFailure(comp, state);
            return;
        }
        const AI::GoapAction& action = domain->Actions[taskIndex];
        if (!comp.CurrentFlags.Satisfies(action.Preconditions) ||
            (action.ProceduralPrecondition && !action.ProceduralPrecondition(comp.CurrentFlags)))
        {
            HandleStepFailure(comp, state);
            return;
        }
        if (taskIndex >= domain->Executors.size() || !domain->Executors[taskIndex])
            return;

        // Executor may mutate the world or reallocate component storage; re-fetch component afterward.
        GoapActionExecutor executor = domain->Executors[taskIndex];
        AI::GoapWorldState workingFlags = comp.CurrentFlags;
        const AiPlannerActionStatus stepStatus = executor(world, entity, workingFlags, deltaTime);

        auto* refreshedComp = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
        EntityPlanState* refreshedState = m_EntityStates.Find(entity.Bits());
        if (refreshedComp == nullptr || refreshedState == nullptr)
            return;
        refreshedComp->CurrentFlags = workingFlags;
        if (stepStatus == AiPlannerActionStatus::Succeeded)
            ApplyCompletedStep(*refreshedComp, *refreshedState, taskIndex);
        else if (stepStatus == AiPlannerActionStatus::Failed)
            HandleStepFailure(*refreshedComp, *refreshedState);
        return;
    }

    if (comp.Mode == Components::AiPlannerMode::Htn)
    {
        const HtnDomainEntry* domain = m_HtnDomains.Find(comp.DomainId);
        if (domain == nullptr)
        {
            HandleStepFailure(comp, state);
            return;
        }
        const AI::HtnPrimitiveTask* prim = domain->Domain.GetPrimitive(taskIndex);
        if (prim == nullptr)
        {
            HandleStepFailure(comp, state);
            return;
        }
        AI::HtnWorldState htnState;
        htnState.Flags = comp.CurrentFlags;
        htnState.Counters = state.Counters;
        if (!htnState.Flags.Satisfies(prim->Preconditions) ||
            (prim->CustomPrecondition && !prim->CustomPrecondition(htnState)))
        {
            HandleStepFailure(comp, state);
            return;
        }
        if (taskIndex >= domain->Executors.size() || !domain->Executors[taskIndex])
            return;

        HtnPrimitiveExecutor executor = domain->Executors[taskIndex];
        const AiPlannerActionStatus stepStatus = executor(world, entity, htnState, deltaTime);

        auto* refreshedComp = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
        EntityPlanState* refreshedState = m_EntityStates.Find(entity.Bits());
        if (refreshedComp == nullptr || refreshedState == nullptr)
            return;
        refreshedComp->CurrentFlags = htnState.Flags;
        refreshedState->Counters = std::move(htnState.Counters);
        if (stepStatus == AiPlannerActionStatus::Succeeded)
            ApplyCompletedStep(*refreshedComp, *refreshedState, taskIndex);
        else if (stepStatus == AiPlannerActionStatus::Failed)
            HandleStepFailure(*refreshedComp, *refreshedState);
    }
}

void AiPlannerSystem::Update(ECS::World& world, float32 deltaTime)
{
    const float32 safeDt = std::max(deltaTime, 0.0f);
    m_Entities.clear();
    world.Query<ECS::Read<Components::AiPlannerComponent>>().Each(
        [this](ECS::EntityHandle entity, const Components::AiPlannerComponent&) { m_Entities.push_back(entity); });

    if (m_Entities.empty())
    {
        m_EntityStates.Clear();
        return;
    }

    std::sort(m_Entities.begin(), m_Entities.end());
    m_EntityStates.EraseIf([this](uint64 entityId, const EntityPlanState&) {
        return !std::binary_search(m_Entities.begin(), m_Entities.end(), ECS::EntityHandle::FromBits(entityId));
    });

    for (ECS::EntityHandle entity : m_Entities)
    {
        auto* comp = world.GetComponentForWrite<Components::AiPlannerComponent>(entity);
        if (comp == nullptr || comp->Mode == Components::AiPlannerMode::None)
            continue;

        EntityPlanState& state = m_EntityStates.GetOrInsert(entity.Bits());
        comp->TimeSincePlanSeconds += safeDt;

        const bool goalChanged = comp->AutoReplanOnGoalChange && comp->Mode == Components::AiPlannerMode::Goap &&
                                 !(comp->GoalFlags == state.LastGoalFlags);
        const bool domainChanged = comp->DomainId != state.DomainId || comp->Mode != state.Mode;
        const bool timerDue = comp->ReplanIntervalSeconds > 0.0f &&
                              comp->TimeSincePlanSeconds >= comp->ReplanIntervalSeconds;
        const bool needsInitialPlan = comp->Status == Components::AiPlanStatus::Idle;

        if (comp->ReplanRequested || needsInitialPlan || goalChanged || domainChanged || timerDue)
        {
            ReplanEntity(*comp, state);
        }

        if (comp->Status == Components::AiPlanStatus::Running)
        {
            TickActiveStep(world, entity, *comp, state, safeDt);
        }
    }
}

} // namespace GameEngine::AIECS
