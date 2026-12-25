#pragma once

#include "ECS/ECS.h"
#include "Engine/Settings/DeviceTierProfile.h"
#include "Events/Event.h"
#include "PerformanceBudget/PerformanceBudgetModel.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor
{

struct ShaderWarmupStatus
{
    bool Compiling = false;
    std::uint64_t Completed = 0;
    std::uint64_t Total = 0;
    std::uint64_t Remaining = 0;

    bool operator==(const ShaderWarmupStatus&) const = default;
};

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
    std::function<void(const Settings::DeviceTierProfile&,
                       Settings::DeviceTier,
                       Settings::PerformancePreference)>
        ApplyDevicePreview;
    std::function<void()> RestoreDevicePreview;
    std::function<void(std::uint32_t targetSampleCount)> PrewarmPreviewShaders;
    std::function<ShaderWarmupStatus()> QueryShaderWarmupStatus;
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

    bool GetPreviewDeviceLook();
    void SetPreviewDeviceLook(bool enabled);
    std::optional<Settings::DeviceTierProfile> GetActiveDeviceTierProfile();
    ShaderWarmupStatus GetShaderWarmupStatus();
    void RestoreDevicePreview();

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

    static constexpr std::size_t kLiveGpuHistoryCapacity = 7;

    void EnsureLoaded();
    void Persist();
    PerformanceBudgetSample CaptureWithHostTimings();
    void RecomputeReport();
    void SyncDevicePreview();
    void PrewarmActiveProfileShaders();
    bool RefreshShaderWarmupStatus();

    bool m_Loaded = false;
    bool m_PersistEnabled = true;
    bool m_PreviewDeviceLook = false;
    bool m_DevicePreviewApplied = false;
    TargetPlatform m_Platform = kDefaultTargetPlatform;
    TargetResolution m_Resolution = TargetResolution::Native;
    TargetUpscaling m_Upscaling = TargetUpscaling::Native;
    BudgetScope m_Scope = BudgetScope::WholeScene;
    int m_TargetFps = kDefaultTargetFps;
    PerformanceBudgetHostServices m_HostServices;
    std::vector<LiveGpuPassTimings> m_LiveGpuHistory;
    PerformanceBudgetSample m_Sample;
    PerformanceBudgetReport m_Report;
    ShaderWarmupStatus m_ShaderWarmup;
    Event<> m_Changed;
};

} // namespace GameEngine::Editor
