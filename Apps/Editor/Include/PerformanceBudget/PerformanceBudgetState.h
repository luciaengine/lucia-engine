#pragma once

#include "Events/Event.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"

namespace GameEngine::Editor
{

/// Shared editor state backing both the Scene View toolbar widget and the dockable
/// Performance Budget overview panel.
class PerformanceBudgetState
{
public:
    static PerformanceBudgetState& Get();

    PerformanceBudgetState(const PerformanceBudgetState&) = delete;
    PerformanceBudgetState& operator=(const PerformanceBudgetState&) = delete;

    TargetPlatform GetPlatform();
    void SetPlatform(TargetPlatform platform);

    TargetResolution GetResolution();
    void SetResolution(TargetResolution resolution);

    int GetTargetFps();
    void PreviewTargetFps(int fps);
    void CommitTargetFps(int fps);

    void RefreshFromEngine();

    void SetSampleForTesting(PerformanceBudgetSample sample);
    void ResetForTesting();

    const PerformanceBudgetSample& GetSample();
    const PerformanceBudgetReport& GetReport();

    Event<>& Changed() { return m_Changed; }

private:
    PerformanceBudgetState() = default;

    void EnsureLoaded();
    void Persist();
    void RecomputeReport();

    bool m_Loaded = false;
    TargetPlatform m_Platform = TargetPlatform::None;
    TargetResolution m_Resolution = TargetResolution::Native;
    int m_TargetFps = kDefaultTargetFps;
    PerformanceBudgetSample m_Sample;
    PerformanceBudgetReport m_Report;
    Event<> m_Changed;
};

} // namespace GameEngine::Editor
