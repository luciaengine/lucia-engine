#pragma once

#include "PerformanceBudget/PerformanceBudgetModel.h"

namespace GameEngine::Editor
{

/// Captures a best-effort snapshot of the active primary world and live DebugMetrics
/// counters on the main thread. Safe to call when no world or renderer is active.
class PerformanceBudgetSampler
{
public:
    static PerformanceBudgetSample CaptureLiveSample(BudgetScope scope = BudgetScope::WholeScene);
};

} // namespace GameEngine::Editor
