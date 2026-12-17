#pragma once

#include "ECS/ECS.h"
#include "Events/Event.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"

#include <functional>
#include <string>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor
{

struct PerformanceBudgetHostServices
{
    std::function<void(ECS::EntityHandle)> SelectEntity;
    std::function<void(ECS::EntityHandle)> HoverEntity;
    std::function<bool(ECS::EntityHandle, const std::string& label, const std::function<bool(ECS::World&)>& edit)>
        CommitEntityEdit;
    std::function<void(BudgetScope, LiveGpuPassTimings&)> ReadLiveGpuPassTimings;
    std::function<bool(int anchorX,
                       int anchorY,
                       TargetPlatform currentPlatform,
                       const std::function<void(TargetPlatform)>& onSelected)>
        ShowPlatformMenu;
};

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

    TargetUpscaling GetUpscaling();
    void SetUpscaling(TargetUpscaling upscaling);

    BudgetScope GetScope();
    void SetScope(BudgetScope scope);

    int GetTargetFps();
    void PreviewTargetFps(int fps);
    void CommitTargetFps(int fps);

    void SetHostServices(PerformanceBudgetHostServices services);
    bool SelectEntity(ECS::EntityHandle entity);
    void HoverEntity(ECS::EntityHandle entity);
    bool ApplyUnsupportedFeatureFix(const UnsupportedFeatureWarning& warning, std::string& outFeedback);
    bool ShowPlatformMenu(int anchorX,
                          int anchorY,
                          TargetPlatform currentPlatform,
                          const std::function<void(TargetPlatform)>& onSelected);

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
    PerformanceBudgetSample CaptureWithHostTimings() const;
    void RecomputeReport();

    bool m_Loaded = false;
    bool m_PersistEnabled = true;
    TargetPlatform m_Platform = kDefaultTargetPlatform;
    TargetResolution m_Resolution = TargetResolution::Native;
    TargetUpscaling m_Upscaling = TargetUpscaling::Native;
    BudgetScope m_Scope = BudgetScope::WholeScene;
    int m_TargetFps = kDefaultTargetFps;
    PerformanceBudgetHostServices m_HostServices;
    PerformanceBudgetSample m_Sample;
    PerformanceBudgetReport m_Report;
    Event<> m_Changed;
};

} // namespace GameEngine::Editor
