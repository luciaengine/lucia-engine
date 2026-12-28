#pragma once

#include "AI/ActionPlanners.h"
#include "Types/Types.h"

#include <limits>
#include <type_traits>

namespace GameEngine::Components
{

enum class AiPlannerMode : uint8
{
    None = 0,
    Goap = 1,
    Htn = 2,
};

enum class AiPlanStatus : uint8
{
    Idle = 0,
    Running = 1,
    Succeeded = 2,
    Failed = 3,
};

/// Per-entity GOAP/HTN planning state driven by AIECS::AiPlannerSystem.
/// Domain definitions and step executors live in AiPlannerSystem so this component remains trivially copyable.
struct AiPlannerComponent
{
    static constexpr uint32 kNoDomain = std::numeric_limits<uint32>::max();
    static constexpr uint32 kNoTask = std::numeric_limits<uint32>::max();

    AiPlannerMode Mode = AiPlannerMode::Goap;
    uint32 DomainId = kNoDomain;
    /// Root compound task index used when Mode == AiPlannerMode::Htn.
    uint32 RootCompoundIndex = 0u;
    AI::GoapSearchMode GoapSearch = AI::GoapSearchMode::Forward;

    AI::GoapWorldState CurrentFlags;
    AI::GoapWorldState GoalFlags;

    uint32 MaxExpansions = 256u;
    uint32 MaxDepth = 32u;
    uint32 MaxSteps = 1024u;
    /// Optional periodic replan interval in seconds (0 disables timed replanning).
    float32 ReplanIntervalSeconds = 0.0f;

    bool ReplanRequested = false;
    bool AutoReplanOnFailure = true;
    bool AutoReplanOnGoalChange = true;

    // Runtime execution state maintained by AiPlannerSystem.
    float32 TimeSincePlanSeconds = 0.0f;
    uint32 ActiveStepIndex = 0u;
    uint32 ActiveTaskIndex = kNoTask;
    uint32 PlanLength = 0u;
    uint32 PlanVersion = 0u;
    uint32 ReplanCount = 0u;
    float32 TotalPlanCost = 0.0f;
    AiPlanStatus Status = AiPlanStatus::Idle;
};

static_assert(std::is_trivially_copyable_v<AiPlannerComponent>);

} // namespace GameEngine::Components
